"""Look into everything that is going to be published and name what must not be there.

Folders, ZIP archives (also nested ones), the built application and the Python
archive inside its executable are all read.
"""
import hashlib
import io
import json
from pathlib import Path
import re
import zipfile
import zlib

HERE = Path(__file__).resolve().parent

FORBIDDEN_SUFFIXES = {
    '.pak', '.dlf', '.llf', '.fts', '.ftl', '.teo', '.tea',       # game data
    '.sav', '.dmp', '.log', '.env', '.key',                       # results and secrets
    '.cia', '.3dsx', '.elf', '.cxi',                              # binaries
}
# The only binaries of the port that a release carries: the included engine. A macOS
# bundle keeps the data in Contents/Resources, a Windows or Linux app folder in _internal.
ENGINE = re.compile(r'(?:^|!|Contents/Resources/|_internal/)runtime/arx\.(?:cia|3dsx)$')
ASSET = re.compile(r'(?:^|!|release-tools/|Contents/Resources/|_internal/)assets/(.+)$')
PRIVATE_NAMES = re.compile(r'(?:^|[/!])(?:\.claude|CLAUDE\.md|AGENTS\.md|HANDOFF[^/]*|'
                           r'\.DS_Store|\._[^/]*|__pycache__|PUBLICATION\.md|'
                           r'[^/]*hmackey[^/]*|boot9\.bin|boot11\.bin|dspfirm\.cdc)(?:$|/)', re.I)
# Third-party notices name their authors.
LICENSE_TEXT = re.compile(r'(?:^|[/!])(?:licenses/.*|(?:LICENSE|COPYING|AUTHORS|CONTRIBUTORS)'
                          r'[^/]*)$')

# Written so that this file does not match its own patterns.
USER_PATH = re.compile(rb'/Users[/]([A-Za-z0-9._-]+)')
HOME_PATH = re.compile(rb'(?<![A-Za-z0-9])/home[/]([A-Za-z0-9._-]+)/')
WINDOWS_PATH = re.compile(rb'[A-Za-z]:(?:\\\\|\\|/)Users(?:\\\\|\\|/)([A-Za-z0-9._-]+)')
EMAIL = re.compile(rb'[A-Za-z0-9._%+-]{1,64}@[A-Za-z0-9][A-Za-z0-9-]*(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,10}'
                   rb'(?![A-Za-z0-9])')
SECRETS = {
    'private key': re.compile(rb'-----BEGIN [A-Z ]*PRIVATE KEY-----[\r\n]+[A-Za-z0-9+/=]{40}'),
    'access token': re.compile(rb'(?<![A-Za-z0-9])(?:gh[pousr]_[A-Za-z0-9]{36}|'
                               rb'github_pat_[A-Za-z0-9_]{50}|glpat-[A-Za-z0-9_-]{20}|'
                               rb'sk-[A-Za-z0-9_-]{32}|AKIA[0-9A-Z]{16}|'
                               rb'xox[abprs]-[0-9A-Za-z-]{20}|AIza[0-9A-Za-z_-]{35})'),
}
# Accounts of public build machines that end up in third-party binaries: the
# devkitPro maintainer, the builders of python.org and of the wheels.
DEVKITPRO_ACCOUNTS = (b'davem',)
BUILDER_ACCOUNTS = (b'runner', b'runneradmin', b'ambv')
# Examples in upstream documentation.
PLACEHOLDER_ACCOUNTS = (b'username', b'user')
# The folder in the examples of CPython's ntpath.splitroot(); the Windows interpreter
# and its standard library carry that text.
INTERPRETER_EXAMPLES = (b'Barney',)


class ReleaseError(ValueError):
    pass


def authored_assets(recipe_path=HERE / 'recipes.json'):
    recipe = json.loads(Path(recipe_path).read_text(encoding='utf-8'))
    return {item['target'] for item in recipe['files'] if item['kind'] == 'new'}


def allowed_emails(path=HERE / 'allowed_emails.txt'):
    return {line.strip().lower() for line in Path(path).read_text(encoding='utf-8').splitlines()
            if line.strip() and not line.startswith('#')}


