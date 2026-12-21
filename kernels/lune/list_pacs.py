import struct, os, glob
from collections import Counter

def find_game():
    for p in glob.glob('/home/pda/Downloads/*/srp.pac'):
        return os.path.dirname(p) + '/'
    return None

G = find_game()

def load_pac(fn):
    with open(fn, 'rb') as f:
        cnt, nl, off = struct.unpack('<HBI', f.read(7))
        idx = f.read(cnt * (nl + 12))
    ents = []
    for i in range(cnt):
        e = idx[i * (nl + 12):(i + 1) * (nl + 12)]
        name = e[:nl].split(b'\0')[0].decode('ascii', 'replace')
        rel = struct.unpack_from('<I', e, nl)[0]
        size = struct.unpack_from('<I', e, nl + 8)[0]
        ents.append((name, off + rel, size))
    return ents

if __name__ == '__main__':
    for fn in sorted(glob.glob(G + '*.pac')):
        ents = load_pac(fn)
        print('====', os.path.basename(fn), len(ents))
        for nm, off, sz in ents[:6]:
            f = open(fn, 'rb')
            f.seek(off)
            head = f.read(24)
            f.close()
            print('  ', repr(nm), sz, head[:16].hex(' '), head[:8])
