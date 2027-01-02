"""Compare standard XMM instruction results with the hardware implementation."""
from pathlib import Path
import random


def check_crypto(compare):
    # Only the independent NASM reference needs the hardware extensions.
    with Path('/proc/cpuinfo').open() as cpu:
        flags = next((line.split() for line in cpu if line.startswith('flags')), [])
    if not {'aes', 'pclmulqdq'}.issubset(flags):
        print('Native AES and PCLMULQDQ comparisons skipped on this CPU')
        return
    rng = random.Random(825)
    rows = [bytes(range(i, i+16)) + rng.randbytes(16) + bytes(32)
            for i in range(0, 256, 16)]
    rows += [bytes(64), bytes([255])*64] + [rng.randbytes(64) for _ in range(6)]
    compare('''movdqa xmm0,[rsp]
aesenc xmm0,[rsp+16]
movdqa [rsp+32],xmm0
movdqa xmm1,[rsp]
aesenclast xmm1,xmm1
movdqa [rsp+48],xmm1''', rows)
    compare('''movdqa xmm0,[rsp]
aeskeygenassist xmm0,xmm0,1
movdqa [rsp+32],xmm0
aeskeygenassist xmm1,[rsp+16],255
movdqa [rsp+48],xmm1''', rows)
    for control in (0, 1, 16, 17):
        compare(f'''movdqa xmm0,[rsp]
pclmulqdq xmm0,[rsp+16],{control}
movdqa [rsp+32],xmm0
movdqa xmm1,[rsp]
pclmulqdq xmm1,xmm1,{control | 238}
movdqa [rsp+48],xmm1''', rows)
    print(6*len(rows), 'native AES and carryless products passed both layouts')
