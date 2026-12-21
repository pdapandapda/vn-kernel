from PIL import Image


def scan(path):
    im = Image.open(path).convert('RGB').resize((1280, 720), Image.LANCZOS)
    px = im.load()
    counts = []
    for y in range(520, 650):
        c = 0
        for x in range(220, 1100):
            r, g, b = px[x, y]
            if r > 185 and g > 185 and b > 185:
                c += 1
        counts.append((y, c))
    runs = []
    inr = False
    s = 0
    for y, c in counts:
        if c > 5 and not inr:
            inr = True
            s = y
        elif c <= 5 and inr:
            inr = False
            runs.append((s, y - 1))
    if inr:
        runs.append((s, 649))
    print(path, 'bright row runs', runs)


scan('/tmp/lutris_frames/full_55.jpg')
scan('/tmp/align_700.png')
