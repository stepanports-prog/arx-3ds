import struct, sys
KEY_FULL = b"AVQF3FCKE50GRIAYXJP2AMEYO5QGA0JGIIH2NHBTVOA1VOGGU5H3GSSIARKPRQPQKKYEOIAQG1XRX0J4F5OEAEFI4DD3LL45VJTVOA1VOGGUKE50GRIAYX"
KEY_DEMO = b"NSIARKPRQPHBTE50GRIH3AYXJP2AMF3FCEYAVQO5QGA0JGIIH2AYXKVOA1VOGGU5GSQKKYEOIAQG1XRX0J4F5OEAEFI4DD3LL45VJTVOA1VOGGUKE50GRI"

def parse(path):
    """returns list of dicts: path, offset, flags, usize, size"""
    with open(path,'rb') as f:
        fat_off, = struct.unpack('<I', f.read(4))
        f.seek(fat_off)
        fat_size, = struct.unpack('<I', f.read(4))
        fat = bytearray(f.read(fat_size))
    first = struct.unpack('<I', bytes(fat[:4]))[0]
    key = KEY_FULL if first==0x46515641 else KEY_DEMO if first==0x4149534E else None
    if key:
        for i in range(len(fat)):
            fat[i] ^= key[i % len(key)]
    pos = 0
    def cstr():
        nonlocal pos
        e = fat.index(0, pos)
        s = bytes(fat[pos:e]).decode('latin-1'); pos = e+1; return s
    ents = []
    while pos < len(fat):
        d = cstr().replace('\\','/').lower().strip('/')
        n, = struct.unpack_from('<I', fat, pos); pos += 4
        for _ in range(n):
            name = cstr().lower()
            off, fl, us, sz = struct.unpack_from('<IIII', fat, pos); pos += 16
            ents.append(dict(path=(d+'/'+name) if d else name, dir=d, offset=off, flags=fl,
                             usize=us, size=sz, comp=bool(fl&1) and sz!=0))
    return ents, fat_off, fat_size, (key is not None)

if __name__=='__main__':
    ents, fo, fs_, k = parse(sys.argv[1])
    print(len(ents), 'entries; fat_off', fo, 'fat_size', fs_, 'key', k)
