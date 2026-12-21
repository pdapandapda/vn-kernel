import struct
GAME_DIR="/home/pda/Downloads/冥刻学園受胎偏/"
def sw(b): return bytes(((x&15)<<4)|(x>>4) for x in b)
def load_pac(fn):
    d=open(fn,'rb').read()
    cnt,nl,off=struct.unpack('<HBI',d[:7])
    ents={}; order=[]
    for i in range(cnt):
        e=d[7+i*28:7+(i+1)*28]
        nm=e[:16].split(b'\0')[0].decode()
        o,z,s=struct.unpack('<III',e[16:28])
        ents[nm]=(off+o,s); order.append(nm)
    return d,ents,order
def tokens(b):
    p=4; out=[]
    while p+2<=len(b):
        ln=struct.unpack_from('<H',b,p)[0]
        if ln<4 or p+2+ln>len(b): break
        body=b[p+2:p+2+ln]; g,op=struct.unpack_from('<HH',body,0)
        out.append((p,ln,g,op,body[4:]))
        p+=2+ln
    return out
def txt(data,errors='replace'):
    return sw(data).decode('cp932',errors)
