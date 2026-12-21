import struct
from PIL import Image
import list_pacs as L
from grp_decode import decode_rle


def load_layer(name):
    for pac in ('Bgrd.pac', 'grd_2.pac'):
        ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + pac))
        if name in ents:
            off, sz = ents[name]
            f = open(L.G + pac, 'rb')
            f.seek(off)
            b = f.read(sz)
            f.close()
            mode, cw, ch, bpp = struct.unpack('<HHHH', b[:8])
            x0, x1, y0, y1 = struct.unpack('<HHHH', b[8:16])
            sizes = struct.unpack('<4I', b[16:32])
            W, H = (x1 - x0) & 0xffff, (y1 - y0) & 0xffff
            p = 32
            chs = []
            for s in sizes:
                c = b[p:p + s]
                p += s
                chs.append(decode_rle(c, W * H) if s else bytes(W * H))
            img = Image.new('RGBA', (W, H))
            px = img.load()
            has_a = sizes[0] != 0
            for y in range(H):
                for x in range(W):
                    i = (H - 1 - y) * W + x
                    if has_a:
                        px[x, y] = (chs[1][i], chs[2][i], chs[3][i], chs[0][i])
                    else:
                        px[x, y] = (chs[1][i], chs[2][i], chs[3][i], 255)
            return img, cw, ch, x0, y0, x1, y1
    return None, 0, 0, 0, 0, 0, 0


def chara_map():
    import sys
    sys.path.insert(0, '.')
    from srp import load_pac, GAME_DIR
    d, ents, order = load_pac(GAME_DIR + 'srp.pac')
    o, s = ents['_charafilemacro']
    b = d[o:o + s]
    p = 0
    mp = {}
    while p + 2 <= len(b):
        ln = int.from_bytes(b[p:p + 2], 'little')
        p += 2
        if ln == 0 or p + ln > len(b):
            break
        t = b[p:p + ln].decode('cp932', 'replace')
        p += ln
        if '=' in t and not t.startswith('['):
            k, v = t.split('=', 1)
            mp[k] = v.split('/')
    return mp


if __name__ == '__main__':
    mp = chara_map()
    key = 'fm_C07a_01_0_0_0_110'
    print('layers:', mp.get(key))
    canvas = None
    for nm in mp[key]:
        img, cw, ch, x0, y0, x1, y1 = load_layer(nm)
        print(nm, img.size, 'canvas', cw, ch, 'rect', x0, y0, x1, y1, 'paste_y', ch - y1)
        if canvas is None:
            canvas = Image.new('RGBA', (cw, ch), (0, 0, 0, 0))
        canvas.alpha_composite(img, (x0, ch - y1))
    canvas.save('/tmp/chara_comp.png')
    print('saved /tmp/chara_comp.png', canvas.size)
