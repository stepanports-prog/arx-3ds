"""Read owned Arx PAKs and materialize version-checked port changes locally."""
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / 'pak'))
from i18n import EditionError, LocalizedError
from pakfat import parse
from blast import blast


def digest(data):
    return hashlib.sha256(data).hexdigest()


def safe_path(root, name):
    p = PurePosixPath(name)
    if p.is_absolute() or not p.parts or any(x in ('..', '') or ':' in x or '\\' in x for x in p.parts):
        raise LocalizedError('Unsafe resource path: {name}', name=name)
    result = root.joinpath(*p.parts)
    if not result.resolve().is_relative_to(root.resolve()):
        raise LocalizedError('Resource escapes output directory: {name}', name=name)
    return result


# Order matters: resources in later archives override earlier ones.
ARCHIVE_ROLES = ('data', 'data2', 'loc', 'sfx', 'speech')
# Game resources the menu scene and the apparatus icon are built from.
MENU_INPUTS = ('graph/levels/level15/level15.dlf', 'graph/levels/level15/level15.llf',
               'game/graph/levels/level15/fast.fts')
APPARATUS_MESH = 'game/graph/obj3d/interactive/fix_inter/apparatus/apparatus.ftl'
INPUT_RESOURCES = MENU_INPUTS + (APPARATUS_MESH,)
# Folders with unpacked files that may sit next to the archives.
LOOSE_FOLDERS = ('graph', 'game', 'localisation', 'misc', 'speech', 'sfx')


def load_recipe():
    return json.loads((HERE / 'recipes.json').read_text())


def locate_folder(folder):
    """The folder holding the archives: the given one or its data subfolder."""
    folder = Path(folder).expanduser().resolve()
    if not (folder / 'data.pak').is_file() and (folder / 'data' / 'data.pak').is_file():
        folder /= 'data'
    return folder


def find_archives(folder):
    """Map each role to its archives (e.g. speech.pak, speech_default.pak)."""
    found = {role: [] for role in ARCHIVE_ROLES}
    for path in sorted(folder.glob('*'), key=lambda p: p.name.lower()):
        name = path.name.lower()
        if name.startswith('._') or not name.endswith('.pak') or not path.is_file():
            continue
        # Longest match first, so that data2.pak is not also counted as "data".
        for role in sorted(ARCHIVE_ROLES, key=len, reverse=True):
            if name.startswith(role):
                found[role].append(path)
                break
    return found


def index_archive(path, index):
    """Add the resources listed in one archive to the index."""
    length = path.stat().st_size
    for entry in parse(path)[0]:
        safe_path(Path('/resource-check'), entry['path'])
        if entry['offset'] + entry['size'] > length:
            raise LocalizedError('Truncated game archive: {path}', path=path)
        index[entry['path']] = (path, entry)


def read_resource(index, name):
    if name not in index:
        raise LocalizedError('Required game resource not found: {name}', name=name)
    path, entry = index[name]
    with path.open('rb') as stream:
        stream.seek(entry['offset'])
        data = stream.read(entry['size'])
    if len(data) != entry['size']:
        raise LocalizedError('Truncated game archive: {path}', path=path)
    data = blast(data) if entry['comp'] else data
    if entry['comp'] and len(data) != entry['usize']:
        raise LocalizedError('Wrong resource length: {name}', name=name)
    return data


def loose_files(folder):
    """Unpacked game files next to the archives, which are copied as well."""
    found = []
    for name in LOOSE_FOLDERS:
        root = folder / name
        if root.is_dir():
            found.extend(p for p in root.rglob('*') if p.is_file() and not p.is_symlink()
                         and not p.name.startswith('._') and p.name != '.DS_Store')
    return found


class GameData:
    def __init__(self, folder):
        self.folder = locate_folder(folder)
        self.index = {}
        self.archives = []
        archives = find_archives(self.folder)
        for role in ARCHIVE_ROLES:
            if not archives[role]:
                raise LocalizedError('Missing {role}.pak in {folder}',
                                     role=role, folder=self.folder)
            for path in archives[role]:
                self.archives.append(path)
                index_archive(path, self.index)

    def read(self, name):
        return read_resource(self.index, name)


