#!/usr/bin/env python3
"""Extract the goblin fishing camp as a small, ordinary Arx level.

No game scripts or quest state are copied. Geometry, UVs and baked vertex
lighting come from the original map. Run with an unpacked game data directory.
"""
import argparse
import json
from pathlib import Path
import struct as s
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from blast import blast

DLF_HEADER = 8520
LLF_HEADER = 7464
POLY_SIZE = 172


def extract(source, output, radius):
    level = 15
    root = source / 'graph/levels' / f'level{level}'
    dlf = (root / f'level{level}.dlf').read_bytes()
    body = blast(dlf[DLF_HEADER:])
    scene_count, count = s.unpack_from('<ii', dlf, 304)
    assert scene_count == 1
    entities = [body[640+i*664:640+(i+1)*664] for i in range(count)]
    # The first underground map after the prison hatch (ADR 0031).
    # Original campfire, original fisherman and original guard, unmodified positions.
    center = (5951.0, -1.6123046875, -1123.0)
    goblins = [e for e in entities if b'goblin_base.teo' in e[:512].lower()
               and s.unpack_from('<i', e, 536)[0] in (61, 62)]
    assert len(goblins) == 2
    fts = (source / 'game/graph/levels' / f'level{level}' / 'fast.fts').read_bytes()
    files, = s.unpack_from('<i', fts, 256)
    data = blast(fts[280 + files*768:])
    header = bytearray(data[:56])
    _, nx, nz, nt, np, na = s.unpack_from('<f5i', header)
    trans = s.unpack_from('<3f', header, 36)
    world = tuple(a+b for a,b in zip(center, trans))
    textures = [data[56+i*264:56+(i+1)*264] for i in range(nt)]
    pos = 56 + nt*264
    cells, refs, used, color_indices = [], [], set(), []
    color_index = 0
    kept = 0
    for z in range(nz):
        for x in range(nx):
            n, anchors = s.unpack_from('<ii', data, pos)
            pos += 8
            polys = []
            for _ in range(n):
                poly = bytearray(data[pos:pos+POLY_SIZE])
                pos += POLY_SIZE
                kind, = s.unpack_from('<i', poly, 164)
                nv = 4 if kind & 64 else 3
                points = [(s.unpack_from('<f', poly, i*20+4)[0],
                           s.unpack_from('<f', poly, i*20)[0],
                           s.unpack_from('<f', poly, i*20+8)[0]) for i in range(nv)]
                # Keep complete polygons touching the crop, with a camera margin.
                near = any((p[0]-world[0])**2+(p[2]-world[2])**2 <= radius**2
                           for p in points)
                if near:
                    s.pack_into('<h', poly, 168, 1)
                    refs.append(s.pack('<4h', x, z, len(polys), 0))
                    polys.append(poly)
                    used.add(s.unpack_from('<i', poly, 80)[0])
                    color_indices.extend(range(color_index, color_index+nv))
                    kept += 1
                color_index += nv
            pos += anchors*4
            cells.append(s.pack('<ii', len(polys), 0) + b''.join(polys))
    selected = [t for t in textures if s.unpack_from('<i', t)[0] in used]
    s.pack_into('<iii', header, 12, len(selected), kept, 0)
    s.pack_into('<ii', header, 48, 0, 1)
    # One room, no portals, anchors or navigation: only a camera and actors.
    room0 = s.pack('<8i', *([0]*8))
    room1 = s.pack('<8i', 0, len(refs), *([0]*6)) + b''.join(refs)
    distances = s.pack('<f6f', -1, *([0.0]*6))*4
    scene = bytes(header)+b''.join(selected)+b''.join(cells)+room0+room1+distances
    unique = bytearray(280)
    s.pack_into('<f', unique, 260, s.unpack_from('<f', header)[0])
    target = output / 'game/graph/levels/menu'
    target.mkdir(parents=True, exist_ok=True)
    (target / 'fast.fts').write_bytes(unique+scene)

    # Keep nearby scenery and props, but no other NPCs or markers.
    chosen = []
    for e in entities:
        name = e[:512].split(b'\0')[0].lower()
        p = s.unpack_from('<3f', e, 512)
        is_actor = e in goblins
        if is_actor or (b'\\npc\\' not in name and b'\\marker' not in name
                        and sum((p[i]-center[i])**2 for i in range(3)) < radius**2):
            chosen.append(e)
    dh = bytearray(dlf[:DLF_HEADER])
    s.pack_into('<f', dh, 0, 1.43)  # the normal loader accepts uncompressed older files
    s.pack_into('<6i', dh, 304, 1, len(chosen), 0, 0, 0, 0)
    s.pack_into('<6i', dh, 1352, *([0]*6))
    scn = bytearray(640)
    path = b'graph/levels/menu'
    scn[:len(path)] = path
    target = output / 'graph/levels/menu'
    target.mkdir(parents=True, exist_ok=True)
    (target / 'level15.dlf').write_bytes(dh+scn+b''.join(chosen))
    llf = blast((root / 'level15.llf').read_bytes())
    lh = bytearray(llf[:LLF_HEADER])
    nl, = s.unpack_from('<i', lh, 280)
    lights = [llf[LLF_HEADER+i*296:LLF_HEADER+(i+1)*296] for i in range(nl)]
    lights = [light for light in lights if sum((a-b)**2 for a,b in
              zip(s.unpack_from('<3f', light), center)) < (radius+1000)**2]
    s.pack_into('<i', lh, 280, len(lights))
    off = LLF_HEADER+nl*296
    colors, = s.unpack_from('<i', llf, off)
    assert colors == color_index, (colors, color_index)
    values = llf[off+16:]
    assert len(values) >= colors*4
    lighting = s.pack('<4i', len(color_indices), 0, 0, 0)
    lighting += b''.join(values[i*4:i*4+4] for i in color_indices)
    (target / 'level15.llf').write_bytes(lh+b''.join(lights)+lighting)
    manifest = dict(source_level=level, actors=['goblin_base_0061','goblin_base_0062'], center=world,
                    crop_radius=radius,
                    polygons=kept, original_polygons=np, textures=len(selected),
                    original_textures=nt, lights=len(lights), entities=len(chosen),
                    scene_bytes=len(unique)+len(scene))
    write_manifest(target / 'manifest.json', manifest)
    print(json.dumps(manifest, indent=2))


def write_manifest(path, manifest):
    # Bytes, not text: Windows would write CRLF and the file would fail its checksum.
    path.write_bytes((json.dumps(manifest, indent=2)+'\n').encode('ascii'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--radius', type=float, default=2400)
    args = parser.parse_args()
    extract(args.source, args.output, args.radius)
