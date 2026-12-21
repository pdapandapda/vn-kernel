from PIL import Image

for name in ['sys_window_button', 'sys_window_button01', 'sys_window_button02', 'sys_window_menu_b01', 'sys_window_menu_b02', 'sys_window_base', 'sys_window_menu']:
    im = Image.open('/tmp/ui_%s.png' % name).convert('RGBA')
    W, H = im.size
    px = im.load()
    # bbox of alpha > 20
    mnx, mxx, mny, mxy, n = 10**9, -1, 10**9, -1, 0
    for y in range(H):
        for x in range(W):
            if px[x, y][3] > 20:
                n += 1
                mnx = min(mnx, x)
                mxx = max(mxx, x)
                mny = min(mny, y)
                mxy = max(mxy, y)
    print(name, (W, H), 'alpha bbox', (mnx, mxx, mny, mxy))
    if 'button' in name:
        # teal detection
        def teal(x, y):
            r, g, b, a = px[x, y]
            return a > 100 and r < 120 and g > 110 and b > 120 and (b - r) > 60
        rows = []
        for y in range(H):
            c = 0
            for x in range(W):
                if teal(x, y):
                    c += 1
            rows.append(c)
        runs = []
        inr = False
        s = 0
        for y in range(H):
            if rows[y] > 10 and not inr:
                inr = True
                s = y
            elif rows[y] <= 10 and inr:
                inr = False
                runs.append((s, y - 1))
        print('  teal row runs', runs)
        if runs:
            y0, y1 = runs[0]
            cols = []
            for x in range(W):
                c = 0
                for y in range(y0, y1 + 1):
                    if teal(x, y):
                        c += 1
                cols.append(c)
            cr = []
            inr = False
            s = 0
            for x in range(W):
                if cols[x] > 1 and not inr:
                    inr = True
                    s = x
                elif cols[x] <= 1 and inr:
                    inr = False
                    if x - 1 - s >= 4:
                        cr.append((s, x - 1))
            print('  teal col runs row0', cr)
