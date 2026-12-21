from PIL import Image


def box(path, y0, y1):
    im = Image.open(path).convert('RGB').resize((1280, 720), Image.LANCZOS)
    px = im.load()
    xs = []
    ys = []
    for y in range(y0, y1):
        for x in range(150, 1150):
            r, g, b = px[x, y]
            if r > 180 and g > 180 and b > 180:
                xs.append(x)
                ys.append(y)
    print(path, 'x', min(xs), max(xs), 'y', min(ys), max(ys))


box('/tmp/lutris_frames/full_55.jpg', 575, 640)
box('/tmp/lutris_frames/full_68.jpg', 610, 640)
box('/tmp/cfg_dlg2.png', 600, 640)
