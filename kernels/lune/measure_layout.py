from PIL import Image

im = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB')
W, H = im.size
px = im.load()
print('size', W, H)


def is_bright(x, y):
    r, g, b = px[x, y]
    return r > 170 and g > 170 and b > 170


def bbox(x0, x1, y0, y1, pred):
    mnx, mxx, mny, mxy, n = 10**9, -1, 10**9, -1, 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            if pred(x, y):
                n += 1
                mnx = min(mnx, x)
                mxx = max(mxx, x)
                mny = min(mny, y)
                mxy = max(mxy, y)
    if n == 0:
        return None
    return (mnx, mxx, mny, mxy, n)


print('name', bbox(300, 700, 830, 885, is_bright))
print('text', bbox(300, 1700, 885, 950, is_bright))
print('divider', bbox(250, 1750, 915, 1005, is_bright))
print('prompt', bbox(1750, 1920, 930, 1070, is_bright))


def is_teal(x, y):
    r, g, b = px[x, y]
    return r < 120 and g > 110 and b > 120 and (b - r) > 60


print('teal', bbox(0, W, 950, H, is_teal))
cruns = []
inrun = False
s = 0
for x in range(W):
    v = 0
    for y in range(1000, H):
        if is_teal(x, y):
            v += 1
    if v > 4 and not inrun:
        inrun = True
        s = x
    elif v <= 4 and inrun:
        inrun = False
        if x - 1 - s >= 5:
            cruns.append((s, x - 1))
print('teal cols', cruns)
