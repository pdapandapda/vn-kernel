import sys
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
n = 0
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        t = sw(data).decode('cp932', 'replace')
        if 'BG0' in t or 'bg0' in t or 'chr' in t or 'effect' in t:
            if n < 40:
                print(nm, hex(g), hex(op), repr(t[:90]))
            n += 1
print('total', n)
