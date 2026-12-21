from PIL import Image
import numpy as np

shot = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
S = np.asarray(shot).astype(np.float32)
Sg = S.mean(axis=2)

canvas = Image.new('RGBA', (601, 2048), (0, 0, 0, 0))
canvas.alpha_composite(Image.open('/tmp/grp_C07a_01_0_0_0_00.png').convert('RGBA'), (66, 30))
canvas.alpha_composite(Image.open('/tmp/grp_C07a_00_0_0_0_110.png').convert('RGBA'), (229, 168))

sc = 0.72
t = canvas.resize((int(601 * sc), int(2048 * sc)), Image.LANCZOS)
ta = np.asarray(t)
alpha = ta[:, :, 3] > 220
gray = ta[:, :, :3].astype(np.float32).mean(axis=2)
ys, xs = np.where(alpha)
sel = ((ys % 4) == 0) & ((xs % 4) == 0)
oy, ox = ys[sel], xs[sel]
ov = gray[oy, ox]
best = []
for dy in range(20, 80):
    sy = oy + dy
    ok = (sy >= 0) & (sy < 680)
    if ok.sum() < 1000:
        continue
    for dx in range(390, 460):
        sx = ox + dx
        ok2 = ok & (sx >= 0) & (sx < 1280)
        d = Sg[sy[ok2], sx[ok2]] - ov[ok2]
        mse = float((d * d).mean())
        best.append((mse, dx, dy))
best.sort()
print(best[:10])