def apply_patch(game, item):
    """Rebuild a changed resource from the owner's files.

    The recipe holds no game content: `ops` is a list of [base, offset, length]
    ranges copied from the checksum-verified `bases`, and of strings (latin-1)
    with the bytes written for the port.
    """
    bases = []
    for base in item['bases']:
        data = game.read(base['source'])
        if digest(data) != base['sha256']:
            raise EditionError('Unsupported edition or modified resource: {name}. '
                               'Use an unmodified full PC game (1.21).', name=base['source'])
        bases.append(data)
    chunks = []
    for op in item['ops']:
        if isinstance(op, str):
            chunks.append(op.encode('latin-1'))
            continue
        index, offset, length = op
        if not (0 <= index < len(bases) and offset >= 0 and length > 0
                and offset + length <= len(bases[index])):
            raise LocalizedError('Unknown recipe')
        chunks.append(bases[index][offset:offset + length])
    return b''.join(chunks)


def materialize(game, output, work):
    recipe = load_recipe()
    for item in recipe['files']:
        target = safe_path(output, item['target'])
        if item['kind'] == 'copy':
            data = game.read(item['source'])
        elif item['kind'] == 'patch':
            data = apply_patch(game, item)
        elif item['kind'] == 'new':
            data = (HERE / 'assets' / item['target']).read_bytes()
        else:
            raise LocalizedError('Unknown recipe')
        if digest(data) != item['sha256']:
            raise EditionError('Generated resource checksum mismatch: {name}',
                               name=item['target'])
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    count = len(recipe['files'])
    if recipe.get('menu'):
        build_menu(game, output, work, recipe['menu'])
        count += len(recipe['menu'])
    if recipe.get('apparatus_icon_sha256'):
        build_apparatus_icon(game, output, work, recipe['apparatus_icon_sha256'])
        count += 1
    return count


def extract_inputs(game, work, names):
    for name in names:
        target = safe_path(work, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(game.read(name))


def build_menu(game, output, work, hashes):
    # The menu geometry is cut from the owner's level15, never shipped in the release.
    extract_inputs(game, work, MENU_INPUTS)
    spec = importlib.util.spec_from_file_location('menu_scene', HERE / 'menu-scene' / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.extract(work, output, 2400.0)
    for name, expected in hashes.items():
        if digest((output / name).read_bytes()) != expected:
            raise EditionError('Menu checksum mismatch; unsupported game edition: {name}',
                               name=name)


def build_apparatus_icon(game, output, work, expected):
    import struct
    from apparatus_icon import render
    extract_inputs(game, work, (APPARATUS_MESH,))
    mesh = game.read(APPARATUS_MESH)
    raw = mesh if mesh[:3] == b'FTL' else blast(mesh)
    offset, = struct.unpack_from('<i', raw, 520)
    nv, nf, nm = struct.unpack_from('<3i', raw, offset)
    textures = offset + 284 + nv * 56 + nf * 116
    for i in range(nm):
        name = raw[textures+i*256:textures+(i+1)*256].split(b'\0')[0].decode('latin1').replace('\\', '/').lower()
        candidates = sorted(k for k in game.index if str(PurePosixPath(k).with_suffix('')) == str(PurePosixPath(name).with_suffix('')))
        if not candidates:
            raise LocalizedError('Missing apparatus texture: {name}', name=name)
        name = name if name in candidates else candidates[0]
        target = safe_path(work, name)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(game.read(name))
    target = output / 'graph/obj3d/interactive/items/tools/portable_apparatus/portable_apparatus[icon].bmp'
    target.parent.mkdir(parents=True, exist_ok=True)  # the item itself lies in port/
    render(work, target)
    if digest(target.read_bytes()) != expected:
        raise EditionError('Apparatus icon checksum mismatch; check Pillow/numpy versions '
                           'or game edition.')
