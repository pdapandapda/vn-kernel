from PIL import Image
import numpy as np


def rows(path, label):
    im = Image.open(path).convert('RGB').resize((1280, 720), Image.LANCZOS)
    a = np.asarray(im).astype(int)
    # bright text pixels only in left text zone
    m = (a[:, :, 0] > 190) & (a[:, :, 1] > 190) & (a[:, :, 2] > 190)
    zone = m[540:642, 225:980]
    cnt = zone.sum(axis=1)
    runs = []
    inr = False
    s = 0
    for i, v in enumerate(cnt):
        if v > 3 and not inr:
            inr = True
            s = i + 540
        elif v <= 3 and inr:
            inr = False
            if i + 540 - 1 - s >= 3:
                runs.append((s, i + 540 - 1, int(cnt[s - 540:i].max())))
    print(label, runs)
    # first text pixel x at name row range and dialogue rows
    for y0, y1 in [(555, 590), (592, 636)]:
        xs = []
        for y in range(y0, y1):
            for x in range(220, 1000):
                if m[y, x]:
                    xs.append(x)
        if xs:
            print('  zone', y0, y1, 'x', min(xs), max(xs))


rows('/tmp/lutris_frames/full_55.jpg', 'real')
rows('/tmp/align_700.png', 'ours')
