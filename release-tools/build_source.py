#!/usr/bin/env python3
"""Build the public engine/runtime. Native macOS/Linux; Windows through WSL2."""
import argparse
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import runpy
import shutil
import signal
import ssl
import subprocess
import sys
import tarfile
import threading
import urllib.request

from i18n import Localized, LocalizedError

ROOT = Path(__file__).resolve().parents[1]
REPOS = {
    'zlib': ('https://github.com/madler/zlib.git', 'v1.3.1',
             '51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf'),
    'freetype': ('https://github.com/freetype/freetype.git', 'VER-2-14-1',
                 '526ec5c47b9ebccc4754c85ac0c0cdf7c85a5e9b'),
    'glm': ('https://github.com/g-truc/glm.git', '1.0.3',
            '8d1fd52e5ab5590e2c81768ace50c72bae28f2ed'),
}
# The complete flag set: it replaces the toolchain defaults. Without -mno-unaligned-access
# the console crashes with an alignment fault when reading packed save and level fields.
ARCH_FLAGS = ('-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -mword-relocations '
              '-ffunction-sections -mno-unaligned-access -D__3DS__')
FLAG_ARGS = ['-DCMAKE_C_FLAGS=' + ARCH_FLAGS, '-DCMAKE_CXX_FLAGS=' + ARCH_FLAGS]
BOOST_VERSION_DIR = 'boost_1_92_0'
BOOST_URL = 'https://archives.boost.io/release/1.92.0/source/' + BOOST_VERSION_DIR + '.tar.bz2'
BOOST_SHA = '5c1d40cb8e19adbf740a4ec2da35b3e58f3f5804b1dce44deb53df72193cbc6c'
# A graphical app on macOS starts with a very short PATH.
STANDARD_TOOL_DIRS = ('/opt/homebrew/bin', '/usr/local/bin', '/usr/bin', '/bin',
                      '/Applications/CMake.app/Contents/bin')  # the installer from cmake.org
HOST_TOOLS = ('makerom', 'ctrtool', 'bannertool')
PACKAGE_ART = ('icon.png', 'banner.png', 'banner.wav')
CA_BUNDLES = ('/etc/ssl/cert.pem', '/etc/ssl/certs/ca-certificates.crt',
              '/etc/pki/tls/certs/ca-bundle.crt')


class BuildError(Exception):
    """A build step failed."""


class LocalizedBuildError(Localized, BuildError):
    """A failed build step the window can explain in the user's language."""


class BuildCancelled(BuildError):
    def __init__(self):
        super().__init__('Build cancelled')


def console_log(line):
    print(line, flush=True)


def tool_environment(devkitpro, base=None):
    """The environment for build tools, with the usual tool folders added to PATH."""
    devkitpro = Path(devkitpro)
    env = dict(os.environ if base is None else base)
    env['DEVKITPRO'] = str(devkitpro)
    env['DEVKITARM'] = str(devkitpro / 'devkitARM')
    env['GIT_TERMINAL_PROMPT'] = '0'
    folders = [str(devkitpro / 'tools/bin'), *env.get('PATH', '').split(os.pathsep)]
    if os.name != 'nt':
        folders += STANDARD_TOOL_DIRS
    folders.append(str(devkitpro / 'devkitARM/bin'))
    env['PATH'] = os.pathsep.join(dict.fromkeys(f for f in folders if f))
    if getattr(sys, 'frozen', False) and sys.platform.startswith('linux'):
        # PyInstaller points the loader at its own libraries; system tools need theirs.
        original = env.pop('LD_LIBRARY_PATH_ORIG', None)
        env.pop('LD_LIBRARY_PATH', None)
        if original:
            env['LD_LIBRARY_PATH'] = original
    return env


def find_tool(name, env):
    return shutil.which(name, path=env.get('PATH', ''))


