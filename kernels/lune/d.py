import sys
sys.path.insert(0, '.')
from pe_util import *

pe, data = load()
start = int(sys.argv[1], 16)
size = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x200
count = int(sys.argv[3]) if len(sys.argv) > 3 else 120
print(dis(pe, data, start, size, count))
