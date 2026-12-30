"""Build the engine from the source code shipped with the app."""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import sys
import threading
from typing import NamedTuple
import zipfile

import build_source
from build_source import BuildCancelled, BuildError, LocalizedBuildError
from i18n import Joined, LocalizedError, Message

HERE = Path(__file__).resolve().parent
SOURCE_ZIP = HERE / 'source/arx-3ds-source.zip'
VERSION_ENTRY = 'ArxLibertatis/VERSION-3DS'
SOURCE_MARKERS = ('ArxLibertatis/CMakeLists.txt', 'tools/3ds/make-3ds-packages.sh')
DEVKITPRO_DEFAULT = Path('/opt/devkitpro')
DEVKITPRO_FILES = ('cmake/3DS.cmake', 'devkitARM/bin/arm-none-eabi-gcc',
                   'devkitARM/bin/arm-none-eabi-g++', 'libctru/lib/libctru.a',
                   'libctru/lib/libcitro3d.a', 'portlibs/3ds/bin/arm-none-eabi-pkg-config',
                   'tools/bin/pkg-config', 'tools/bin/3dsxtool', 'tools/bin/smdhtool')
DEVKITPRO_GUIDE = 'https://devkitpro.org/wiki/Getting_Started'
WINDOWS_NOTE = Message('Building the engine from source is not supported on Windows yet. '
                       'Use the included engine, or build on macOS or Linux.')
NO_SOURCES_NOTE = Message('The engine source code is not part of this copy of the app. '
                          'Use the included engine, or run from the source repository.')
TOOLCHAIN_FILE = 'TOOLCHAIN.json'


class Requirement(NamedTuple):
    name: str
    path: str | None
    hint: str
    key: str = ''  # stable name, used to choose how to install it


class Prerequisites(NamedTuple):
    items: list
    supported: bool = True
    note: str = ''

    @property
    def missing(self):
        return [item for item in self.items if item.path is None]

    @property
    def ready(self):
        return self.supported and not self.missing


def build_supported():
    return os.name != 'nt'


def find_devkitpro():
    """The devkitPro folder with everything the build needs, or None."""
    for candidate in (os.environ.get('DEVKITPRO'), DEVKITPRO_DEFAULT):
        if candidate and all((Path(candidate) / name).is_file() for name in DEVKITPRO_FILES):
            return Path(candidate)
    return None


def _command_line_tools_present():
    """macOS has stand-ins in /usr/bin that only work once developer tools are installed."""
    try:
        return subprocess.run(['/usr/bin/xcode-select', '-p'], capture_output=True,
                              timeout=20).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


def _find_host_tool(name, env):
    path = build_source.find_tool(name, env)
    if (path and sys.platform == 'darwin' and name in ('git', 'make', 'cc', 'c++')
            and Path(path).parent == Path('/usr/bin') and not _command_line_tools_present()):
        return None
    return path


def _bundled_or_repository():
    if not getattr(sys, 'frozen', False):
        root = HERE.parent
        if all((root / name).is_file() for name in SOURCE_MARKERS):
            return root
    return SOURCE_ZIP if SOURCE_ZIP.is_file() else None


def prerequisites():
    """What has to be installed on this computer to build the engine."""
    if not build_supported():
        return Prerequisites([], False, WINDOWS_NOTE)
    if _bundled_or_repository() is None:
        return Prerequisites([], False, NO_SOURCES_NOTE)
    devkitpro = find_devkitpro()
    env = build_source.tool_environment(devkitpro or DEVKITPRO_DEFAULT)
    if sys.platform == 'darwin':
        compiler = git = make = Message(
            'Install the Xcode Command Line Tools: xcode-select --install')
        build_tools = Message('For example: brew install cmake ninja')
    else:
        compiler = make = Message('For example: sudo apt install build-essential')
        git = Message('For example: sudo apt install git')
        build_tools = Message('For example: sudo apt install cmake ninja-build')
    items = [Requirement(
        Message('devkitPro with the 3ds-dev packages'), str(devkitpro) if devkitpro else None,
        Message('Install devkitPro, then the "3ds-dev" package group: {url}',
                url=DEVKITPRO_GUIDE), 'devkitpro')]
    for title, tool, hint in (
            ('CMake', 'cmake', build_tools), ('Ninja', 'ninja', build_tools),
            ('Git', 'git', git),
            ('Bash', 'bash', Message('Install bash with your package manager.')),
            ('Make', 'make', make), (Message('C compiler (cc)'), 'cc', compiler),
            (Message('C++ compiler (c++)'), 'c++', compiler)):
        items.append(Requirement(title, _find_host_tool(tool, env), hint, tool))
    return Prerequisites(items)


