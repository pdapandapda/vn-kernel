import struct
import list_pacs as L

for pac in ['Agrd.pac', 'Bgrd.pac']:
    ents = L.load_pac(L.G + pac)
    f = open(L.G + pac, 'rb')
    hits = 0
    for nm, off, sz in ents:
        f.seek(off)
        b = f.read(32)
        if len(b) < 32:
            continue
        mode, w, h, bpp = struct.unpack('<HHHH', b[:8])
        sizes = struct.unpack('<4I', b[16:32])
        if 0 in (w, h):
            continue
        plane = w * h
        for i, s in enumerate(sizes):
            if s and abs(s - plane) < plane * 0.02:
                hits += 1
                if hits <= 8:
                    print(pac, nm, 'w,h', w, h, 'chunk', i, 'size', s, 'plane', plane)
    print(pac, 'raw-size chunks:', hits)
