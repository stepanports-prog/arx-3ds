import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import zipfile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_app
import build_source
import engine_build
import setup_game
import synthetic
from test_check import SyntheticCase

TOOLS = ('cmake', 'ninja', 'git', 'bash', 'make', 'cc', 'c++')


def write(path, data=b'x'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def make_zip(path, files, symlinks=()):
    with zipfile.ZipFile(path, 'w') as archive:
        for name, data in files.items():
            info = zipfile.ZipInfo(name)
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            archive.writestr(info, data)
        for name in symlinks:
            info = zipfile.ZipInfo(name)
            info.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive.writestr(info, '/etc')
    return path


class TemporaryCase(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()

    def patch(self, *args, **kwargs):
        patcher = patch.object(*args, **kwargs)
        patcher.start()
        self.addCleanup(patcher.stop)


class PrerequisiteTests(TemporaryCase):
    def setUp(self):
        super().setUp()
        self.devkitpro = self.root / 'devkitpro'
        for name in engine_build.DEVKITPRO_FILES:
            write(self.devkitpro / name)
        self.bin = self.root / 'bin'
        for name in TOOLS:
            tool = write(self.bin / (name + ('.exe' if os.name == 'nt' else '')))
            tool.chmod(0o755)
        self.patch(engine_build, 'DEVKITPRO_DEFAULT', self.root / 'absent')
        self.patch(engine_build, 'build_supported', return_value=True)
        self.patch(engine_build, '_command_line_tools_present', return_value=True)
        self.patch(build_source, 'STANDARD_TOOL_DIRS', ())
        environment = patch.dict(os.environ, {'DEVKITPRO': str(self.devkitpro),
                                              'PATH': str(self.bin)})
        environment.start()
        self.addCleanup(environment.stop)

    def test_everything_present(self):
        self.assertEqual(engine_build.find_devkitpro(), self.devkitpro)
        needs = engine_build.prerequisites()
        self.assertEqual(needs.missing, [])
        self.assertTrue(needs.ready)

    def test_incomplete_devkitpro(self):
        (self.devkitpro / 'libctru/lib/libcitro3d.a').unlink()
        self.assertIsNone(engine_build.find_devkitpro())
        needs = engine_build.prerequisites()
        self.assertFalse(needs.ready)
        self.assertEqual([item.name for item in needs.missing],
                         ['devkitPro with the 3ds-dev packages'])
        self.assertIn('3ds-dev', needs.missing[0].hint)

    def test_missing_tool_is_named(self):
        for path in self.bin.glob('ninja*'):
            path.unlink()
        needs = engine_build.prerequisites()
        self.assertEqual([item.name for item in needs.missing], ['Ninja'])

    def test_windows_is_not_supported(self):
        engine_build.build_supported.return_value = False
        needs = engine_build.prerequisites()
        self.assertFalse(needs.supported)
        self.assertFalse(needs.ready)
        self.assertIn('Windows', needs.note)
        with self.assertRaisesRegex(build_source.BuildError, 'Windows'):
            engine_build.build_engine(lambda _line: None, work=self.root / 'work')
        self.assertIn('ERROR:', engine_build.log_path(self.root / 'work').read_text('utf-8'))

    def test_tool_folders_are_added_to_path(self):
        env = build_source.tool_environment(self.devkitpro, {'PATH': 'here'})
        folders = env['PATH'].split(os.pathsep)
        self.assertEqual(folders[:2], [str(self.devkitpro / 'tools/bin'), 'here'])
        self.assertEqual(folders[-1], str(self.devkitpro / 'devkitARM/bin'))


class SourceArchiveTests(TemporaryCase):
    FILES = {'ArxLibertatis/VERSION-3DS': '1.2.3\n', 'tools/3ds/make.sh': 'exit 0\n'}

    def test_unpacked_once(self):
        archive = make_zip(self.root / 'source.zip', self.FILES)
        tree = engine_build.unpack_sources(archive, self.root / 'work')
        self.assertEqual(tree, self.root / 'work/source-1.2.3')
        script = tree / 'tools/3ds/make.sh'
        self.assertEqual(script.read_text(), 'exit 0\n')
        if os.name != 'nt':
            self.assertTrue(os.access(script, os.X_OK))
        script.write_text('kept')
        engine_build.unpack_sources(archive, self.root / 'work')
        self.assertEqual(script.read_text(), 'kept')
        # Other sources under the same version replace the old copy.
        make_zip(archive, dict(self.FILES, **{'tools/3ds/make.sh': 'exit 1\n'}))
        engine_build.unpack_sources(archive, self.root / 'work')
        self.assertEqual(script.read_text(), 'exit 1\n')

    def test_unsafe_archives_are_refused(self):
        for name in ('../evil', '/evil', 'a/../../evil', 'C:/evil', 'a\\..\\evil'):
            with self.subTest(name=name):
                archive = make_zip(self.root / 'bad.zip', dict(self.FILES, **{name: 'x'}))
                with self.assertRaisesRegex(ValueError, 'Unsafe'):
                    engine_build.unpack_sources(archive, self.root / 'work')
        archive = make_zip(self.root / 'bad.zip', self.FILES, symlinks=['link'])
        with self.assertRaisesRegex(ValueError, 'Unsafe'):
            engine_build.unpack_sources(archive, self.root / 'work')
        self.assertFalse((self.root / 'work').exists())
        self.assertFalse((self.root / 'evil').exists())

    def test_archive_check_before_bundling(self):
        archive = make_zip(self.root / 'source.zip', self.FILES)
        build_app.check_source_zip(archive, '1.2.3')
        with self.assertRaisesRegex(ValueError, 'version 1.2.3'):
            build_app.check_source_zip(archive, '1.2.4')
        for name in ('data/speech.PAK', 'save/game.sav', 'out/arx.cia', 'a.3dsx', 'level.fts'):
            with self.subTest(name=name):
                make_zip(archive, dict(self.FILES, **{name: 'x'}))
                with self.assertRaisesRegex(ValueError, 'must not be shipped'):
                    build_app.check_source_zip(archive, '1.2.3')

    def test_clean_checkout_is_packed_without_runtime(self):
        tree = self.root / 'tree'
        for name in ('ArxLibertatis/VERSION-3DS', 'ArxLibertatis/AGENTS.md',
                     'tools/3ds/icon.png', 'release-tools/app.py',
                     'release-tools/runtime/arx.cia', 'release-tools/__pycache__/a.pyc',
                     'LICENSE'):
            write(tree / name)
        build_app.zip_current_tree(tree, self.root / 'source.zip')
        with zipfile.ZipFile(self.root / 'source.zip') as archive:
            self.assertEqual(sorted(archive.namelist()),
                             ['ArxLibertatis/VERSION-3DS', 'LICENSE', 'release-tools/app.py',
                              'tools/3ds/icon.png'])


@unittest.skipIf(os.name == 'nt', 'the engine is not built on Windows')
class RunnerTests(TemporaryCase):
    def test_output_is_logged_and_failures_are_reported(self):
        lines = []
        runner = build_source.Runner(dict(os.environ), lines.append)
        runner.run([sys.executable, '-c', 'import sys;print(1);print(2,file=sys.stderr)'])
        self.assertEqual(sorted(lines[1:]), ['1', '2'])
        with self.assertRaisesRegex(build_source.BuildError, 'exit code 3'):
            runner.run([sys.executable, '-c', 'raise SystemExit(3)'])

    def test_cancel_stops_the_whole_process_tree(self):
        cancel, lines = threading.Event(), []
        runner = build_source.Runner(dict(os.environ), lines.append, cancel)
        # A grandchild in its own process group, the way ninja starts its jobs.
        script = ('import subprocess,sys,time;'
                  'p=subprocess.Popen(["sleep","60"],process_group=0);'
                  'print(p.pid,flush=True);time.sleep(60)')
        threading.Timer(1.5, cancel.set).start()
        started = time.monotonic()
        with self.assertRaisesRegex(build_source.BuildCancelled, 'Build cancelled'):
            runner.run([sys.executable, '-c', script])
        self.assertLess(time.monotonic() - started, 15)
        time.sleep(0.5)
        with self.assertRaises(ProcessLookupError):
            os.kill(int(lines[1]), 0)


class BuiltRuntimeTests(SyntheticCase):
    def test_packages_use_the_given_runtime(self):
        synthetic.make_game(self.game)
        runtime = self.root / 'built'
        files = {'arx.3dsx': b'built 3dsx', 'arx.cia': b'built cia', 'VERSION.txt': b'9.9.9\n'}
        for name, data in files.items():
            write(runtime / name, data)
        (runtime / 'SHA256.json').write_text(
            json.dumps({name: synthetic.sha256(data) for name, data in files.items()}))
        (runtime / 'TOOLCHAIN.json').write_text(json.dumps(
            {'devkitpro': str(Path.home() / 'devkitpro'), 'compiler': 'arm-none-eabi-gcc 16'}))
        output = self.root / 'out'
        setup_game.create_packages(self.game, output, progress=lambda _text: None,
                                   runtime=runtime)
        self.assertEqual((output / 'sdcard/cias/arx.cia').read_bytes(), b'built cia')
        self.assertEqual((output / 'sdcard/3ds/arx/arx.3dsx').read_bytes(), b'built 3dsx')
        info = (output / 'BUILD-INFO.txt').read_text(encoding='utf-8')
        self.assertIn('Port version: 9.9.9', info)
        self.assertIn('Origin: built from source on this computer', info)
        self.assertIn('devkitARM: arm-none-eabi-gcc 16', info)
        self.assertIn('devkitPro: ~/devkitpro', info)
        (runtime / 'arx.cia').write_bytes(b'damaged')
        with self.assertRaisesRegex(ValueError, 'Damaged release runtime'):
            setup_game.create_packages(self.game, self.root / 'again',
                                       progress=lambda _text: None, runtime=runtime)


if __name__ == '__main__':
    unittest.main()
