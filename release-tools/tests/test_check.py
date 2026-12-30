import contextlib
import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_info
import build_source
import game_check
import game_data
import setup_game
import synthetic


def md5(path):
    return hashlib.md5(path.read_bytes()).hexdigest()


def fake_exe(*version):
    a, b, c, d = version
    return (b'MZ junk ' * 10 + b'\xbd\x04\xef\xfe'
            + struct.pack('<3I', 0x00010000, a << 16 | b, c << 16 | d) + b'tail')


class SyntheticCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.app = self.root / 'app'
        synthetic.make_app(self.app)
        for module in (game_data, setup_game):
            patcher = patch.object(module, 'HERE', self.app)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.game = self.root / 'Arx Fatalis/data'


class InspectTests(SyntheticCase):
    def test_complete_game_is_suitable(self):
        synthetic.make_game(self.game)
        seen = []
        report = game_check.inspect_game(self.game.parent, seen.append)
        self.assertEqual(report.problems, [])
        self.assertTrue(report.suitable)
        self.assertEqual(report.folder, self.game)
        self.assertEqual(report.checked, len(game_data.INPUT_RESOURCES) + 2)
        self.assertEqual(len(seen), 5)
        first = report.archives[0]
        self.assertEqual(first['md5'], md5(self.game / 'data.pak'))
        self.assertEqual(first['sha256'], synthetic.sha256((self.game / 'data.pak').read_bytes()))
        # Unknown checksums only warn.
        self.assertEqual(len(report.warnings), 5)
        self.assertIsNone(report.exe)
        self.assertNotIn('executable', ' '.join(report.warnings))
        self.assertTrue(game_check.summary_line(report).startswith('Suitable: '))
        self.assertIn('Game executable: not found (not required)', game_check.format_report(report))

    def test_modified_patch_source_is_named(self):
        synthetic.make_game(self.game, patch_source=b'mod line\nkept line\n')
        report = game_check.inspect_game(self.game)
        self.assertFalse(report.suitable)
        self.assertEqual(report.mismatched, [synthetic.PATCH_SOURCE])
        self.assertIn(synthetic.PATCH_SOURCE, game_check.summary_line(report))

    def test_changed_input_is_checked_against_recipe(self):
        synthetic.make_game(self.game)
        recipe = json.loads((self.app / 'recipes.json').read_text())
        recipe['inputs'] = {game_data.APPARATUS_MESH: '0' * 64}
        (self.app / 'recipes.json').write_text(json.dumps(recipe))
        self.assertEqual(game_check.inspect_game(self.game).mismatched, [game_data.APPARATUS_MESH])

    def test_missing_archive(self):
        synthetic.make_game(self.game)
        (self.game / 'speech.pak').unlink()
        report = game_check.inspect_game(self.game)
        self.assertTrue(any('Missing speech.pak' in text for text in report.problems))

    def test_damaged_archive(self):
        synthetic.make_game(self.game)
        (self.game / 'sfx.pak').write_bytes(b'\x08\0\0\0broken')
        report = game_check.inspect_game(self.game)
        self.assertTrue(any(text.startswith('sfx.pak is damaged') for text in report.problems))

    def test_no_game_is_a_problem_not_an_exception(self):
        for path in ('', self.root / 'nowhere', self.root):
            self.assertFalse(game_check.inspect_game(path).suitable)

    def test_known_checksums_identify_demo_and_language(self):
        synthetic.make_game(self.game)
        demo = {md5(self.game / 'speech.pak'): game_check._speech('English', demo=True)}
        with patch.dict(game_check.KNOWN_ARCHIVES, demo):
            report = game_check.inspect_game(self.game)
        self.assertTrue(report.demo)
        self.assertEqual(report.language, 'English')
        self.assertEqual(report.problems, [game_check.DEMO_PROBLEM])

    def test_version_from_executable(self):
        path = self.root / 'arx.exe'
        path.write_bytes(fake_exe(1, 21, 0, 7))
        self.assertEqual(game_check.exe_version(path), '1.21.0.7')
        path.write_bytes(b'MZ without a version resource')
        self.assertIsNone(game_check.exe_version(path))
        path.write_bytes(b'\xbd\x04\xef\xfe\x01')
        self.assertIsNone(game_check.exe_version(path))
        self.assertIsNone(game_check.exe_version(self.root / 'absent.exe'))

    def test_executable_is_only_a_hint(self):
        synthetic.make_game(self.game)
        exe = self.game.parent / 'ARX.EXE'  # one level above data/, any case
        exe.write_bytes(fake_exe(1, 21, 0, 0))
        report = game_check.inspect_game(self.game)
        self.assertEqual(report.exe['version'], '1.21.0.0')
        self.assertEqual(report.exe['size'], exe.stat().st_size)
        self.assertNotIn('executable', ' '.join(report.warnings))
        self.assertIn('Game executable: ARX.EXE, file version 1.21.0.0 (hint only)',
                      game_check.format_report(report))
        exe.write_bytes(fake_exe(1, 0, 1, 0))
        report = game_check.inspect_game(self.game)
        self.assertTrue(report.suitable)
        self.assertTrue(any('reports version 1.0.1.0' in text for text in report.warnings))

    def test_each_archive_is_used_once(self):
        synthetic.make_game(self.game)
        synthetic.make_pak(self.game / 'speech_default.pak', {'speech/more.txt': b'more'})
        names = [p.name for p in game_data.GameData(self.game).archives]
        self.assertEqual(names, ['data.pak', 'data2.pak', 'loc.pak', 'sfx.pak',
                                 'speech.pak', 'speech_default.pak'])
        roles = {a['name']: a['role'] for a in game_check.inspect_game(self.game).archives}
        self.assertEqual(roles['data2.pak'], 'data2')
        self.assertEqual(roles['data.pak'], 'data')

    def test_check_only_exit_codes(self):
        synthetic.make_game(self.game)
        for expected in (0, 2):
            output = io.StringIO()
            with patch.object(sys, 'argv', ['setup_game.py', '--check-only', '--game',
                                            str(self.game)]), contextlib.redirect_stdout(output):
                self.assertEqual(setup_game.main(), expected)
            self.assertIn('Archives:', output.getvalue())
            (self.game / 'loc.pak').unlink(missing_ok=True)


