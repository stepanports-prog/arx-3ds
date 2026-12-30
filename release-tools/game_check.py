"""Check whether a PC copy of Arx Fatalis can be used to build the 3DS packages."""
from dataclasses import dataclass, field
import hashlib
from pathlib import Path
import struct

import game_data
from i18n import Joined, Message, render

BLOCK = 1024 * 1024
EXE_NAMES = ('arx.exe', 'arxfatalis.exe', 'arx fatalis.exe')
EXE_SCAN_LIMIT = 64 * BLOCK
VERSION_SIGNATURE = b'\xbd\x04\xef\xfe'  # VS_FIXEDFILEINFO, 0xFEEF04BD
DEMO_PROBLEM = Message('The demo version is not supported; a full copy of Arx Fatalis 1.21 '
                       'is required')
PATCH_MD5 = 'f7e0ce700bf963429ac535ca86f8a7b4'


LANGUAGE_NAMES = {
    'English': Message('English'), 'German': Message('German'), 'Spanish': Message('Spanish'),
    'French': Message('French'), 'Italian': Message('Italian'), 'Russian': Message('Russian'),
    'Japanese': Message('Japanese'),
}
VARIANT_NAMES = {
    'original': Message('original'),
    'censored (German/Italian CD)': Message('censored (German/Italian CD)'),
    'French CD': Message('French CD'), 'Russian CD': Message('Russian CD'),
}


def _speech(language, demo=False):
    name = LANGUAGE_NAMES[language]
    return {'role': 'speech', 'language': name, 'demo': demo,
            'text': Message('{language} demo speech', language=name) if demo
            else Message('{language} speech', language=name)}


def _loc(language, demo=False):
    name = LANGUAGE_NAMES[language]
    return {'role': 'loc', 'language': name, 'demo': demo,
            'text': Message('{language} demo localisation', language=name) if demo
            else Message('{language} localisation', language=name)}


def _data(variant):
    name = VARIANT_NAMES[variant]
    return {'role': 'data', 'variant': name, 'text': Message('{variant} data.pak', variant=name)}


# Known archives, by MD5. Taken from the official Arx Libertatis install script
# ArxLibertatis/scripts/arx-install-data (GPL, same project).
KNOWN_ARCHIVES = {
    '4e8f962d8204bcfd79ce6f3226d6d6de': _speech('English'),
    '4c3fdb1f702700255924afde49081b6e': _speech('German'),
    'ab8a93161688d793a7c78fbefd7d133e': _speech('German'),
    '2f88c67ae1537919e69386d27583125b': _speech('Spanish'),
    '4edf9f8c799190590b4cd52cfa5f91b1': _speech('French'),
    '81f05dea47c52d43f01c9b44dd8fe962': _speech('Italian'),
    '677163bc319cd1e9aa1b53b5fb3e9402': _speech('Russian'),
    '5df8ba0d4ec58bd43d04307eb4c06d86': _speech('Russian'),
    '235b86700fc80b3eb86731d748013a38': _speech('Japanese'),
    '62ca7b1751c0615ee131a94f0856b389': _speech('English', demo=True),
    '09038e43508232c44537c162f9e3ecde': _speech('French', demo=True),
    'a424fcfc46dd4f11b04030efac15a668': _speech('German', demo=True),
    'eeacbd9a845ecc00054934e82e9d7dd3': _speech('Japanese', demo=True),
    '31bc35bca48e430e108db1b8bcc2621d': _loc('German'),
    'a47b192493afb5794e2161a62d35b69f': _loc('English'),
    '121f99608814a2c9c5857cfadb665553': _loc('Spanish'),
    'f8fc448fea12469ed94f417c313fe5ea': _loc('French'),
    'a9e162f2916f5737a95bd8c5bd8a979e': _loc('Italian'),
    'a131bf2398ee70a9c22a2bbffd9d0d99': _loc('Russian'),
    'cf8a64d85beb984002673e779b48ed46': _loc('Russian'),  # the 1C translation
    '9dcb0f5d7a517be4f1d9190419900892': _loc('Japanese'),
    '2ae16d3925c597dca70f960f175def3a': _loc('English', demo=True),
    '4a8ac68341d4758a32d9cd04955b115e': _loc('French', demo=True),
    '87accec0658aa109a3efa8b41aab61df': _loc('German', demo=True),
    '9d84cede805b13fdf7fce856ecc15b19': _loc('Japanese', demo=True),
    PATCH_MD5: {'role': 'data2', 'text': Message('1.21 patch data2.pak')},
    '2efc9a74c517fd1ee9919900cf4091d2': {'role': 'sfx', 'text': Message('retail sfx.pak')},
    'a91a0b39a046233debbb10b4850e13eb': _data('original'),
    'a88d239dc7919ab113ff45483cb4ad46': _data('censored (German/Italian CD)'),
    '7ae3632eef92700cd6c5e143aa0fe67b': _data('French CD'),
    'b297ab9ae41a593b13cbdd0ecaf1f999': _data('Russian CD'),
}


