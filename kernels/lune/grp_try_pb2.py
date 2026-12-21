import struct
import list_pacs as L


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


ents = L.load_pac(L.G + 'Agrd.pac')
f = open(L.G + 'Agrd.pac', 'rb')
rows = []
for nm, off, sz in ents:
    f.seek(off)
    b = f.read(32)
    if len(b) < 32:
        continue
    mode, w, h, bpp = struct.unpack('<HHHH', b[:8])
    sizes = struct.unpack('<4I', b[16:32])
    if mode == 0x102 and sum(sizes) + 32 == sz and sz > 200 and sz < 120000:
        rows.append((sz, nm, off, w, h, sizes))
rows.sort()
for sz, nm, off, w, h, sizes in rows[:12]:
    f.seek(off)
    b = f.read(sz)
    p = 32
    res = []
    for s in sizes:
        ch = b[p:p + s]
        p += s
        o = packbits(ch)
        res.append((len(o), w * h))
    print(nm, 'w,h', w, h, 'sizes', sizes, 'pb', [r[0] for r in res], 'ratio', [round(r[0] / max(1, r[1]), 2) for r in res])
