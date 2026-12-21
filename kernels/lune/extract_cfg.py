import struct

d = open('/home/pda/Downloads/冥刻学園受胎偏/srp.pac', 'rb').read()
start = d.find(b'\x0c\x00[GAMESYSTEM]')
# find a bit before (comments token) by scanning backwards to plausible token boundary is hard; start at GAMESYSTEM
p = start
out = []
while p + 2 <= len(d):
    ln = struct.unpack_from('<H', d, p)[0]
    if ln <= 0 or p + 2 + ln > len(d):
        out.append('<<BAD at %x len=%d>>' % (p, ln))
        break
    b = d[p + 2:p + 2 + ln]
    try:
        s = b.decode('cp932')
    except Exception:
        s = repr(b)
    out.append(s)
    p += 2 + ln
open('/tmp/srp_ui_cfg.txt', 'w', encoding='utf-8').write('\n'.join(out))
print('tokens', len(out), 'ended at', hex(p), 'file', hex(len(d)))
print('\n'.join(out[:12]))
