import struct, sys
from PIL import Image
import list_pacs as L
from grp_decode import decode_rle


def load_from(pac, name):
    ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + pac))
    off, sz = ents[name]
    f = open(L.G + pac, 'rb')
    f.seek(off)
    b = f.read(sz)
    mode, cw, ch, bpp, x0, x1, y0, y1 = struct.unpack('<8H', b[:16])
    sizes = struct.unpack('<4I', b[16:32])
    W, H = x1 - x0, y1 - y0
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
            px[x, y] = (planes[1][i], planes[2][i], planes[3][i], planes[0][i] if has_a else 255)
    return img, (cw, ch, x0, x1, y0, y1)


if __name__ == '__main__':
    for nm in sys.argv[2:]:
        img, meta = load_from(sys.argv[1], nm)
        img.save('/tmp/ch_%s.png' % nm)
        print(nm, meta, img.size)
