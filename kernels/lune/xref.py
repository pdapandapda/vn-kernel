import sys, struct
sys.path.insert(0, '.')
from pe_util import *
pe, data = load()
va = int(sys.argv[1], 16)
pat = struct.pack('<I', va)
i = 0
while True:
    i = data.find(pat, i)
    if i < 0 or i >= 0xbd000:
        break
    if i < 0xbc000:
        print(hex(off2va(pe, i)))
    i += 1
