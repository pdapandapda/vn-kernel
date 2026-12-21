from PIL import Image

im = Image.open('/tmp/ui_sys_system_button_01.png').convert('RGBA')
W, H = im.size
px = im.load()
# row bands where alpha>20
rows = [sum(1 for x in range(W) if px[x, y][3] > 20) for y in range(H)]
runs = []
inr = False
s = 0
for y in range(H):
    if rows[y] > 0 and not inr:
        inr = True
        s = y
    elif rows[y] == 0 and inr:
        inr = False
        runs.append((s, y - 1))
print('row bands', runs[:30])
for y0, y1 in runs[:6]:
    cols = [sum(1 for y in range(y0, y1 + 1) if px[x, y][3] > 20) for x in range(W)]
    cr = []
    inr = False
    s = 0
    for x in range(W):
        if cols[x] > 0 and not inr:
            inr = True
            s = x
        elif cols[x] == 0 and inr:
            inr = False
            if x - s >= 3:
                cr.append((s, x - 1))
    print((y0, y1), cr[:20])
