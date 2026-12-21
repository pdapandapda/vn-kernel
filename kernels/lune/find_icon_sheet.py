import struct
import list_pacs as L

ents = L.load_pac(L.G + 'Agrd.pac')
f = open(L.G + 'Agrd.pac', 'rb')
for nm, off, sz in ents:
    if sz < 40:
        continue
    f.seek(off)
    b = f.read(32)
    mode, cw, ch, bpp, x0, x1, y0, y1 = struct.unpack('<8H', b[:16])
    W, H = (x1 - x0) & 0xffff, (y1 - y0) & 0xffff
    if 400 <= W <= 1400 and 24 <= H <= 80:
        print(nm, W, H, 'canvas', cw, ch)
