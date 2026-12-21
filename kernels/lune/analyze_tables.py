import sys, struct
sys.path.insert(0, '.')
from pe_util import *

pe, data = load()
for name, jt, idx, n in [('G10', 0x427f40, 0x427fa4, 0x60), ('G00', 0x4268f0, 0x42691c, 0x52)]:
    print('==', name)
    vals = struct.unpack('<8I', rd(data, pe, jt, 32))
    print('raw targets', [hex(v) for v in vals])
    b = rd(data, pe, idx, n)
    print('idx', list(b[:16]), '...')
    for op in [0, 1, 2, 3, 4, 0x14]:
        k = b[op] if op < len(b) else None
        t = vals[k] if k is not None and k < len(vals) else None
        print(' op', hex(op), 'bucket', k, 'target', hex(t) if t else None)