def _descendants(pid):
    try:
        listing = subprocess.run(['ps', '-A', '-o', 'pid=,ppid='], capture_output=True,
                                 text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return []
    children = {}
    for line in listing.splitlines():
        child, parent = map(int, line.split())
        children.setdefault(parent, []).append(child)
    found, queue = [], [pid]
    while queue:
        for child in children.get(queue.pop(), []):
            found.append(child)
            queue.append(child)
    return found


def _terminate(process):
    """Stop a process together with everything it started."""
    if os.name == 'nt':
        process.kill()
        return
    # Ninja puts its jobs into their own process groups, so list the children first.
    pids = [process.pid, *_descendants(process.pid)]

    def send(number):
        with contextlib.suppress(OSError):
            os.killpg(process.pid, number)
        for pid in pids:
            with contextlib.suppress(OSError):
                os.kill(pid, number)

    send(signal.SIGTERM)
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        pass
    send(signal.SIGKILL)


class Runner:
    """Runs build commands, sending their output to a log callback."""

    def __init__(self, env, log=console_log, cancel=None):
        self.env = env
        self.log = log
        self.cancel = cancel or threading.Event()

    def check_cancelled(self):
        if self.cancel.is_set():
            raise BuildCancelled

    def run(self, args, capture=False):
        """Run one command. With capture=True its output is returned as well."""
        self.check_cancelled()
        args = [str(a) for a in args]
        self.log('+ ' + ' '.join(args))
        lines = []
        try:
            process = subprocess.Popen(
                args, env=self.env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace',
                start_new_session=os.name != 'nt')
        except OSError as error:
            raise LocalizedBuildError('Cannot run {command}: {error}',
                                      command=args[0], error=error) from error
        finished = threading.Event()

        def watch():
            while not finished.is_set():
                if self.cancel.wait(0.2):
                    _terminate(process)
                    return

        watcher = threading.Thread(target=watch, daemon=True)
        watcher.start()
        try:
            for line in process.stdout:
                line = line.rstrip('\n')
                self.log(line)
                if capture:
                    lines.append(line)
            process.wait()
        finally:
            finished.set()
            if process.poll() is None:
                _terminate(process)
                process.wait()
            watcher.join()
            process.stdout.close()
        self.check_cancelled()
        if process.returncode:
            raise LocalizedBuildError('Command failed with exit code {code}: {command}',
                                      code=process.returncode, command=' '.join(args[:4]))
        return '\n'.join(lines)


def check_flags(build):
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace')
    for line in cache.splitlines():
        if (line.startswith('CMAKE_CXX_FLAGS:')
                and '-mno-unaligned-access' in line.split('=', 1)[1].split()):
            return
    raise LocalizedError('The engine was configured without -mno-unaligned-access: {path}',
                         path=build)


def _clone(runner, sources, name):
    url, tag, sha = REPOS[name]
    destination = sources / name
    if not destination.exists():
        # Clone aside first: an interrupted clone must not look finished next time.
        partial = sources / (name + '.partial')
        shutil.rmtree(partial, ignore_errors=True)
        runner.run(['git', 'clone', '--depth', '1', '--branch', tag, url, partial])
        partial.replace(destination)
    head = runner.run(['git', '-C', destination, 'rev-parse', 'HEAD'], capture=True).strip()
    if head.splitlines()[-1] != sha:
        raise LocalizedError('Wrong dependency revision: {name}', name=name)


def _ssl_context():
    """A frozen app cannot rely on the certificate path of the Python that built it."""
    context = ssl.create_default_context()
    for bundle in CA_BUNDLES:
        if os.path.isfile(bundle):
            context.load_verify_locations(bundle)
    return context


def _download_boost(runner, archive):
    if not archive.exists():
        runner.log('Downloading ' + BOOST_URL)
        partial = archive.with_name(archive.name + '.partial')
        with urllib.request.urlopen(BOOST_URL, timeout=60, context=_ssl_context()) as source, \
                partial.open('wb') as output:
            total = int(source.headers.get('Content-Length') or 0)
            done = reported = 0
            while chunk := source.read(1024 * 1024):
                runner.check_cancelled()
                output.write(chunk)
                done += len(chunk)
                if done - reported >= 20 * 1024 * 1024:
                    reported = done
                    runner.log('  %d of %d MB' % (done >> 20, total >> 20))
        partial.replace(archive)
    with archive.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != BOOST_SHA:
            archive.unlink()
            raise LocalizedError('Boost download checksum mismatch')


def _unpack_boost(runner, archive, sources):
    """Extract the Boost headers, the only part the engine uses."""
    boost = sources / BOOST_VERSION_DIR
    if boost.exists():
        return boost
    partial = sources / (BOOST_VERSION_DIR + '.partial')
    shutil.rmtree(partial, ignore_errors=True)
    runner.log('Unpacking the Boost headers')

    def headers(tar):
        for member in tar:
            runner.check_cancelled()
            if member.name.startswith(BOOST_VERSION_DIR + '/boost/'):
                yield member

    with tarfile.open(archive) as tar:
        tar.extractall(partial, members=headers(tar), filter='data')
    (partial / BOOST_VERSION_DIR).replace(boost)
    shutil.rmtree(partial)
    return boost


def _build_dependencies(runner, source_root, work, prefix, toolchain, jobs):
    sources = work / 'sources'
    sources.mkdir(exist_ok=True)
    for name in REPOS:
        _clone(runner, sources, name)
    archive = sources / (BOOST_VERSION_DIR + '.tar.bz2')
    _download_boost(runner, archive)
    boost = _unpack_boost(runner, archive, sources)
    runner.check_cancelled()
    shutil.copytree(boost / 'boost', prefix / 'include/boost', dirs_exist_ok=True)
    shutil.copytree(sources / 'glm/glm', prefix / 'include/glm', dirs_exist_ok=True)

    def configure(source, build, extra):
        runner.run(['cmake', '-S', source, '-B', build, '-G', 'Ninja',
                    '-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain),
                    '-DCMAKE_POLICY_VERSION_MINIMUM=3.5', '-DCMAKE_BUILD_TYPE=Release',
                    '-DCMAKE_INSTALL_PREFIX=' + str(prefix),
                    '-DCMAKE_PREFIX_PATH=' + str(prefix)] + FLAG_ARGS + extra)
        runner.run(['cmake', '--build', build, '--parallel', jobs])
        runner.run(['cmake', '--install', build])

    configure(sources / 'zlib', work / 'zlib', ['-DZLIB_BUILD_EXAMPLES=OFF'])
    configure(sources / 'freetype', work / 'freetype', [
        '-DFT_DISABLE_BROTLI=ON', '-DFT_DISABLE_BZIP2=ON', '-DFT_DISABLE_PNG=ON',
        '-DFT_DISABLE_HARFBUZZ=ON', '-DZLIB_LIBRARY=' + str(prefix / 'lib/libzlibstatic.a'),
        '-DZLIB_INCLUDE_DIR=' + str(prefix / 'include')])
    configure(source_root / 'tools/3ds/openal-soft-ctr', work / 'openal',
              ['-DLIBTYPE=STATIC', '-DALSOFT_CONFIG=OFF', '-DUTILS=OFF', '-DEXAMPLES=OFF'])


def _build_engine_binary(runner, source_root, work, prefix, toolchain, glm, jobs):
    # The native POSIX filesystem does not need a Boost.Filesystem library.
    # Only Boost headers are used.
    boost_config = work / 'boost-config'
    boost_config.mkdir(exist_ok=True)
    (boost_config / 'BoostConfig.cmake').write_text(
        'set(Boost_FOUND TRUE)\nset(Boost_VERSION 1.92.0)\n'
        'set(Boost_VERSION_STRING 1.92.0)\nset(Boost_INCLUDE_DIRS "'
        + (prefix / 'include').as_posix() + '")\nset(Boost_LIBRARIES "")\n')
    (boost_config / 'BoostConfigVersion.cmake').write_text(
        'set(PACKAGE_VERSION 1.92.0)\nset(PACKAGE_VERSION_COMPATIBLE TRUE)\n')
    build = work / 'engine'
    zlib = prefix / 'lib/libzlibstatic.a'
    if not zlib.is_file():
        zlib = prefix / 'lib/libz.a'
    runner.run(['cmake', '-S', source_root / 'ArxLibertatis', '-B', build, '-G', 'Ninja',
                '-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain),
                '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
                '-DCMAKE_PREFIX_PATH=' + str(prefix), '-DBoost_DIR=' + str(boost_config),
                '-DGLM_INCLUDE_DIR=' + str(glm), '-DZLIB_LIBRARY=' + str(zlib),
                '-DZLIB_INCLUDE_DIR=' + str(prefix / 'include'),
                '-DFREETYPE_LIBRARIES=' + str(prefix / 'lib/libfreetype.a'),
                '-DFREETYPE_INCLUDE_DIRS=' + str(prefix / 'include/freetype2'),
                '-DOPENAL_LIBRARY=' + str(prefix / 'lib/libopenal.a'),
                '-DOPENAL_INCLUDE_DIR=' + str(prefix / 'include/AL'),
                '-DUSE_3DS=ON', '-DUSE_OPENAL=ON', '-DUSE_NATIVE_FS=ON', '-DUSE_LTO=OFF',
                '-DBUILD_TOOLS=OFF', '-DBUILD_TESTS=OFF', '-DBUILD_CRASHHANDLER=OFF',
                '-DBUILD_CRASHREPORTER=OFF', '-DSET_NOISY_WARNING_FLAGS=OFF',
                '-DDEBUG_EXTRA=OFF', '-DICON_TYPE=none',
                '-DUSE_CXX17_FROM_CHARS_FLOAT=ON'] + FLAG_ARGS)
    runner.run(['cmake', '--build', build, '--target', 'arx', '--parallel', jobs])
    check_flags(build)
    return build


def _build_host_tools(runner, source_root, work, prefix):
    if all((prefix / 'bin' / name).is_file() for name in HOST_TOOLS):
        return
    host = work / 'host-tools'
    # The script insists on an empty folder; remove what a failed run left behind.
    shutil.rmtree(host, ignore_errors=True)
    try:
        runner.run(['bash', source_root / 'tools/3ds/build-host-tools.sh', host, prefix])
    except BuildCancelled:
        raise
    except BuildError:
        for log_file in sorted(host.glob('build-*.log')):
            runner.log('== last lines of ' + log_file.name)
            for line in log_file.read_text(errors='replace').splitlines()[-30:]:
                runner.log(line)
        raise


def _placeholder_art(runner, source_root, art):
    """Run the art script in this process: a frozen app has no separate Python."""
    script = source_root / 'tools/3ds/gen-placeholder-art.py'
    runner.log('+ %s %s' % (script.name, art))
    output, saved = io.StringIO(), sys.argv
    sys.argv = [str(script), str(art)]
    try:
        with contextlib.redirect_stdout(output):
            runpy.run_path(str(script), run_name='__main__')
    finally:
        sys.argv = saved
        for line in output.getvalue().splitlines():
            runner.log(line)


def _package_art(runner, source_root, work):
    """The folder with the icon, banner and banner sound."""
    art = source_root / 'tools/3ds'
    if all((art / name).is_file() for name in PACKAGE_ART):
        runner.log('Package artwork: ' + str(art))
        return art
    runner.log('Package artwork is incomplete in the sources; using generated placeholders.')
    _placeholder_art(runner, source_root, work / 'art')
    return work / 'art'


def build(source_root, work, runtime_out, jobs=None, deps_prefix=None, glm_include=None,
          skip_host_tools=False, log=console_log, cancel=None, devkitpro=None):
    """Build the engine and both package formats into runtime_out.

    Downloads and build results in `work` are reused by the next run. Setting the
    `cancel` event stops the running command and raises BuildCancelled.
    """
    if os.name == 'nt':
        raise LocalizedBuildError('Building the engine from source is not supported on Windows.')
    source_root = Path(source_root).resolve()
    work = Path(work).resolve()
    work.mkdir(parents=True, exist_ok=True)
    jobs = jobs or min(os.cpu_count() or 2, 4)
    devkitpro = Path(devkitpro or os.environ.get('DEVKITPRO') or '/opt/devkitpro')
    toolchain = devkitpro / 'cmake/3DS.cmake'
    if not toolchain.is_file():
        raise LocalizedBuildError('Install devkitPro 3ds-dev first; 3DS.cmake was not found: '
                                  '{path}', path=toolchain)
    prefix = Path(deps_prefix).resolve() if deps_prefix else work / 'prefix'
    prefix.mkdir(parents=True, exist_ok=True)
    env = tool_environment(devkitpro)
    runner = Runner(env, log, cancel)
    if not deps_prefix:
        _build_dependencies(runner, source_root, work, prefix, toolchain, jobs)
    glm = Path(glm_include).resolve() if glm_include else prefix / 'include'
    engine = _build_engine_binary(runner, source_root, work, prefix, toolchain, glm, jobs)
    if not skip_host_tools:
        _build_host_tools(runner, source_root, work, prefix)
    env['ARX_3DS_PREFIX'] = os.environ.get('ARX_3DS_PREFIX', str(prefix))
    env['ART_DIR'] = str(_package_art(runner, source_root, work))
    env['LOGO_BIN'] = str(source_root / 'tools/3ds/logo.bin')
    package = work / 'package'
    runner.run(['bash', source_root / 'tools/3ds/make-3ds-packages.sh', engine, package])

    runtime = Path(runtime_out).resolve()
    runtime.mkdir(parents=True, exist_ok=True)
    # Without the manifest a half-updated runtime is never taken for a complete one.
    (runtime / 'SHA256.json').unlink(missing_ok=True)
    for name in ('arx.3dsx', 'arx.cia', 'BUILDINFO.txt'):
        shutil.copyfile(package / name, runtime / name)
    version = (source_root / 'ArxLibertatis/VERSION-3DS').read_text(encoding='utf-8').strip()
    (runtime / 'VERSION.txt').write_bytes((version + '\n').encode('utf-8'))
    manifest = {name: hashlib.sha256((runtime / name).read_bytes()).hexdigest()
                for name in ('arx.3dsx', 'arx.cia', 'VERSION.txt')}
    (runtime / 'SHA256.json').write_text(json.dumps(manifest, indent=2) + '\n')
    log('Runtime ready: ' + str(runtime))
    return runtime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, default=ROOT / 'build-public')
    parser.add_argument('--runtime-out', type=Path, default=ROOT / 'release-tools/runtime')
    parser.add_argument('--jobs', type=int, default=None)
    parser.add_argument('--deps-prefix', type=Path,
                        help='Use an existing 3DS zlib/freetype/OpenAL + Boost/GLM prefix')
    parser.add_argument('--glm-include', type=Path,
                        help='Optional GLM include directory for an existing prefix')
    parser.add_argument('--skip-host-tools', action='store_true',
                        help='Use makerom/ctrtool/bannertool already in PATH or ARX_3DS_PREFIX')
    args = parser.parse_args()
    if os.name == 'nt':
        parser.error('For source compilation, run this command inside WSL2. '
                     'The game installer runs natively on Windows.')
    build(ROOT, args.work, args.runtime_out, jobs=args.jobs, deps_prefix=args.deps_prefix,
          glm_include=args.glm_include, skip_host_tools=args.skip_host_tools)
    print('Run release-tools/setup_game.py --game YOUR_GAME_DIRECTORY')


if __name__ == '__main__':
    try:
        main()
    except (BuildError, ValueError, OSError) as error:
        raise SystemExit(str(error))
    except KeyboardInterrupt:
        raise SystemExit('Build cancelled')
