import sys
from collections import Counter, defaultdict
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
cnt = Counter()
samples = defaultdict(list)
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        k = (g, op)
        cnt[k] += 1
        if len(samples[k]) < 3 and g != 0x10:
            samples[k].append((nm, sw(data)[:30].hex()))
for g in (0x00, 0x20, 0x30, 0x40, 0x50):
    print('=== group', hex(g))
    for (gg, op), v in sorted(cnt.items(), key=lambda kv: -kv[1]):
        if gg != g:
            continue
        print(f'  op={op:#06x} n={v:5d} samples={samples[(gg, op)][:2]}')
