import sys, struct
sys.path.insert(0, '.')
from pe_util import *
pe, data = load()
target = int(sys.argv[1], 16)
lo, hi = 0x1000, 0xbd000
for i in range(lo, hi - 5):
    if data[i] == 0xE8:
        rel = struct.unpack_from('<i', data, i + 1)[0]
        va = off2va(pe, i)
        if va + 5 + rel == target:
            print(hex(va))
