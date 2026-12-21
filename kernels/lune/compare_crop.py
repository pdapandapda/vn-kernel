from PIL import Image

real = Image.open('/tmp/lutris_frames/full_55.jpg').convert('RGB').resize((1280, 720), Image.LANCZOS)
ours = Image.open('/tmp/align_700.png').convert('RGB')
a = real.crop((150, 520, 1150, 720))
b = ours.crop((150, 520, 1150, 720))
out = Image.new('RGB', (1000, 400))
out.paste(a, (0, 0))
out.paste(b, (0, 200))
out.save('/tmp/cmp_text.png')
print('ok')
