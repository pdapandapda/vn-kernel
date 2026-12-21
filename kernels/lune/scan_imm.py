import struct
import sys
sys.path.insert(0, '.')
from pe_util import *

pe, data = load()
for val in [0x101, 0x102, 0xf002, 0x2d0, 0x500]:
    pat = struct.pack('<I', val)
    hits = []
    i = 0x1000
    while True:
        i = data.find(pat, i, 0xbd000)
        if i < 0:
            break
        hits.append(hex(off2va(pe, i)))
        i += 1
    print(hex(val), len(hits), hits[:12])
