import struct, sys
from PIL import Image
import list_pacs as L
from grp_decode import decode_rle

PAC = 'Agrd.pac'
ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + PAC))
f = open(L.G + PAC, 'rb')


def load(name):
    off, sz = ents[name]
    f.seek(off)
    b = f.read(sz)
    mode, cw, ch, bpp = struct.unpack('<4H', b[:8])
    x0, x1, y0, y1 = struct.unpack('<4H', b[8:16])
    sizes = struct.unpack('<4I', b[16:32])
    W = (x1 - x0) & 0xffff
    H = (y1 - y0) & 0xffff
    if mode == 0xf002 or W == 0 or H == 0:
        return None, dict(name=name, mode=hex(mode), canvas=(cw, ch), bpp=bpp, sz=sz, empty=True)
    p = 32
    planes = []
    for s in sizes:
        c = b[p:p + s]
        p += s
        planes.append(decode_rle(c, W * H) if s else bytes(W * H))
    img = Image.new('RGBA', (W, H))
    px = img.load()
    has_a = bool(sizes[0])
    for y in range(H):
        sy = H - 1 - y
        for x in range(W):
            i = sy * W + x
            a = planes[0][i] if has_a else 255
            px[x, y] = (planes[1][i], planes[2][i], planes[3][i], a)
    meta = dict(name=name, mode=hex(mode), canvas=(cw, ch), bpp=bpp,
                rect=(x0, x1, y0, y1), place=(x0, ch - y1), size=(W, H), sizes=sizes, sz=sz)
    return img, meta


if __name__ == '__main__':
    for nm in sys.argv[1:]:
        if nm not in ents:
            print(nm, 'MISSING')
            continue
        img, meta = load(nm)
        print(meta)
        if img is not None:
            img.save('/tmp/ui_%s.png' % nm)
