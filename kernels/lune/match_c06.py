from PIL import Image
import numpy as np

shot = Image.open('/tmp/lutris_frames/f_138.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
Sg = np.asarray(shot).astype(np.float32).mean(axis=2)
base = Image.open('/tmp/ch_C06a_02_0_0_0_00.png').convert('RGBA')
for expr in ['001', '003']:
    canvas = Image.new('RGBA', (753, 2048), (0, 0, 0, 0))
    canvas.alpha_composite(base, (0, 68))
    canvas.alpha_composite(Image.open('/tmp/ch_C06a_00_0_0_0_%s.png' % expr).convert('RGBA'), (308, 206))
    sc = 0.72
    t = canvas.resize((int(753 * sc), int(2048 * sc)), Image.LANCZOS)
    ta = np.asarray(t)
    alpha = ta[:, :, 3] > 200
    gray = ta[:, :, :3].astype(np.float32).mean(axis=2)
    ys, xs = np.where(alpha)
    sel = ((ys % 12) == 0) & ((xs % 12) == 0)
    oy, ox = ys[sel], xs[sel]
    ov = gray[oy, ox]
    best = None
    for dy in range(-60, 140, 3):
        sy = oy + dy
        ok = (sy >= 0) & (sy < 680)
        if ok.sum() < 500:
            continue
        for dx in range(320, 430, 3):
            sx = ox + dx
            ok2 = ok & (sx >= 0) & (sx < 1280)
            if ok2.sum() < 500:
                continue
            d = Sg[sy[ok2], sx[ok2]] - ov[ok2]
            mse = float((d * d).mean())
            if best is None or mse < best[0]:
                best = (mse, dx, dy, int(ok2.sum()))
    print('expr', expr, 'best', best)
