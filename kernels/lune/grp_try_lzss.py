import struct
import list_pacs as L

ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + 'Agrd.pac'))
off, sz = ents['sys_message_base_01']
b = open(L.G + 'Agrd.pac', 'rb').read()[off:off + sz]
w, h = struct.unpack('<HH', b[2:6])
sizes = struct.unpack('<4I', b[16:32])
p = 32 + sizes[0]
c0 = b[32:32 + sizes[0]]
c1 = b[p:p + sizes[1]]
target = w * h
print('target', target, 'c0', len(c0), 'c1', len(c1))


def try_lzss(data, lsb=True, poshigh=True):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        flags = data[i]
        i += 1
        for bit in range(8):
            if i >= n:
                break
            if lsb:
                f = (flags >> bit) & 1
            else:
                f = (flags >> (7 - bit)) & 1
            if f:
                out.append(data[i])
                i += 1
            else:
                if i + 1 >= n:
                    return out, i
                a, bb = data[i], data[i + 1]
                i += 2
                if poshigh:
                    pos = ((bb & 0xF0) << 4) | a
                    ln = (bb & 0x0F) + 3
                else:
                    pos = ((a & 0x0F) << 8) | bb
                    ln = (a >> 4) + 3
                if pos >= len(out) or pos == 0:
                    return out, -1
                for _ in range(ln):
                    out.append(out[-pos])
    return out, i


for lsb in (True, False):
    for ph in (True, False):
        out, used = try_lzss(c1, lsb, ph)
        print('lsb', lsb, 'poshigh', ph, 'out', len(out), 'target', target, 'used', used, 'of', len(c1))
        print('  head', out[:32].hex())