def default_work_dir():
    if sys.platform == 'win32':
        base = Path(os.environ.get('LOCALAPPDATA') or Path.home() / 'AppData/Local')
        return base / 'Arx 3DS Builder'
    if sys.platform == 'darwin':
        return Path.home() / 'Library/Caches/Arx 3DS Builder'
    base = Path(os.environ.get('XDG_CACHE_HOME') or Path.home() / '.cache')
    return base / 'arx-3ds-builder'


def log_path(work=None):
    return Path(work or default_work_dir()) / 'build.log'


def _checked_members(archive):
    """The archive entries, after making sure none can leave the destination folder."""
    for member in archive.infolist():
        name = PurePosixPath(member.filename)
        if (name.is_absolute() or '\\' in member.filename
                or any(part == '..' or ':' in part for part in name.parts)
                or stat.S_ISLNK(member.external_attr >> 16)):
            raise LocalizedError('Unsafe path in the source archive: {name}',
                                 name=member.filename)
        yield member


def unpack_sources(archive_path, work):
    """Unpack the source archive into <work>/source-<version> and return that folder."""
    work = Path(work)
    with Path(archive_path).open('rb') as stream:
        checksum = hashlib.file_digest(stream, 'sha256').hexdigest()
    with zipfile.ZipFile(archive_path) as archive:
        members = list(_checked_members(archive))
        version = archive.read(VERSION_ENTRY).decode('utf-8').strip()
        if not version or any(c not in '0123456789.-+abcdefghijklmnopqrstuvwxyz' for c in version):
            raise LocalizedError('Unexpected version in the source archive: {version}',
                                 version=version)
        destination = work / ('source-' + version)
        marker = destination / '.unpacked'
        stamp = version + ' ' + checksum + '\n'
        if marker.is_file() and marker.read_text(encoding='utf-8') == stamp:
            return destination
        partial = work / (destination.name + '.partial')
        shutil.rmtree(partial, ignore_errors=True)
        partial.mkdir(parents=True)
        for member in members:
            target = Path(archive.extract(member, partial))
            if target.suffix == '.sh':
                target.chmod(target.stat().st_mode | 0o755)
    (partial / '.unpacked').write_text(stamp, encoding='utf-8')
    shutil.rmtree(destination, ignore_errors=True)
    partial.replace(destination)
    return destination


def source_tree(work):
    """The folder with the engine sources: the repository, or the unpacked bundled copy."""
    source = _bundled_or_repository()
    if source is None:
        raise LocalizedBuildError.of(NO_SOURCES_NOTE)
    return source if source.is_dir() else unpack_sources(source, work)


def _describe_toolchain(devkitpro, env, runtime):
    compiler = devkitpro / 'devkitARM/bin/arm-none-eabi-gcc'
    output = subprocess.run([str(compiler), '--version'], capture_output=True, text=True,
                            env=env, check=True).stdout
    record = {'devkitpro': str(devkitpro), 'compiler': output.splitlines()[0]}
    (runtime / TOOLCHAIN_FILE).write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')


def build_engine(log, cancel=None, work=None):
    """Build the engine and return the runtime folder to create packages with.

    The complete output is also written to log_path(work).
    """
    cancel = cancel or threading.Event()
    work = Path(work or default_work_dir()).resolve()
    work.mkdir(parents=True, exist_ok=True)
    with log_path(work).open('w', encoding='utf-8') as log_file:
        def record(line):
            log_file.write(line + '\n')
            log_file.flush()
            log(line)

        try:
            return _build(record, cancel, work)
        except BuildCancelled:
            record('Build cancelled')
            raise
        except Exception as error:
            record('ERROR: ' + str(error))
            raise


def _build(log, cancel, work):
    needed = prerequisites()
    if not needed.supported:
        raise LocalizedBuildError.of(needed.note)
    if needed.missing:
        raise LocalizedBuildError('Missing requirements: {items}', items=Joined(
            [Message('{name} ({hint})', name=item.name, hint=item.hint)
             for item in needed.missing], '; '))
    devkitpro = find_devkitpro()
    sources = source_tree(work)
    version = (sources / VERSION_ENTRY).read_text(encoding='utf-8').strip()
    log('Building port version %s from %s' % (version, sources))
    runtime = work / version / 'runtime'
    build_source.build(sources, work / version / 'build', runtime, log=log, cancel=cancel,
                       devkitpro=devkitpro)
    built = (runtime / 'VERSION.txt').read_text(encoding='utf-8').strip()
    if built != version:
        raise LocalizedBuildError('The built engine reports version {built} instead of {expected}',
                                  built=built, expected=version)
    _describe_toolchain(devkitpro, build_source.tool_environment(devkitpro), runtime)
    return runtime
