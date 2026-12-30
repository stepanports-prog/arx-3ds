"""Maintainer tool: turn local overrides into recipes requiring the owner's game.

Nothing of the game may end up in the repository. A changed or derived file is
stored as ranges to copy from the owner's files plus the bytes written for the
port; only files listed in AUTHORED are copied to assets/ as they are.

Overrides under port/ change the game itself: the engine reads them only when the
game is played with the additions of the port (decisions/0070). The rest is needed
on the console in both modes.
"""
import argparse
import json
from pathlib import Path
import shutil
from game_data import GameData, INPUT_RESOURCES, digest

TOOLS = 'port/game/graph/obj3d/interactive/items/'
ITEMS = 'port/graph/obj3d/interactive/items/'
# Oldest engine that reads port/.
MIN_ENGINE = '0.3.73'
# Port files that are made from another file of the game.
DERIVED = {
    TOOLS + 'provisions/notes_book/notes_book.ftl':
        'game/graph/obj3d/interactive/items/quest_item/book/book.ftl',
    TOOLS + 'tools/portable_apparatus/portable_apparatus.ftl':
        'game/graph/obj3d/interactive/fix_inter/apparatus/apparatus.ftl',
    ITEMS + 'provisions/notes_book/notes_book[icon].bmp':
        'graph/obj3d/interactive/items/quest_item/book/book[icon].bmp',
    ITEMS + 'tools/portable_apparatus/portable_apparatus.asl':
        'graph/obj3d/interactive/fix_inter/apparatus/apparatus.asl',
}
# Files written entirely for the port. A new file has to be added here by hand.
AUTHORED = {
    'graph/interface/icons/spell_beacon.bmp',
    'graph/interface/misc/qr_boosty.png',
    ITEMS + 'magic/rune_aam/rune_aam_0007/rune_aam.asl',
    ITEMS + 'movable/plate_clean/plate_clean_0020/plate_clean.asl',
    ITEMS + 'provisions/notes_book/notes_book.asl',
    'localisation/ucredits_3ds.txt',
    'localisation/xtext_default_900_3ds.ini',
    'localisation/xtext_english_900_3ds.ini',
    'localisation/xtext_russian_900_3ds.ini',
    'port/localisation/xtext_default_901_3ds.ini',
    'port/localisation/xtext_english_901_3ds.ini',
    'port/localisation/xtext_russian_901_3ds.ini',
}
# Paths where versions before 0.3.73 put what is now under port/. Installing removes
# these from the card, or the old scripts would change the original game. A closed
# list of history: files added later never were outside port/.
RETIRED = (
    'game/graph/obj3d/interactive/items/provisions/notes_book/notes_book.ftl',
    'game/graph/obj3d/interactive/items/tools/portable_apparatus/portable_apparatus.ftl',
    'graph/obj3d/interactive/fix_inter/chest_metal/chest_metal.asl',
    'graph/obj3d/interactive/fix_inter/dissident_lock/dissident_lock.asl',
    'graph/obj3d/interactive/fix_inter/door_dwarves/door_dwarves.asl',
    'graph/obj3d/interactive/fix_inter/door_metal_double/door_metal_double.asl',
    'graph/obj3d/interactive/fix_inter/door_palace_rooms/door_palace_rooms.asl',
    'graph/obj3d/interactive/fix_inter/lever/lever.asl',
    'graph/obj3d/interactive/fix_inter/light_door/light_door.asl',
    'graph/obj3d/interactive/fix_inter/lock/lock.asl',
    'graph/obj3d/interactive/fix_inter/metal_door/metal_door.asl',
    'graph/obj3d/interactive/fix_inter/metal_double_door/metal_double_door.asl',
    'graph/obj3d/interactive/fix_inter/porticullis/porticullis.asl',
    'graph/obj3d/interactive/fix_inter/porticullis/porticullis_0028/porticullis.asl',
    'graph/obj3d/interactive/fix_inter/pressurepad_gob/pressurepad_gob.asl',
    'graph/obj3d/interactive/fix_inter/sarcophage/sarcophage.asl',
    'graph/obj3d/interactive/fix_inter/water_bassin/water_bassin.asl',
    'graph/obj3d/interactive/fix_inter/water_bassin_dissident/water_bassin_dissident.asl',
    'graph/obj3d/interactive/fix_inter/water_chinka_bedroom/water_chinka_bedroom.asl',
    'graph/obj3d/interactive/fix_inter/water_lavabo/water_lavabo.asl',
    'graph/obj3d/interactive/fix_inter/water_lavabo_poisoned/water_lavabo_poisoned.asl',
    'graph/obj3d/interactive/fix_inter/watering_place/watering_place.asl',
    'graph/obj3d/interactive/fix_inter/watering_place_poisoned/watering_place_poisoned.asl',
    'graph/obj3d/interactive/items/magic/rune_aam/rune_aam.asl',
    'graph/obj3d/interactive/items/magic/rune_aam/rune_aam_0007/rune_aam.asl',
    'graph/obj3d/interactive/items/magic/rune_aam/rune_aam_0008/rune_aam.asl',
    'graph/obj3d/interactive/items/movable/l2_gobel_chair_02/l2_gobel_chair_02_0004/l2_gobel_chair_02.asl',
    'graph/obj3d/interactive/items/movable/plate_clean/plate_clean_0020/plate_clean.asl',
    'graph/obj3d/interactive/items/provisions/bone/bone_0058/bone.asl',
    'graph/obj3d/interactive/items/provisions/bottle_water/bottle_water.asl',
    'graph/obj3d/interactive/items/provisions/fishing_pole/fishing_pole.asl',
    'graph/obj3d/interactive/items/provisions/notes_book/notes_book.asl',
    'graph/obj3d/interactive/items/provisions/notes_book/notes_book[icon].bmp',
    'graph/obj3d/interactive/items/quest_item/puzzle_orb_crypt/puzzle_orb_crypt.asl',
    'graph/obj3d/interactive/items/tools/portable_apparatus/portable_apparatus.asl',
    'graph/obj3d/interactive/items/weapons/arrows/arrows.asl',
    'graph/obj3d/interactive/items/weapons/bow/bow.asl',
    'graph/obj3d/interactive/items/weapons/short_sword/short_sword.asl',
    'graph/obj3d/interactive/npc/goblin_base/goblin_base_0017/goblin_base.asl',
    'graph/obj3d/interactive/npc/goblin_base/goblin_base_0027/goblin_base.asl',
    'graph/obj3d/interactive/npc/human_base/human_base_0016/human_base.asl',
    'graph/obj3d/interactive/npc/human_base/human_base_0028/human_base.asl',
    'graph/obj3d/interactive/npc/human_base/human_base_0035/human_base.asl',
    'graph/obj3d/interactive/npc/human_base/human_base_0063/human_base.asl',
    'graph/obj3d/interactive/npc/human_base/human_base_0182/human_base.asl',
    'graph/obj3d/interactive/npc/ratman_base/ratman_base.asl',
    'graph/obj3d/interactive/npc/ratman_base/ratman_base_0024/ratman_base.asl',
    'graph/obj3d/interactive/npc/troll_base/troll_base_0004/troll_base.asl',
    'graph/obj3d/interactive/npc/troll_base/troll_base_0005/troll_base.asl',
    'graph/obj3d/interactive/system/marker/marker_0831/marker.asl',
)
TEXT = ('.asl', '.ini', '.txt')
MIN_COPY = 8       # shorter matches are not worth a copy operation
VERBATIM = 12      # no stored text may share this many bytes with a game script
MAX_SHARED_LINES = 10  # of an AUTHORED script with any one game script


