import sys
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
cnt = 0
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        if g == 0x10 and op == 0x2b:
            swd = sw(data)
            print(nm, repr(swd.decode('cp932', 'replace')[:100]))
            cnt += 1
print('total', cnt)
