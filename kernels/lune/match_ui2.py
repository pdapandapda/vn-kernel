from PIL import Image
import numpy as np

shot = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
S = np.asarray(shot).astype(np.int32)
smask = (S[:, :, 0] < 130) & (S[:, :, 1] > 110) & (S[:, :, 2] > 120) & ((S[:, :, 2] - S[:, :, 0]) > 50)

t = Image.open('/tmp/ui_sys_window_button01.png').convert('RGBA')
ta = np.asarray(t).astype(np.int32)
# crop row 3 (y 263..281) x 0..900
row = ta[263:282, 0:900, :]
rmask = (row[:, :, 3] > 100) & (row[:, :, 0] < 130) & (row[:, :, 1] > 110) & (row[:, :, 2] > 120) & ((row[:, :, 2] - row[:, :, 0]) > 50)
ys, xs = np.where(rmask)
print('template teal pixels', len(xs), 'bbox', xs.min(), xs.max(), ys.min(), ys.max())
best = None
for y0 in range(660, 705):
    for x0 in range(240, 330):
        ok = 0
        tot = len(xs)
        for y, x in zip(ys[::7], xs[::7]):
            sy, sx = y0 + y, x0 + x
            if 0 <= sy < 720 and 0 <= sx < 1280 and smask[sy, sx]:
                ok += 1
        if best is None or ok > best[0]:
            best = (ok, x0, y0)
print('button row best', best, 'of', len(xs[::7]))
