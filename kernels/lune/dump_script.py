import sys; sys.path.insert(0,'.')
from srp import *
d,ents,order=load_pac(GAME_DIR+'srp.pac')
def dump(nm,lim=400):
    o,s=ents[nm]; b=d[o:o+s]
    print('=====',nm,'size',s)
    tk=tokens(b)
    print('tokens',len(tk))
    for i,(p,ln,g,op,data) in enumerate(tk[:lim]):
        raw=sw(data)
        try: t=raw.decode('cp932')
        except: t=''
        if t and all(ch.isprintable() or ch in '\r\n\t' for ch in t):
            show=repr(t[:150])
        else:
            show=raw[:40].hex(' ')+' | '+repr(t[:60] if t else '')
        print(f'{i:4d} {g:02x}/{op:04x} L{ln:3d} {show}')
for nm in sys.argv[1:]:
    dump(nm)