def longest_match(bases, data, pos):
    """(base, offset, length) of the longest run of data[pos:] found in a base."""
    best = (0, 0, 0)
    for index, base in enumerate(bases):
        length = max(best[2] + 1, MIN_COPY)
        offset = base.find(data[pos:pos + length]) if pos + length <= len(data) else -1
        while offset >= 0:
            while (pos + length < len(data) and offset + length < len(base)
                   and data[pos + length] == base[offset + length]):
                length += 1
            best = (index, offset, length)
            length += 1
            if pos + length > len(data):
                break
            offset = base.find(data[pos:pos + length], offset)
    return best


def delta(bases, data):
    """Operations that rebuild `data`: [base, offset, length] or a literal string."""
    ops, literal, pos = [], bytearray(), 0
    while pos < len(data):
        index, offset, length = longest_match(bases, data, pos)
        if not length:
            literal.append(data[pos])
            pos += 1
            continue
        if literal:
            ops.append(literal.decode('latin-1'))
            literal = bytearray()
        ops.append([index, offset, length])
        pos += length
    if literal:
        ops.append(literal.decode('latin-1'))
    return ops


def windows(ops):
    """Every VERBATIM bytes long piece of the stored text."""
    found = set()
    for op in ops:
        if isinstance(op, str):
            data = op.encode('latin-1')
            found.update(data[i:i + VERBATIM] for i in range(len(data) - VERBATIM + 1))
    return found


