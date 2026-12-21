import sys, struct
sys.path.insert(0, '.')
from pe_util import *

pe, data = load()
for name, jt in [('G20', 0x42ad6c), ('G30', 0x42b504), ('G40', 0x42bc8c), ('G50', 0x4262a8)]:
    print('====', name, hex(jt))
    o = va2off(pe, jt)
    # print 24 dwords and following bytes
    for i in range(0, 12):
        v = struct.unpack_from('<I', data, o + 4 * i)[0]
        print('  +%02x %08x' % (4 * i, v), end='')
        if i % 4 == 3:
            print()
    # bytes after 40 dwords
    print('  bytes at +0xa0:', data[o + 0xa0:o + 0xa0 + 64].hex(' '))
