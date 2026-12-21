import sys
sys.path.insert(0, '.')
from srp import *

raw = open(GAME_DIR + 'srp.pac', 'rb').read()
for kw in [b'MESSAGEWINDOW', b'MW_FRAM_DRAW']:
    print(kw, raw.find(kw))
d, ents, order = load_pac(GAME_DIR + 'srp.pac')
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        t = sw(data)
        if b'MESSAGEWINDOW' in t or b'MW_FRAM' in t:
            print('found', nm, hex(g), hex(op), repr(t[:100]))
