import sys
from collections import defaultdict
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
shown = defaultdict(int)
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        if g == 0 and op not in (0, 2, 3):
            if shown[(g, op)] < 3:
                shown[(g, op)] += 1
                t = sw(data).decode('cp932', 'replace')
                print(hex(op), nm, repr(t[:110]))
