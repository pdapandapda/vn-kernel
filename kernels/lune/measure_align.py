from PIL import Image

im = Image.open('/tmp/align1.png').convert('RGB')
W, H = im.size
px = im.load()
print(im.size)


def is_teal(x, y):
    r, g, b = px[x, y]
    return r < 120 and g > 110 and b > 120 and (b - r) > 60


cols = []
for x in range(W):
    c = 0
    for y in range(640, H):
        if is_teal(x, y):
            c += 1
    cols.append(c)
runs = []
inr = False
s = 0
for x in range(W):
    if cols[x] > 2 and not inr:
        inr = True
        s = x
    elif cols[x] <= 2 and inr:
        inr = False
        if x - 1 - s >= 4:
            runs.append((s, x - 1))
print('teal runs', runs)
ys = []
for y in range(600, H):
    for x in range(0, W, 3):
        if is_teal(x, y):
            ys.append(y)
            break
print('teal y', min(ys), max(ys))
pts = []
for y in range(600, H):
    for x in range(1030, W):
        r, g, b = px[x, y]
        if r > 230 and g > 230 and b > 230:
            pts.append((x, y))
if pts:
    print('prompt bbox', min(p[0] for p in pts), max(p[0] for p in pts),
          min(p[1] for p in pts), max(p[1] for p in pts))
