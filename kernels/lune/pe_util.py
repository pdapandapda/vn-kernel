import pefile, struct
from capstone import *
GAME_DIR="/home/pda/Downloads/冥刻学園受胎偏/"
ORIG=GAME_DIR+"冥刻学園受胎偏.exe"
CHS=GAME_DIR+"冥刻学園受胎偏_chs_gpt3.5.exe"
IMG=0x400000
def load(fn=ORIG):
    pe=pefile.PE(fn); data=open(fn,'rb').read()
    return pe,data
def off2va(pe,off):
    for s in pe.sections:
        if s.PointerToRawData<=off<s.PointerToRawData+s.SizeOfRawData:
            return IMG+s.VirtualAddress+(off-s.PointerToRawData)
    return None
def va2off(pe,va):
    rva=va-IMG
    for s in pe.sections:
        if s.VirtualAddress<=rva<s.VirtualAddress+max(s.Misc_VirtualSize,s.SizeOfRawData):
            return s.PointerToRawData+(rva-s.VirtualAddress)
    return None
def rd(data,pe,va,n): 
    o=va2off(pe,va); return data[o:o+n]
def cstr(data,pe,va):
    o=va2off(pe,va); e=data.find(b'\0',o); return data[o:e]
def dis(pe,data,va,n,count=40):
    md=Cs(CS_ARCH_X86,CS_MODE_32); md.detail=False
    o=va2off(pe,va); code=data[o:o+n]
    out=[]
    for i in md.disasm(code,va):
        out.append(f"{i.address:08x}  {i.bytes.hex():24s} {i.mnemonic} {i.op_str}")
        if len(out)>=count: break
    return "\n".join(out)
