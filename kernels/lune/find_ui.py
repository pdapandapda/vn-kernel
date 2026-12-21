import sys
sys.path.insert(0, '.')
from srp import *

d, ents, order = load_pac(GAME_DIR + 'srp.pac')
keys = ['sys_', '2_Select', 'menu', 'MMB', 'window', 'frame', 'message', 'choice', 'select']
seen = 0
for nm in order:
    o, s = ents[nm]
    b = d[o:o + s]
    for p, ln, g, op, data in tokens(b):
        t = sw(data).decode('cp932', 'replace')
        low = t.lower()
        if any(k.lower() in low for k in ['sys_message', 'sys_window', 'sys_mode', '2_select', 'sys_click', 'mmb_', 'sys_name']):
            if seen < 80:
                print(nm, hex(g), hex(op), repr(t[:90]))
            seen += 1
print('total', seen)
