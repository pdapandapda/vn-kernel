import sys
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
seen = {}
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        if g == 0x20 and op == 0xcb:
            t = sw(data).decode('cp932', 'replace')
            parts = t[3:].split(',')
            for pt in parts:
                seen[pt] = seen.get(pt, 0) + 1
for k, v in list(seen.items())[:40]:
    print(v, repr(k))
print('distinct', len(seen))
