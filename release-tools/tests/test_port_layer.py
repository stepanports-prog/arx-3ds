"""The layout of the port files: what is in port/, old copies on the card, engine version."""
import json
from pathlib import Path
import re
import sys
import unittest
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'tests'))
from i18n import LocalizedError
import make_recipes
from release_scan import Scanner
import setup_game
import synthetic
from test_check import SyntheticCase

OLD = 'graph/obj3d/scripts/old.asl'          # a former override the game keeps in its archive
LOOSE = 'graph/obj3d/scripts/loose.asl'      # a former override the player has as a file
SAVE = '.local/share/arx/save/save0000/gsave.sav'
PORT_DATA = HERE.parent / 'ArxLibertatis/data/3ds'


class RetiredTests(SyntheticCase):
    def setUp(self):
        super().setUp()
        synthetic.make_game(self.game)
        (self.game / LOOSE).parent.mkdir(parents=True)
        (self.game / LOOSE).write_bytes(b'from the player')
        self.recipe(retired=[OLD, LOOSE, 'graph/absent.asl'])
        self.card = self.root / 'card'
        for name, data in (('3ds/arx/' + OLD, b'old port'), ('3ds/arx/' + LOOSE, b'old port'),
                           ('3ds/arx/graph/own-mod.asl', b'mod'), (SAVE, b'save')):
            (self.card / name).parent.mkdir(parents=True, exist_ok=True)
            (self.card / name).write_bytes(data)

    def recipe(self, **values):
        path = self.app / 'recipes.json'
        path.write_text(json.dumps(dict(json.loads(path.read_text()), **values)))

    def test_old_copies_are_removed_from_the_card_and_kept_on_the_computer(self):
        output = self.root / 'out'
        setup_game.create_packages(self.game, output, self.card, lambda _text: None)
        backup, = (output / 'sd-backup').iterdir()
        self.assertFalse((self.card / '3ds/arx' / OLD).exists())
        self.assertEqual((backup / '3ds/arx' / OLD).read_bytes(), b'old port')
        # The player's own file replaces the old override, which is kept as well.
        self.assertEqual((self.card / '3ds/arx' / LOOSE).read_bytes(), b'from the player')
        self.assertEqual((backup / '3ds/arx' / LOOSE).read_bytes(), b'old port')
        self.assertEqual((self.card / SAVE).read_bytes(), b'save')
        self.assertEqual((self.card / '3ds/arx/graph/own-mod.asl').read_bytes(), b'mod')
        self.assertIn('Old port files removed: 1\n',
                      (output / 'BUILD-INFO.txt').read_text(encoding='utf-8'))
        for mode in ('homebrew', 'fbi'):
            with zipfile.ZipFile(output / ('arx-3ds-' + mode + '-PRIVATE.zip')) as archive:
                self.assertNotIn('3ds/arx/' + OLD, archive.namelist())
                text = archive.read('INSTALL.txt').decode()
                self.assertIn('  3ds/arx/' + OLD + '\n', text)
                self.assertNotIn(LOOSE, text)

    def test_nothing_is_removed_without_a_backup(self):
        (self.root / 'blocked').write_bytes(b'a file where the backup folder should be')
        with self.assertRaises(OSError):
            setup_game.remove_retired(self.card / '3ds/arx', self.game, [OLD],
                                      self.root / 'blocked')
        self.assertEqual((self.card / '3ds/arx' / OLD).read_bytes(), b'old port')

    def test_an_older_engine_is_refused(self):
        output = self.root / 'out'
        for needed, version in (('9.8.8', '9.8.7'), ('9.10', '9.8.7'), ('0.3.73', None)):
            with self.subTest(needed=needed, version=version):
                self.recipe(min_engine=needed)
                if version is None:
                    (self.app / 'runtime/VERSION.txt').unlink()
                    path = self.app / 'runtime/SHA256.json'
                    manifest = json.loads(path.read_text())
                    del manifest['VERSION.txt']
                    path.write_text(json.dumps(manifest))
                with self.assertRaisesRegex(LocalizedError, 'need %s or newer' % needed):
                    setup_game.create_packages(self.game, output, self.card, lambda _text: None)
                self.assertFalse(output.exists())
                self.assertEqual((self.card / '3ds/arx' / OLD).read_bytes(), b'old port')

    def test_a_new_enough_engine_is_accepted(self):
        for needed in ('9.8.7', '9.8', '0.3.73'):
            with self.subTest(needed=needed):
                self.recipe(min_engine=needed)
                setup_game.create_packages(self.game, self.root / needed,
                                           progress=lambda _text: None)


class RecipeTests(unittest.TestCase):
    def setUp(self):
        self.recipe = json.loads((HERE / 'recipes.json').read_text())
        self.targets = {x['target'] for x in self.recipe['files']}

    def test_only_what_the_console_always_needs_is_outside_port(self):
        self.assertEqual({x for x in self.targets if not x.startswith('port/')},
                         {'graph/interface/icons/spell_beacon.bmp',
                          'graph/interface/misc/qr_boosty.png', 'localisation/ucredits_3ds.txt',
                          'localisation/xtext_default_900_3ds.ini',
                          'localisation/xtext_english_900_3ds.ini',
                          'localisation/xtext_russian_900_3ds.ini'})
        self.assertFalse([x for x in self.recipe['menu'] if x.startswith('port/')])

    def test_former_places_are_retired(self):
        retired = self.recipe['retired']
        self.assertEqual(retired, list(make_recipes.RETIRED))
        self.assertEqual(self.recipe['min_engine'], make_recipes.MIN_ENGINE)
        self.assertFalse(set(retired) & (self.targets | set(self.recipe['menu'])))
        # 0.3.73 moved these: whatever is in port/ and is not a text added with it.
        self.assertEqual({'port/' + x for x in retired},
                         {x for x in self.targets
                          if x.startswith('port/') and '/localisation/' not in x})

    def test_port_scripts_are_published_only_as_marked_assets(self):
        marked = 'port/graph/own.asl'
        for name, allowed in (('release-tools/assets/' + marked, True),
                              ('release-tools/assets/port/graph/other.asl', False),
                              ('release-tools/assets/graph/own.asl', False),
                              ('ArxLibertatis/data/3ds/' + marked, False),
                              ('release-tools/assets/port/x.ftl', False)):
            scanner = Scanner(assets={marked}, emails=set())
            scanner.data(name, b'ACCEPT')
            self.assertEqual(not scanner.problems, allowed, name)


@unittest.skipUnless(PORT_DATA.is_dir(), 'the port files are not published')
class TextTests(unittest.TestCase):
    def keys(self, language, number):
        folder = PORT_DATA / ('port/localisation' if number == 901 else 'localisation')
        text = (folder / ('xtext_%s_%d_3ds.ini' % (language, number))).read_text(encoding='utf-8')
        return set(re.findall(r'^\[(\w+)\]', text, re.M))

    def test_russian_covers_the_fallback_and_the_files_do_not_overlap(self):
        for number in (900, 901):
            default = self.keys('default', number)
            self.assertEqual(default, self.keys('english', number))
            self.assertEqual(default - self.keys('russian', number), set())
        # The one text with a part for each mode.
        self.assertEqual(self.keys('default', 900) & self.keys('default', 901),
                         {'system_tutorial_4_new'})
        self.assertEqual([x for x in self.keys('russian', 900) if x.startswith('system_charsheet_')],
                         [])


if __name__ == '__main__':
    unittest.main()
