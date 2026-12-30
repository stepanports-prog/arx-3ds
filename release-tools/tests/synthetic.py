"""Tiny synthetic game copies and app folders: no real game data needed."""
import hashlib
import json
import struct

from game_data import INPUT_RESOURCES

COPY_SOURCE = 'game/graph/obj3d/book/book.ftl'
PATCH_SOURCE = 'graph/obj3d/scripts/item.asl'
PATCH_ORIGINAL = b'old line\nkept line\n'
PATCHED = b'new line\nkept line\n'
NEW_TARGET = 'localisation/port.ini'
NEW_DATA = b'[port]\n'


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def make_pak(path, resources):
    """An unencrypted PAK with uncompressed entries (see pak/pakfat.py)."""
    payload, fat = b'', b''
    for name, data in resources.items():
        folder, _, filename = name.rpartition('/')
        fat += folder.encode() + b'/\0' + struct.pack('<I', 1) + filename.encode() + b'\0'
        fat += struct.pack('<4I', 4 + len(payload), 0, 0, len(data))
        payload += data
    path.write_bytes(struct.pack('<I', 4 + len(payload)) + payload
                     + struct.pack('<I', len(fat)) + fat)


def make_game(folder, patch_source=PATCH_ORIGINAL):
    folder.mkdir(parents=True)
    main = {name: b'input ' + name.encode() for name in INPUT_RESOURCES}
    main[COPY_SOURCE] = b'book mesh'
    make_pak(folder / 'data.pak', main)
    make_pak(folder / 'data2.pak', {PATCH_SOURCE: patch_source})
    for role in ('loc', 'sfx', 'speech'):
        make_pak(folder / (role + '.pak'), {role + '/file.txt': role.encode()})


def make_app(root, version='9.8.7'):
    """A stand-in for release-tools: recipe, assets, core files and engine runtime."""
    recipe = {'version': 1, 'menu': {}, 'files': [
        {'target': 'game/graph/obj3d/notes/notes.ftl', 'kind': 'copy', 'source': COPY_SOURCE,
         'sha256': sha256(b'book mesh')},
        {'target': PATCH_SOURCE, 'kind': 'patch', 'sha256': sha256(PATCHED),
         'bases': [{'source': PATCH_SOURCE, 'sha256': sha256(PATCH_ORIGINAL)}],
         'ops': ['new', [0, 3, len(PATCH_ORIGINAL) - 3]]},
        {'target': NEW_TARGET, 'kind': 'new', 'sha256': sha256(NEW_DATA)},
    ]}
    for folder in ('assets/localisation', 'core/misc', 'runtime'):
        (root / folder).mkdir(parents=True)
    (root / 'recipes.json').write_text(json.dumps(recipe))
    (root / 'assets' / NEW_TARGET).write_bytes(NEW_DATA)
    (root / 'core/misc/font.ttf').write_bytes(b'font')
    files = {'arx.3dsx': b'engine 3dsx', 'arx.cia': b'engine cia'}
    if version:
        files['VERSION.txt'] = (version + '\n').encode()
    for name, data in files.items():
        (root / 'runtime' / name).write_bytes(data)
    manifest = {name: sha256(data) for name, data in files.items()}
    (root / 'runtime/SHA256.json').write_text(json.dumps(manifest))