class Scanner:
    def __init__(self, assets=None, emails=None, private=()):
        self.assets = authored_assets() if assets is None else set(assets)
        self.emails = allowed_emails() if emails is None else set(emails)
        # Strings of this computer that may never appear, whoever wrote the file.
        home = Path.home()
        # On a public build machine the home folder is also the one of the wheel builders.
        public = home.name.encode() in BUILDER_ACCOUNTS
        self.private = [*([] if public else [str(home).encode()]), str(HERE.parent).encode(),
                        *(value.encode() for value in private)]
        self.problems = []

    def report(self, name, text):
        self.problems.append(name + ': ' + text)

    def name(self, name):
        if PRIVATE_NAMES.search(name):
            self.report(name, 'private or local file')
        base = re.split('[/!]', name)[-1].lower()
        suffix = Path(base).suffix
        if suffix == '.pyc':
            self.report(name, 'compiled Python cache')
        if base.endswith(tuple(FORBIDDEN_SUFFIXES)) and not ENGINE.search(name):
            self.report(name, 'file type that is not published')
        if suffix == '.asl':
            asset = ASSET.search(name)
            if not asset or asset[1] not in self.assets:
                self.report(name, 'game script that the recipes do not mark as written for '
                                  'the port')

    def content(self, name, data, third_party=False):
        """Look for personal paths, secrets and addresses in one file."""
        for private in self.private:
            if private in data:
                self.report(name, 'path or string of this computer')
        builders = BUILDER_ACCOUNTS + INTERPRETER_EXAMPLES if third_party else ()
        for match in USER_PATH.finditer(data):
            if match[1] not in builders:
                self.report(name, 'user folder path ' + match[0].decode('latin-1'))
                break
        # Libraries quote made-up home folders in their documentation.
        for match in () if third_party else HOME_PATH.finditer(data):
            if match[1] not in DEVKITPRO_ACCOUNTS + PLACEHOLDER_ACCOUNTS:
                self.report(name, 'home folder path ' + match[0].decode('latin-1'))
                break
        for match in WINDOWS_PATH.finditer(data):
            if match[1] not in builders:
                self.report(name, 'Windows user folder path')
                break
        for kind, pattern in SECRETS.items():
            if pattern.search(data):
                self.report(name, kind)
        # Addresses are looked for in texts of the port, not in binaries or libraries.
        if third_party or LICENSE_TEXT.search(name) or b'\0' in data[:8192]:
            return
        for match in EMAIL.finditer(data):
            address = match[0].decode('latin-1').lower()
            if address not in self.emails:
                self.report(name, 'e-mail address ' + address)

    def data(self, name, data, third_party=False):
        """One file, looked into if it is an archive."""
        self.name(name)
        if data[:4] == b'PK\x03\x04' and Path(name).suffix.lower() == '.zip':
            # The standard library of a frozen app is stored compiled.
            library = Path(name).name == 'base_library.zip'
            with zipfile.ZipFile(io.BytesIO(data)) as archive:
                for member in archive.namelist():
                    if member.endswith('/'):
                        continue
                    inner = name + '!' + member
                    if library:
                        self.content(inner, archive.read(member), third_party=True)
                    else:
                        self.data(inner, archive.read(member), third_party)
        else:
            self.content(name, data, third_party)

    def tree(self, root):
        root = Path(root)
        for path in sorted(root.rglob('*')):
            if path.is_file():
                self.data(path.relative_to(root).as_posix(), path.read_bytes())

    def archive(self, path):
        with zipfile.ZipFile(path) as archive:
            for member in archive.namelist():
                if not member.endswith('/'):
                    self.data(member, archive.read(member))

    def app(self, root):
        """A built application folder or macOS bundle, with the PyInstaller archive."""
        root = Path(root)
        data_folders = ('runtime', 'core', 'assets', 'pak', 'menu-scene', 'locales', 'source',
                        'licenses', 'recipes.json')
        for path in sorted(root.rglob('*')):
            if path.is_symlink():
                if not path.resolve().is_relative_to(root.resolve()):
                    self.report(str(path.relative_to(root)), 'link out of the application')
                continue
            if not path.is_file():
                continue
            name = path.relative_to(root).as_posix()
            parts = name.split('/')
            # Ours are the data folders under Resources (or _internal); the rest is libraries.
            ours = any(part in data_folders for part in parts[:3])
            content = path.read_bytes()
            self.data(name, content, third_party=not ours)
            if path.name in ('Arx 3DS Builder', 'Arx 3DS Builder.exe'):
                self.frozen(path, name)

    def frozen(self, executable, name):
        """The scripts and modules packed into the executable."""
        from PyInstaller.archive.readers import CArchiveReader
        package = CArchiveReader(str(executable))
        for entry, record in package.toc.items():
            if record[-1] == 'z':
                modules = package.open_embedded_archive(entry)
                with open(executable, 'rb') as stream:
                    for module, (_, offset, length) in modules.toc.items():
                        stream.seek(modules._start_offset + offset)
                        raw = stream.read(length)
                        if raw:
                            self.content(name + '!' + module, zlib.decompress(raw),
                                         third_party=True)
            else:
                self.content(name + '!' + entry, package.extract(entry), third_party=True)

    def check(self, what):
        if self.problems:
            shown = self.problems[:30]
            if len(self.problems) > len(shown):
                shown.append('... and %d more' % (len(self.problems) - len(shown)))
            raise ReleaseError('%s must not be published:\n  %s' % (what, '\n  '.join(shown)))