class PackageTests(SyntheticCase):
    def test_packages_record_their_source_and_install(self):
        synthetic.make_game(self.game)
        (self.game / 'misc').mkdir()
        (self.game / 'misc/Loose.txt').write_bytes(b'loose')
        card = self.root / 'card'
        card.mkdir()
        output = self.root / 'out'
        setup_game.create_packages(self.game, output, card, lambda _text: None)

        root_info = (output / 'BUILD-INFO.txt').read_text(encoding='utf-8')
        tree_info = (output / 'sdcard/3ds/arx/BUILD-INFO.txt').read_text(encoding='utf-8')
        self.assertTrue(root_info.startswith(tree_info))
        self.assertIn('Port version: 9.8.7', tree_info)
        self.assertIn(md5(self.game / 'data.pak'), tree_info)
        self.assertIn('Suitable: ', tree_info)
        self.assertIn('Port overrides generated: 3 (all verified by SHA-256)', tree_info)
        self.assertIn('Unpacked files: 1 ', tree_info)
        self.assertIn('PRIVATE:', tree_info)
        self.assertNotIn('SD card:', tree_info)
        self.assertIn('SD card:\n  Card: ', root_info)
        self.assertIn('Files updated: ', root_info)
        manifest = json.loads((output / 'SHA256.json').read_text())
        self.assertIn('3ds/arx/BUILD-INFO.txt', manifest)
        for mode in ('homebrew', 'fbi'):
            with zipfile.ZipFile(output / ('arx-3ds-' + mode + '-PRIVATE.zip')) as archive:
                self.assertIsNone(archive.testzip())
                self.assertEqual(archive.read('3ds/arx/BUILD-INFO.txt'),
                                 (output / 'sdcard/3ds/arx/BUILD-INFO.txt').read_bytes())
        self.assertEqual((card / '3ds/arx' / synthetic.PATCH_SOURCE).read_bytes(),
                         synthetic.PATCHED)
        self.assertEqual((card / '3ds/arx/BUILD-INFO.txt').read_text(encoding='utf-8'), tree_info)
        self.assertEqual((card / '3ds/arx/misc/loose.txt').read_bytes(), b'loose')

    def test_without_card_and_without_runtime_version(self):
        synthetic.make_game(self.game)
        (self.app / 'runtime/VERSION.txt').unlink()
        manifest = json.loads((self.app / 'runtime/SHA256.json').read_text())
        del manifest['VERSION.txt']
        (self.app / 'runtime/SHA256.json').write_text(json.dumps(manifest))
        output = self.root / 'out'
        setup_game.create_packages(self.game, output, progress=lambda _text: None)
        info = (output / 'BUILD-INFO.txt').read_text(encoding='utf-8')
        self.assertIn('Port version: unknown', info)
        self.assertIn('not installed (no card selected)', info)

    def test_unsuitable_game_creates_nothing(self):
        synthetic.make_game(self.game, patch_source=b'changed')
        output = self.root / 'out'
        with self.assertRaisesRegex(ValueError, 'not suitable'):
            setup_game.create_packages(self.game, output, progress=lambda _text: None)
        self.assertFalse(output.exists())

    def test_home_folder_is_hidden(self):
        with patch('build_info.Path.home', return_value=self.root):
            self.assertEqual(build_info.short_path(self.root / 'Games/Arx'), '~/Games/Arx')


