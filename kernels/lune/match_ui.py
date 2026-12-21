from PIL import Image
import numpy as np

shot = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
S = np.asarray(shot).astype(np.float32).mean(axis=2)

t = Image.open('/tmp/ui_sys_window_menu_b01.png').convert('RGBA')
ta = np.asarray(t)
a = ta[:, :, 3].astype(np.float32) / 255.0
g = ta[:, :, :3].astype(np.float32).mean(axis=2)
h, w = a.shape
best = None
for y0 in range(580, 660):
    for x0 in range(150, 250):
        if y0 + h > 720 or x0 + w > 1280:
            continue
        sub = S[y0:y0 + h, x0:x0 + w]
        m = a > 0.5
        # bright on white ornament; use binary threshold to ignore bg
        pred = (g[m] > 150)
        real = (sub[m] > 150)
        score = float((pred == real).mean())
        if best is None or score > best[0]:
            best = (score, x0, y0)
print('divider best', best)
