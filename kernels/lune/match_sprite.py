from PIL import Image
import numpy as np

shot = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
Sg = np.asarray(shot).astype(np.float32).mean(axis=2)

canvas = Image.new('RGBA', (601, 2048), (0, 0, 0, 0))
canvas.alpha_composite(Image.open('/tmp/grp_C07a_01_0_0_0_00.png').convert('RGBA'), (66, 30))
canvas.alpha_composite(Image.open('/tmp/grp_C07a_00_0_0_0_110.png').convert('RGBA'), (229, 168))


def search(sc, step, dstep, xr, yr):
    t = canvas.resize((int(601 * sc), int(2048 * sc)), Image.LANCZOS)
    ta = np.asarray(t)
    alpha = ta[:, :, 3] > 200
    gray = ta[:, :, :3].astype(np.float32).mean(axis=2)
    ys, xs = np.where(alpha)
    sel = ((ys % step) == 0) & ((xs % step) == 0)
    oy, ox = ys[sel], xs[sel]
    ov = gray[oy, ox]
    # only template points that would land y<680 for any candidate dy
    best = None
    for dy in range(yr[0], yr[1], dstep):
        sy = oy + dy
        ok = (sy >= 0) & (sy < 680)
        if ok.sum() < 200:
            continue
        oy2, ox2, ov2, sy2 = oy[ok], ox[ok], ov[ok], sy[ok]
        for dx in range(xr[0], xr[1], dstep):
            sx = ox2 + dx
            ok2 = (sx >= 0) & (sx < 1280)
            if ok2.sum() < 200:
                continue
            d = Sg[sy2[ok2], sx[ok2]] - ov2[ok2]
            mse = float((d * d).mean())
            if best is None or mse < best[0]:
                best = (mse, dx, dy, int(ok2.sum()))
    return best

for sc in [0.72, 0.66, 0.60, 0.50, 0.36]:
    b = search(sc, 16, 4, (0, 520), (-150, 380))
    print('sc', sc, 'best', b)
