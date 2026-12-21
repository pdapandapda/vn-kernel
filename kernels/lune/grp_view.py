from PIL import Image
import grp_decode as G

W, H, ch = G.unpack('sys_message_base_01')
img = Image.new('RGBA', (W, H))
px = img.load()
for y in range(H):
    for x in range(W):
        i = y * W + x
        r, g, b, a = ch[1][i], ch[2][i], ch[3][i], ch[0][i]
        px[x, H - 1 - y] = (r, g, b, a)
img.save('/tmp/grp_v.png')
print('ok')