@dataclass
class Report:
    folder: Path = None
    archives: list = field(default_factory=list)
    language: str = None
    data_variant: str = None
    patch_121: bool = None
    demo: bool = False
    loose_files: int = 0
    loose_bytes: int = 0
    checked: int = 0
    mismatched: list = field(default_factory=list)
    missing: list = field(default_factory=list)
    exe: dict = None
    problems: list = field(default_factory=list)
    warnings: list = field(default_factory=list)

    @property
    def suitable(self):
        return not self.problems


def inspect_game(path, progress=None):
    """Examine a game folder. Problems with the game end up in the report."""
    report = Report()
    if not str(path).strip():
        report.problems.append(Message('No game folder is selected.'))
        return report
    try:
        report.folder = game_data.locate_folder(path)
        if not report.folder.is_dir():
            report.problems.append(Message('The game folder does not exist: {folder}',
                                           folder=report.folder))
            return report
        archives = game_data.find_archives(report.folder)
    except (OSError, RuntimeError, ValueError) as error:
        report.problems.append(Message('Cannot open the game folder: {error}', error=error))
        return report

    for role in game_data.ARCHIVE_ROLES:
        if not archives[role]:
            report.problems.append(Message('Missing {role}.pak in {folder}',
                                           role=role, folder=report.folder))
    if not any(archives.values()):
        return report
    index = {}
    for role in game_data.ARCHIVE_ROLES:
        for pak in archives[role]:
            if progress:
                progress('Checking ' + pak.name)
            _inspect_archive(report, role, pak, index)

    _identify(report)
    try:
        loose = game_data.loose_files(report.folder)
        report.loose_files = len(loose)
        report.loose_bytes = sum(p.stat().st_size for p in loose)
    except OSError as error:
        report.problems.append(Message('Cannot read the unpacked game files: {error}',
                                       error=error))
    _check_resources(report, index)
    _check_executable(report)
    return report


def _inspect_archive(report, role, pak, index):
    try:
        md5 = hashlib.md5(usedforsecurity=False)
        sha256 = hashlib.sha256()
        size = 0
        with pak.open('rb') as stream:
            while block := stream.read(BLOCK):
                size += len(block)
                md5.update(block)
                sha256.update(block)
    except OSError as error:
        report.problems.append(Message('Cannot read {name}: {error}',
                                       name=pak.name, error=error))
        return
    known = KNOWN_ARCHIVES.get(md5.hexdigest())
    report.archives.append({'name': pak.name, 'size': size, 'md5': md5.hexdigest(),
                            'sha256': sha256.hexdigest(), 'role': role,
                            'known': known['text'] if known else None})
    try:
        entries = {}
        game_data.index_archive(pak, entries)
    # The archive parser fails in many different ways on damaged input.
    except Exception:
        report.problems.append(Message('{name} is damaged or truncated and cannot be read.',
                                       name=pak.name))
        return
    index.update(entries)


def _identify(report):
    """Language, edition and patch level, from the known archive checksums."""
    languages = {'speech': [], 'loc': []}
    for archive in report.archives:
        known = KNOWN_ARCHIVES.get(archive['md5'])
        if known is None:
            if archive['role'] == 'data2':
                report.warnings.append(Message(
                    '{name} is not the known 1.21 patch archive; make sure the game is patched '
                    'to 1.21 (the file may be modified or a fan translation).',
                    name=archive['name']))
            else:
                report.warnings.append(Message(
                    '{name} is not a known retail archive; it may be modified or a fan '
                    'translation.', name=archive['name']))
            continue
        if known.get('demo'):
            report.demo = True
        role = known['role']
        if role in languages and known['language'] not in languages[role]:
            languages[role].append(known['language'])
        if archive['role'] == 'data' and role == 'data':
            report.data_variant = known['variant']
        if archive['role'] == 'data2' and role == 'data2':
            report.patch_121 = True
    found = languages['speech'] or languages['loc']
    report.language = Joined(found, ', ') if found else None
    if report.demo:
        report.problems.insert(0, DEMO_PROBLEM)


def _check_resources(report, index):
    """The deciding test: every resource the port is built from must match."""
    recipe = game_data.load_recipe()
    expected = {name: None for name in game_data.INPUT_RESOURCES}
    expected.update(recipe.get('inputs', {}))
    wanted = list(expected.items())
    for item in recipe['files']:
        if 'source' in item:
            wanted.append((item['source'], item['sha256']))
        wanted.extend((base['source'], base['sha256']) for base in item.get('bases', ()))

    missing, mismatched, checked, actual = set(), set(), set(), {}
    for name, sha256 in wanted:
        if name not in index:
            missing.add(name)
            continue
        checked.add(name)
        if sha256 is None:
            continue
        if name not in actual:
            try:
                actual[name] = game_data.digest(game_data.read_resource(index, name))
            # Damaged compressed data can raise almost anything.
            except Exception:
                actual[name] = None
        if actual[name] != sha256:
            mismatched.add(name)

    report.checked = len(checked)
    report.missing = sorted(missing)
    report.mismatched = sorted(mismatched)
    if report.missing:
        report.problems.append(Message(
            'An unmodified full copy of Arx Fatalis 1.21 is required; {count} game resource(s) '
            'are missing: {names}', count=len(report.missing), names=_listed(report.missing)))
    if report.mismatched:
        report.problems.append(Message(
            'An unmodified full copy of Arx Fatalis 1.21 is required; {count} game resource(s) '
            'are different: {names}', count=len(report.mismatched),
            names=_listed(report.mismatched)))


