import sys
import struct
from PIL import Image
import list_pacs as L
from grp_decode import decode_rle

def load(name, pac='Agrd.pac'):
    ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + pac))
    off, sz = ents[name]
    f = open(L.G + pac, 'rb'); f.seek(off); b = f.read(sz); f.close()
    mode, w, h, bpp = struct.unpack('<HHHH', b[:8])
    x0, x1, y0, y1 = struct.unpack('<HHHH', b[8:16])
    sizes = struct.unpack('<4I', b[16:32])
    W, H = (x1 - x0) & 0xffff, (y1 - y0) & 0xffff
    p = 32
    ch = []
    for s in sizes:
        c = b[p:p + s]
        p += s
        ch.append(decode_rle(c, W * H) if s else bytes(W * H))
    return W, H, ch

if __name__ == '__main__':
    name = sys.argv[1]
    pac = sys.argv[2] if len(sys.argv) > 2 else 'Agrd.pac'
    W, H, ch = load(name, pac)
    has_alpha = bool(sizes_has_alpha_flag := False)
    has_alpha = any(ch[0])
    img = Image.new('RGBA', (W, H))
    px = img.load()
    for y in range(H):
        for x in range(W):
            i = y * W + x
            if has_alpha:
                r, g, b, a = ch[1][i], ch[2][i], ch[3][i], ch[0][i]
            else:
                r, g, b, a = ch[1][i], ch[2][i], ch[3][i], 255
            px[x, H - 1 - y] = (r, g, b, a)
    out = '/tmp/grp_%s.png' % name.replace('/', '_')
    img.save(out)
    print('saved', out, W, H)
