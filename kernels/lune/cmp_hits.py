import sys
sys.path.insert(0, '.')
from pe_util import *
from capstone import *

pe, data = load()
md = Cs(CS_ARCH_X86, CS_MODE_32)
text = data[va2off(pe, 0x401000):va2off(pe, 0x401000) + 0xbc000]
hits = []
for ins in md.disasm(text, 0x401000):
    if ins.mnemonic in ('cmp', 'or', 'and', 'test', 'mov') and ('0x101' in ins.op_str or '0x102' in ins.op_str):
        hits.append((ins.address, ins.mnemonic, ins.op_str))
print(len(hits))
for h in hits[:60]:
    print(hex(h[0]), h[1], h[2])
