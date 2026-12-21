import sys, struct
sys.path.insert(0,'.')
from srp import *

def parse_toks(b):
    p=0; out=[]
    while p+2<=len(b):
        ln=struct.unpack_from('<H',b,p)[0]; p+=2
        if ln==0 or p+ln>len(b): break
        out.append(b[p:p+ln]); p+=ln
    return out

if __name__=='__main__':
    d,ents,order=load_pac(GAME_DIR+'srp.pac')
    for nm in sys.argv[1:]:
        o,s=ents[nm]; b=d[o:o+s]
        toks=parse_toks(b)
        print('=====',nm,'size',s,'tokens',len(toks))
        for i,t in enumerate(toks):
            try: s1=t.decode('utf-8')
            except Exception:
                try: s1=t.decode('cp932')
                except Exception: s1=repr(t[:60])
            print(f'{i:5d} {s1[:200]}')
