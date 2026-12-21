from PIL import Image

for f in ['/tmp/grp_C07a_00_0_0_0_00.png', '/tmp/grp_C07a_00_0_0_0_110.png']:
    im = Image.open(f).convert('RGBA')
    a = im.getchannel('A')
    h = a.histogram()
    print(f, im.size)
    print(' alpha0', h[0], 'alpha255', h[255], 'extrema', im.getextrema())
    print(' corner px', im.getpixel((0, 0)), im.getpixel((im.width // 2, im.height // 2)))
