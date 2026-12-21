import sys
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
targets = {228, 539, 573, 610, 642, 695, 277, 288, 394, 201, 190, 1520, 640, 24}
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        d2 = sw(data)
        hits = []
        # scan both raw-swapped and raw for u16 values
        for srcname, src in (('sw', d2), ('raw', data)):
            for i in range(0, len(src) - 1, 2):
                v = src[i] | (src[i + 1] << 8)
                if v in targets:
                    hits.append((srcname, i, v))
        if len(hits) >= 2:
            print(nm, hex(g), hex(op), hits[:8], repr(d2[:70]))
