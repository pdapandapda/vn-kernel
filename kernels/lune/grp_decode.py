import struct
import list_pacs as L


def decode_rle(data, expect):
    out = bytearray()
    i = 0
    n = len(data)
    while i < n and len(out) < expect:
        c = data[i]
        i += 1
        cnt = c & 0x7F
        if cnt == 0:
            if c & 0x80:
                i += 1
            continue
        if c & 0x80:
            if i >= n:
                break
            v = data[i]
            i += 1
            out += bytes([v]) * cnt
        else:
            out += data[i:i + cnt]
            i += cnt
    return out


def unpack(name, pac='Agrd.pac'):
    ents = dict((e[0], (e[1], e[2])) for e in L.load_pac(L.G + pac))
    off, sz = ents[name]
    b = open(L.G + pac, 'rb').read()[off:off + sz]
    mode, w, h, bpp = struct.unpack('<HHHH', b[:8])
    x0, x1, y0, y1 = struct.unpack('<HHHH', b[8:16])
    sizes = struct.unpack('<4I', b[16:32])
    W, H = (x1 - x0) & 0xffff, (y1 - y0) & 0xffff
    print(name, mode, w, h, bpp, 'rect', x0, y0, x1, y1, 'WH', W, H, 'sizes', sizes)
    p = 32
    chans = []
    for s in sizes:
        ch = b[p:p + s]
        p += s
        if s:
            d = decode_rle(ch, W * H)
            print('  chunk', s, '->', len(d), 'expect', W * H, 'head', d[:16].hex(' '))
            chans.append(d)
        else:
            chans.append(bytes(W * H))
    return W, H, chans



if __name__ == '__main__':
    import sys
    from PIL import Image
    W, H, ch = unpack(sys.argv[1] if len(sys.argv) > 1 else 'sys_message_base_01')
    if len(ch) == 4:
        img = Image.new('RGBA', (W, H))
        px = img.load()
        for y in range(H):
            for x in range(W):
                i = y * W + x
                px[x, y] = (ch[0][i], ch[1][i], ch[2][i], ch[3][i])
        img.save('/tmp/grp_out.png')
        print('saved /tmp/grp_out.png', W, H)
