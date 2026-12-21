import sys
from collections import Counter, defaultdict
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
cmds = defaultdict(Counter)
samples = defaultdict(list)
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for ti, (p, ln, g, op, data) in enumerate(tokens(b)):
        if g in (0x30, 0x40, 0x50, 0x10, 0x20, 0x00):
            key = (g, op)
            swd = sw(data)
            cmds[g][op] += 1
            if len(samples[key]) < 6:
                samples[key].append((nm, ti, ln, swd.hex(' '), repr(swd.decode('cp932', 'replace')[:80])))
for g in sorted(cmds):
    print('==== group', hex(g), 'distinct ops', len(cmds[g]))
    for op, c in cmds[g].most_common():
        print('  op=%04x count=%d' % (op, c), samples[(g, op)][:2])
