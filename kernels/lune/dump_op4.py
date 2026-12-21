import sys
from collections import Counter
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
c = Counter()
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        if g == 0x10 and op == 4:
            c[sw(data)[:8].hex()] += 1
print(len(c))
for k, v in c.most_common(40):
    print(v, k)