def significant_lines(data):
    return {line.strip().lower() for line in data.splitlines() if len(line.strip()) >= VERBATIM}


def make_patches(game, pending, scripts):
    """Fill in bases and ops, adding bases until no game text is left in the ops."""
    while True:
        wanted = set()
        for entry, data, sources in pending:
            entry['ops'] = delta([game.read(name) for name in sources], data)
            wanted |= windows(entry['ops'])
        holders = {}
        for name, content in scripts.items():
            for i in range(len(content) - VERBATIM + 1):
                piece = content[i:i + VERBATIM]
                if piece in wanted:
                    holders.setdefault(piece, set()).add(name)
        grown = False
        for entry, data, sources in pending:
            left = windows(entry['ops']) & holders.keys()
            while left:
                counts = {}
                for piece in left:
                    for name in holders[piece]:
                        counts[name] = counts.get(name, 0) + 1
                name = min(counts, key=lambda n: (-counts[n], len(scripts[n]), n))
                if name in sources:
                    raise ValueError('Game text left in a recipe: ' + entry['target'])
                sources.append(name)
                left = {piece for piece in left if name not in holders[piece]}
                grown = True
        if not grown:
            break
    for entry, data, sources in pending:
        entry['bases'] = [{'source': n, 'sha256': digest(game.read(n))} for n in sources]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('game', type=Path)
    p.add_argument('overrides', type=Path)
    a = p.parse_args()
    game = GameData(a.game)
    here = Path(__file__).resolve().parent
    # Scripts come from data*.pak only, so they do not depend on the language.
    scripts = {name: game.read(name) for name in sorted(game.index) if name.endswith('.asl')}
    recipe = {'version': 3, 'min_engine': MIN_ENGINE, 'retired': list(RETIRED), 'files': [],
              'menu': {}}
    pending, authored = [], []
    for path in sorted(a.overrides.rglob('*')):
        if not path.is_file():
            continue
        name = path.relative_to(a.overrides).as_posix()
        data = path.read_bytes()
        if '/levels/menu/' in name:
            recipe['menu'][name] = digest(data)
            continue
        if name.endswith('portable_apparatus[icon].bmp'):
            recipe['apparatus_icon_sha256'] = digest(data)
            continue
        entry = {'target': name}
        source = DERIVED.get(name, name.removeprefix('port/'))
        if source in game.index:
            if game.read(source) == data:
                entry.update(kind='copy', source=source)
            elif path.suffix not in TEXT:
                raise ValueError('Unclassified derived asset: ' + name)
            else:
                entry['kind'] = 'patch'
                pending.append((entry, data, [source]))
        else:
            if name not in AUTHORED:
                raise ValueError('New file: add it to DERIVED, or to AUTHORED if it was '
                                 'written for the port: ' + name)
            if path.suffix == '.asl':
                own = significant_lines(data)
                for other, content in scripts.items():
                    if len(own & significant_lines(content)) > MAX_SHARED_LINES:
                        raise ValueError('%s is largely a copy of %s; move it to DERIVED'
                                         % (name, other))
            entry['kind'] = 'new'
            authored.append((path, name))
        entry['sha256'] = digest(data)
        recipe['files'].append(entry)
    make_patches(game, pending, scripts)
    # Resources the menu scene and the icon are built from, checked before a build.
    recipe['inputs'] = {name: digest(game.read(name)) for name in INPUT_RESOURCES}
    # Written last: a refused file must not leave half a release behind.
    shutil.rmtree(here / 'assets', ignore_errors=True)
    for path, name in authored:
        target = here / 'assets' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    (here / 'recipes.json').write_text(json.dumps(recipe, indent=1) + '\n')
    print('Recipes:', len(recipe['files']), 'menu:', len(recipe['menu']))


if __name__ == '__main__':
    main()
