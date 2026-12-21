import struct
from collections import Counter
import list_pacs as L

ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + 'Agrd.pac'))
off, sz = ents['sys_message_base_01']
b = open(L.G + 'Agrd.pac', 'rb').read()[off:off + sz]
w, h = struct.unpack('<HH', b[2:6])
bpp = struct.unpack('<H', b[6:8])[0]
sizes = struct.unpack('<4I', b[16:32])
print('w,h,bpp', w, h, bpp, 'sizes', sizes)
p = 32
for ci, ss in enumerate(sizes):
    ch = b[p:p + ss]
    p += ss
    print('chunk', ci, 'len', ss, 'head', ch[:48].hex(' '))
    print('  hist', Counter(ch).most_common(6))