def _listed(names):
    listed = ', '.join(names[:5])
    if len(names) > 5:
        return Message('{names} and {more} more', names=listed, more=len(names) - 5)
    return listed


def exe_version(path):
    """File version from the Windows version resource, or None."""
    try:
        with Path(path).open('rb') as stream:
            data = stream.read(EXE_SCAN_LIMIT)
        start = data.find(VERSION_SIGNATURE)
        while start >= 0:
            structure, high, low = struct.unpack_from('<3I', data, start + 4)
            if structure == 0x00010000:
                return '%d.%d.%d.%d' % (high >> 16, high & 0xffff, low >> 16, low & 0xffff)
            start = data.find(VERSION_SIGNATURE, start + 1)
    except (OSError, struct.error):
        pass
    return None


def _find_executable(folder):
    folders = [folder]
    if folder.name.lower() == 'data':
        folders.append(folder.parent)
    for directory in folders:
        try:
            files = {p.name.lower(): p for p in directory.iterdir() if p.is_file()}
        except OSError:
            continue
        for name in EXE_NAMES:
            if name in files:
                return files[name]
    return None


def _check_executable(report):
    """Only a hint: copies installed by Arx Libertatis have no executable at all."""
    path = _find_executable(report.folder)
    if path is None:
        return
    report.exe = {'name': path.name, 'size': None, 'sha256': None, 'version': exe_version(path)}
    try:
        with path.open('rb') as stream:
            report.exe['sha256'] = hashlib.file_digest(stream, 'sha256').hexdigest()
        report.exe['size'] = path.stat().st_size
    except OSError:
        pass
    version = report.exe['version']
    if version and version.split('.')[:2] not in (['1', '21'], ['1', '22']):
        report.warnings.append(Message(
            'The game executable reports version {version}; the port needs data patched to '
            '1.21. The data check below decides.', version=version))


def executable_line(report):
    if report.exe is None:
        return Message('Game executable: not found (not required)')
    return Message('Game executable: {name}, file version {version} (hint only)',
                   name=report.exe['name'],
                   version=report.exe['version'] or Message('unknown'))


def summary_line(report, tr=None):
    """One line with the verdict; English unless a translator is given."""
    if not report.suitable:
        line = Message('Not suitable: {problem}', problem=report.problems[0])
    else:
        line = Message(
            'Suitable: {version} · {language} · {variant} data.pak',
            version='Arx Fatalis 1.21' if report.patch_121
            else Message('Arx Fatalis (resources match 1.21)'),
            language=report.language or Message('unknown language'),
            variant=report.data_variant or Message('unrecognised'))
    return render(line, tr) if tr else line


def detail_lines(report, tr=None):
    """The description of the game copy shared by "Details" and BUILD-INFO.txt."""
    lines = [
        Message('Language: {language}',
                language=report.language or Message('not recognised')),
        Message('data.pak variant: {variant}',
                variant=report.data_variant or Message('not recognised')),
        Message('Patch 1.21: {state}',
                state=Message('yes') if report.patch_121 else Message('not confirmed')),
        Message('Demo version: {state}', state=Message('yes') if report.demo else Message('no')),
        executable_line(report),
    ]
    if report.exe and report.exe['sha256']:
        lines.append(Joined(['    ', Message('{size} bytes, SHA-256 {sha256}',
                                             size=report.exe['size'] or 0,
                                             sha256=report.exe['sha256'])], ''))
    lines.append(Message('Archives:'))
    for archive in report.archives:
        lines += [Joined(['  ' + archive['name'] + '  ',
                          Message('{size} bytes', size=archive['size']), '  (',
                          archive['known'] or Message('unknown archive'), ')'], ''),
                  '    MD5     ' + archive['md5'],
                  '    SHA-256 ' + archive['sha256']]
    if not report.archives:
        lines.append(Joined(['  ', Message('none')], ''))
    lines.append(Message('Unpacked files: {count} ({megabytes} MB)', count=report.loose_files,
                         megabytes='%.1f' % (report.loose_bytes / 1e6)))
    return [render(line, tr) for line in lines]


def format_report(report, tr=None):
    lines = [summary_line(report), '',
             Message('Game folder: {folder}', folder=report.folder or Message('not found')),
             *detail_lines(report, tr),
             Message('Resources required by the port: {checked} checked, {different} different, '
                     '{missing} missing', checked=report.checked,
                     different=len(report.mismatched), missing=len(report.missing))]
    for title, items in ((Message('Problems:'), report.problems),
                         (Message('Warnings:'), report.warnings)):
        if items:
            lines += ['', title, *(Joined(['  - ', item], '') for item in items)]
    return '\n'.join(render(line, tr) for line in lines) + '\n'
