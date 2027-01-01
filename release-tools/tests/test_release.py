import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / 'tests'))
import export_project
import game_data
import make_recipes
from release_scan import ReleaseError, Scanner
import synthetic

# Put together at run time, so that the published tests do not match the scanner.
USER_FILE = '/' + 'Users/someone/project/file'
TOKEN = 'ghp_' + 'a' * 36
ADDRESS = 'someone' + '@' + 'example.org'
UPSTREAM = 'author' + '@' + 'upstream.org'


def write(path, data=b'x'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data.encode() if isinstance(data, str) else data)


def zipped(path, files):
    with zipfile.ZipFile(path, 'w') as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    return path


class Temporary(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()


class ScannerTests(Temporary):
    def problems(self, name, data=b'x'):
        scanner = Scanner(assets={'graph/own.asl'}, emails={UPSTREAM})
        scanner.data(name, data.encode() if isinstance(data, str) else data)
        return scanner.problems

    def test_forbidden_files(self):
        for name in ('a/x.asl', 'release-tools/assets/graph/other.asl', 'x.tea', 'x.elf', 'x.log',
                     '.env', 'x.sav', 'x.dmp', 'x.PAK', 'level.fts', 'model.ftl', 'x.teo',
                     'arx.cia', 'runtime/other.3dsx', '.claude/a.json', 'sub/CLAUDE.md',
                     'AGENTS.md', 'HANDOFF.md', 'a/__pycache__/b.txt', 'a.pyc', '._a'):
            with self.subTest(name=name):
                self.assertTrue(self.problems(name))

    def test_allowed_files(self):
        for name, data in (('release-tools/assets/graph/own.asl', 'ACCEPT'),
                           ('assets/graph/own.asl', 'ACCEPT'),
                           ('A.app/Contents/Resources/assets/graph/own.asl', 'ACCEPT'),
                           ('A/_internal/assets/graph/own.asl', 'ACCEPT'),
                           ('A/_internal/runtime/arx.cia', b'\0binary'),
                           ('runtime/arx.cia', b'\0binary'), ('runtime/arx.3dsx', b'\0'),
                           ('src/a.cpp', '// %s /home/davem/devkitpro' % UPSTREAM),
                           ('licenses/X.txt', ADDRESS), ('icon' + '@' + '2x.png', b'\0')):
            with self.subTest(name=name):
                self.assertEqual(self.problems(name, data), [])

    def test_interpreter_examples_pass_only_in_libraries(self):
        example = b'splitroot(\'C:/' + b'Users/Barney\')'
        for third_party, found in ((True, False), (False, True)):
            with self.subTest(third_party=third_party):
                scanner = Scanner(assets=set())
                scanner.content('A/_internal/python312.dll', example, third_party=third_party)
                self.assertEqual(bool(scanner.problems), found)
        scanner = Scanner(assets=set())
        scanner.content('A/_internal/python312.dll', b'C:/' + b'Users/someone', third_party=True)
        self.assertTrue(scanner.problems)

    def test_personal_content(self):
        for data in (USER_FILE, 'C:' + '\\Users\\someone', '/home/' + 'someone/x',
                     str(Path.home()) + '/x', TOKEN, ADDRESS,
                     '-----BEGIN PRIVATE KEY-----\n' + 'A' * 64):
            with self.subTest(data=data[:12]):
                self.assertTrue(self.problems('a.txt', data))

    def test_archives_are_opened(self):
        inner = zipped(self.root / 'inner.zip', {'a.txt': USER_FILE}).read_bytes()
        outer = zipped(self.root / 'outer.zip', {'source/inner.zip': inner})
        scanner = Scanner(assets=set())
        scanner.archive(outer)
        with self.assertRaisesRegex(ReleaseError, 'inner.zip!a.txt'):
            scanner.check('It')


class DeltaTests(unittest.TestCase):
    def test_no_base_content_is_stored_and_the_result_is_exact(self):
        base = b'ON INIT {\r\n SETNAME [description_apparatus]\r\n SET_PRICE 500\r\n}\r\n'
        other = b'>>TRANSMUTE\r\n SENDEVENT CUSTOM ^$PARAM1 "MAKE_POTION"\r\n'
        data = base.replace(b'500', b'700') + b'// port\r\n' + other
        ops = make_recipes.delta([base, other], data)
        stored = [op for op in ops if isinstance(op, str)]
        self.assertFalse(any('SETNAME' in x or 'SENDEVENT' in x for x in stored))
        self.assertIn('// port', ''.join(stored))

        class Game:
            def read(self, name):
                return {'a': base, 'b': other}[name]

        item = {'ops': ops, 'bases': [{'source': n, 'sha256': game_data.digest(Game().read(n))}
                                      for n in 'ab']}
        self.assertEqual(game_data.apply_patch(Game(), item), data)
        item['ops'] = [[0, 0, len(base) + 1]]
        with self.assertRaisesRegex(ValueError, 'Unknown recipe'):
            game_data.apply_patch(Game(), item)

    def test_extra_bases_are_added_until_no_game_text_is_left(self):
        scripts = {'own.asl': b'SET_PRICE 100\r\n', 'other.asl': b'PLAY "apparatus_long_sound"\r\n'}

        class Game:
            def read(self, name):
                return scripts[name]

        entry = {'target': 'own.asl'}
        data = scripts['own.asl'] + scripts['other.asl']
        make_recipes.make_patches(Game(), [(entry, data, ['own.asl'])], scripts)
        self.assertEqual([x['source'] for x in entry['bases']], ['own.asl', 'other.asl'])
        self.assertTrue(all(not isinstance(op, str) for op in entry['ops']))

    def test_published_recipes_hold_no_copy_of_an_apparatus(self):
        recipe = json.loads((HERE / 'recipes.json').read_text())
        kinds = {x['target']: x['kind'] for x in recipe['files']}
        self.assertEqual(kinds['port/graph/obj3d/interactive/items/tools/portable_apparatus/'
                               'portable_apparatus.asl'], 'patch')
        self.assertEqual({name for name, kind in kinds.items() if kind == 'new'},
                         make_recipes.AUTHORED)


class MenuSceneTests(Temporary):
    # The recorded numbers of the menu scene cut from the 1.21 level; no game content.
    MANIFEST = dict(source_level=15, actors=['goblin_base_0061', 'goblin_base_0062'],
                    center=(5001.0, 923.41796875, 7127.0), crop_radius=2400.0, polygons=15957,
                    original_polygons=44616, textures=117, original_textures=154, lights=128,
                    entities=32, scene_bytes=3108460)

    def test_the_manifest_has_the_same_bytes_on_every_system(self):
        spec = importlib.util.spec_from_file_location('menu_scene',
                                                      HERE / 'menu-scene' / 'build.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.write_manifest(self.root / 'manifest.json', self.MANIFEST)
        data = (self.root / 'manifest.json').read_bytes()
        self.assertNotIn(b'\r', data)
        # Windows used to write CRLF here, and the builder then refused every game.
        recipe = json.loads((HERE / 'recipes.json').read_text())
        self.assertEqual(game_data.digest(data),
                         recipe['menu']['graph/levels/menu/manifest.json'])


class ExportTests(Temporary):
    def workspace(self, source='1.0', engine='1.0'):
        root = self.root / 'workspace'
        synthetic.make_app(root / 'release-tools', engine)
        for name in export_project.INSTALLER_FILES:
            write(root / 'release-tools' / name)
        for name in ('README.md', 'THIRD_PARTY.md', 'VALIDATION.md', 'PUBLICATION.md',
                     'installer-README.txt', 'app-builds.yml'):
            write(root / 'release-tools/docs' / name)
        for name in ('LICENSE', 'COPYING', 'src/a.cpp'):
            write(root / 'ArxLibertatis' / name)
        write(root / 'ArxLibertatis/VERSION-3DS', source + '\n')
        write(root / 'tools/3ds/logo.bin')
        return root

    def export(self, root, **options):
        out = self.root / 'result'
        export_project.export(root, out / 'tree', out / 'release', out / 'staging', **options)
        return out

    def test_only_listed_files_are_published(self):
        root = self.workspace()
        for name in ('ArxLibertatis/.env', 'ArxLibertatis/notes.md', 'ArxLibertatis/src/a.log',
                     'ArxLibertatis/src/CLAUDE.md', 'ArxLibertatis/data/3ds/a.asl',
                     'release-tools/assets/extra.asl', 'release-tools/pak/__pycache__/a.pyc',
                     'release-tools/runtime/private.txt', 'tools/3ds/private-logo.sh',
                     'tools/3ds/logo-arx.bin'):
            write(root / name, USER_FILE)
        write(root / 'release-tools/runtime/BUILDINFO.txt',
              'elf: %s/build/engine/arx.elf\nmakerom: %s/deps/bin/makerom (v1)\n'
              % (root, Path.home()))
        out = self.export(root)
        published = {p.relative_to(out / 'tree').as_posix()
                     for p in (out / 'tree').rglob('*') if p.is_file()}
        self.assertIn('ArxLibertatis/src/a.cpp', published)
        self.assertIn('release-tools/assets/localisation/port.ini', published)
        for name in ('PUBLICATION.md', 'release-tools/docs/PUBLICATION.md', 'tools/3ds/private-logo.sh',
                     'ArxLibertatis/notes.md', 'release-tools/assets/extra.asl'):
            self.assertNotIn(name, published)
        self.assertEqual((out / 'staging/runtime/BUILDINFO.txt').read_text(),
                         'elf: arx.elf\nmakerom: makerom (v1)\n')
        self.assertFalse(list((out / 'staging').rglob('__pycache__')))
        self.assertEqual(sorted(p.name for p in (out / 'release').iterdir()),
                         ['SHA256SUMS.txt', 'arx-3ds-installer.zip', 'arx-3ds-source.zip'])

    def test_checkouts_keep_the_bytes(self):
        out = self.export(self.workspace())
        self.assertIn('\n* -text\n', (out / 'tree/.gitattributes').read_text())
        with zipfile.ZipFile(out / 'release/arx-3ds-source.zip') as archive:
            names = {name for name in archive.namelist() if not name.endswith('/')}
        self.assertIn('.gitattributes', names)
        # CI builds the apps from a clean checkout of the tree: it packs the same sources.
        self.assertEqual({name for _, name in export_project.public_files(out / 'tree')}, names)

    def test_only_an_outdated_app_is_reported(self):
        root = self.workspace()
        out = self.export(root)

        def app():
            zipped(out / 'release/arx-3ds-app-macOS-arm64.zip', {
                'A.app/Contents/Resources/source/arx-3ds-source.zip':
                    (out / 'release/arx-3ds-source.zip').read_bytes(),
                'A.app/Contents/Resources/runtime/SHA256.json':
                    (out / 'staging/runtime/SHA256.json').read_bytes()})

        def warnings():
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.export(root)
            return output.getvalue().count('WARNING')

        app()
        self.assertEqual(warnings(), 0)
        write(root / 'ArxLibertatis/src/a.cpp', 'changed')
        self.assertEqual(warnings(), 1)
        app()
        self.assertEqual(warnings(), 0)

    def test_findings_keep_the_release_folder_empty(self):
        root = self.workspace()
        write(root / 'ArxLibertatis/src/a.cpp', '// ' + USER_FILE)
        with self.assertRaisesRegex(ReleaseError, 'must not be published'):
            self.export(root)
        self.assertEqual(list((self.root / 'result/release').iterdir()), [])

    def test_versions_have_to_match(self):
        root = self.workspace(source='1.1')
        with self.assertRaisesRegex(ReleaseError, 'version 1.1 .* engine is 1.0'):
            self.export(root)
        self.assertFalse((self.root / 'result').exists())
        self.export(root, allow_version_mismatch=True)
        with self.assertRaisesRegex(ReleaseError, 'outside the workspace'):
            export_project.export(root, root / 'publish/a', self.root / 'b', self.root / 'c',
                                  allow_version_mismatch=True)

    def test_leftovers_and_foreign_folders_are_refused(self):
        root = self.workspace()
        write(self.root / 'result/release/arx-3ds-installer/old.txt')
        with self.assertRaisesRegex(ReleaseError, 'arx-3ds-installer/'):
            self.export(root)
        (self.root / 'result/release/arx-3ds-installer/old.txt').unlink()
        (self.root / 'result/release/arx-3ds-installer').rmdir()
        write(self.root / 'result/tree/precious.txt')
        with self.assertRaisesRegex(ReleaseError, 'Not an earlier export'):
            self.export(root)
        self.assertTrue((self.root / 'result/tree/precious.txt').exists())


if __name__ == '__main__':
    unittest.main()
