import struct
import list_pacs as L

ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + 'Agrd.pac'))
off, sz = ents['sys_message_base_01']
b = open(L.G + 'Agrd.pac', 'rb').read()[off:off + sz]
w, h = struct.unpack('<HH', b[2:6])
sizes = struct.unpack('<4I', b[16:32])
c0 = b[32:32 + sizes[0]]
c1 = b[32 + sizes[0]:32 + sizes[0] + sizes[1]]
target = w * h


def packbits(data):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        k = data[i]
        i += 1
        if k < 128:
            cnt = k + 1
            out += data[i:i + cnt]
            i += cnt
        elif k > 128:
            cnt = 257 - k
            if i < n:
                out += bytes([data[i]]) * cnt
                i += 1
    return out


for nm, c in [('c0', c0), ('c1', c1)]:
    o = packbits(c)
    print(nm, 'packbits out', len(o), 'target', target, 'head', o[:24].hex(' '))
