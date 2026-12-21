import struct

d = open('/home/pda/Downloads/冥刻学園受胎偏/srp.pac', 'rb').read()
cnt, nl, off = struct.unpack('<HBI', d[:7])
for i in range(cnt):
    e = d[7 + i * 28:7 + (i + 1) * 28]
    nm = e[:16].split(b'\0')[0].decode()
    o, z, s = struct.unpack('<III', e[16:28])
    if off + o + s >= len(d) - 40000:
        print(nm, hex(off + o), s)