class CardTests(SyntheticCase):
    def test_marked_cards_are_found_and_broken_drives_skipped(self):
        class Broken:
            def __truediv__(self, _name):
                raise OSError('empty reader')

        for name in ('homebrew', 'custom', 'plain', 'stock'):
            (self.root / name).mkdir()
        (self.root / 'stock/Nintendo 3DS').mkdir()
        (self.root / 'homebrew/boot.3dsx').write_bytes(b'x')
        (self.root / 'custom/luma').mkdir()
        roots = [Broken()] + [self.root / n for n in ('homebrew', 'custom', 'plain', 'stock')]
        with patch('setup_game.card_roots', return_value=roots):
            # The unmodified console's card is recognised, but never installed to unasked.
            self.assertEqual(setup_game.cards(), [self.root / 'custom', self.root / 'homebrew'])
            self.assertEqual([card.path.name for card in setup_game.all_cards()],
                             ['custom', 'homebrew', 'stock'])

    def test_card_traces(self):
        card = self.root / 'card'
        card.mkdir()
        empty = setup_game.inspect_card(card)
        self.assertEqual((empty.console, empty.cfw, empty.arx, empty.traces),
                         (False, False, False, []))
        (card / 'Nintendo 3DS').mkdir()
        (card / '3ds/arx').mkdir(parents=True)
        stock = setup_game.inspect_card(card)
        self.assertEqual((stock.console, stock.cfw, stock.arx), (True, False, True))
        self.assertGreater(stock.free, 0)
        for name, folder in (('boot.firm', False), ('luma', True), ('boot.3dsx', False)):
            with self.subTest(trace=name):
                path = card / name
                path.mkdir() if folder else path.write_bytes(b'x')
                found = setup_game.inspect_card(card)
                self.assertTrue(found.cfw)
                self.assertEqual(found.cfw_traces, [name + ('/' if folder else '')])
                path.rmdir() if folder else path.unlink()
        # A folder where a file is expected is not a trace.
        (card / 'boot.firm').mkdir()
        self.assertFalse(setup_game.inspect_card(card).cfw)

    def run_cli(self, *arguments):
        output, errors = io.StringIO(), io.StringIO()
        argv = ['setup_game.py', '--game', str(self.game), *arguments]
        with patch.object(sys, 'argv', argv), contextlib.redirect_stdout(output), \
                contextlib.redirect_stderr(errors):
            self.assertEqual(setup_game.main(), 0)
        return output.getvalue(), errors.getvalue()

    def test_command_line_installs_only_to_custom_firmware(self):
        synthetic.make_game(self.game)
        card = self.root / 'card'
        (card / 'Nintendo 3DS').mkdir(parents=True)

        def info(name):
            return (self.root / name / 'BUILD-INFO.txt').read_text(encoding='utf-8')

        with patch('setup_game.card_roots', return_value=[]):
            self.run_cli('--output', str(self.root / 'none'))
        self.assertIn('not installed (no card with custom firmware found)', info('none'))
        with patch('setup_game.card_roots', return_value=[card]):
            printed, _ = self.run_cli('--output', str(self.root / 'stock'))
        self.assertIn('shows no custom firmware', printed)
        self.assertIn('not installed (card at %s shows no custom firmware)' % card, info('stock'))
        self.assertFalse((card / '3ds').exists())
        # An explicit --sd is the user's decision: warn and copy.
        _, warnings = self.run_cli('--output', str(self.root / 'forced'), '--sd', str(card))
        self.assertIn('WARNING', warnings)
        self.assertIn('Custom firmware traces: none', info('forced'))
        self.assertTrue((card / '3ds/arx/arx.3dsx').is_file())
        (card / 'luma').mkdir()
        (card / 'boot.firm').write_bytes(b'x')
        with patch('setup_game.card_roots', return_value=[card]):
            self.run_cli('--output', str(self.root / 'ready'))
        self.assertIn('Custom firmware traces: boot.firm, luma/', info('ready'))

    def test_appledouble_files_are_removed_on_macos(self):
        tree, card = self.root / 'tree', self.root / 'card'
        tree.mkdir()
        card.mkdir()
        (tree / '3ds/arx').mkdir(parents=True)
        (tree / '3ds/arx/arx.3dsx').write_bytes(b'new')
        (card / '3ds/arx').mkdir(parents=True)
        sidecar = b'\x00\x05\x16\x07' + b'metadata'
        for name in ('._3ds', '3ds/._arx', '3ds/arx/._arx.3dsx', '._unrelated'):
            (card / name).write_bytes(sidecar)
        # A user's own file that merely starts with "._" is not an AppleDouble sidecar.
        (tree / '3ds/arx/notes.txt').write_bytes(b'new')
        (card / '3ds/arx/._notes.txt').write_bytes(b'my own file')
        with patch('setup_game.sys.platform', 'darwin'):
            setup_game.install(tree, card, self.root / 'backup')
        for name in ('._3ds', '3ds/._arx', '3ds/arx/._arx.3dsx'):
            self.assertFalse((card / name).exists(), name)
        self.assertTrue((card / '._unrelated').exists())
        self.assertTrue((card / '3ds/arx/._notes.txt').exists())


class SourceBuildTests(SyntheticCase):
    def test_engine_without_alignment_flag_is_rejected(self):
        cache = self.root / 'CMakeCache.txt'
        cache.write_text('CMAKE_CXX_FLAGS:STRING=' + build_source.ARCH_FLAGS + '\n')
        build_source.check_flags(self.root)
        cache.write_text('CMAKE_CXX_FLAGS:STRING=-march=armv6k\n')
        with self.assertRaises(ValueError):
            build_source.check_flags(self.root)


if __name__ == '__main__':
    unittest.main()
