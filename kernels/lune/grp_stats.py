import struct
from collections import Counter
import list_pacs as L

for pac in ['Agrd.pac', 'Bgrd.pac', 'Cgrd.pac', 'vic.pac']:
    ents = L.load_pac(L.G + pac)
    f = open(L.G + pac, 'rb')
    c = Counter()
    raw_hits = []
    for nm, off, sz in ents[:400]:
        f.seek(off)
        b = f.read(32)
        if len(b) < 32:
            continue
        mode, w, h, bpp = struct.unpack('<HHHH', b[:8])
        u = struct.unpack('<8I', b[:32])
        sizes = u[4:8]
        c[(hex(mode), bpp)] += 1
        if sum(sizes) + 32 != sz and w and h and sz >= 32 + w * h * (bpp // 8 if bpp else 1) // 2:
            if sum(sizes) == 0 and sz > 32:
                raw_hits.append((nm, sz, hex(mode), w, h, bpp))
    print('==', pac, c.most_common(12))
    print('  raw-like:', raw_hits[:5])
    f.close()
