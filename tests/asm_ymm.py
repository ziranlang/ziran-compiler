"""Compare the WebGPU vector operations with native AVX2 and FMA."""
from pathlib import Path
import random
import struct


def check_ymm(compare):
    with Path('/proc/cpuinfo').open() as cpu:
        flags = next((line.split() for line in cpu if line.startswith('flags')), [])
    if not {'avx2', 'fma'}.issubset(flags):
        print('Native AVX2 and FMA comparisons skipped on this CPU')
        return
    rng = random.Random(826)
    rows = [struct.pack('<16f', *values) for values in (
        [0., -0., .5, -.5, 1.5, -2.5, 2**30, -2**31] + [1., -1., 2., -.5, .25, -3., 7., 2.],
        [2**-149, -2**-149, 2**-126, -2**-126, 2**127, -2**127, 2**24, -2**24] + [1.5]*8,
        [1+2**-12, 1+2**-12, 1+2**-23, 1-2**-23, 7., -7., 0., -0.] +
        [2**-100, -2**-100, -1., -1., 1., -1., 0., -0.],
    )]
    rows += [struct.pack('<16f', *(rng.uniform(-10000, 10000) for _ in range(16))) for _ in range(10)]
    bodies = ['''vmovups ymm0,[rsp]
vaddps ymm1,ymm0,[rsp+32]
vsubps ymm2,ymm1,ymm0
vmulps ymm3,ymm2,ymm0
vdivps ymm2,ymm3,ymm2
vmovups [rsp],ymm1
vmovups [rsp+32],ymm2''',
              '''vmovups ymm0,[rsp]
vminps ymm1,ymm0,[rsp+32]
vmaxps ymm0,ymm0,[rsp+32]
vmovups [rsp],ymm1
vmovups [rsp+32],ymm0''',
              '''vmovups ymm0,[rsp]
vroundps ymm1,ymm0,0
vroundps ymm0,ymm0,1
vmovups [rsp],ymm0
vmovups [rsp+32],ymm1''',
              '''vmovups ymm0,[rsp]
vcvttps2dq ymm1,ymm0
vcvtdq2ps ymm2,ymm1
vmovups [rsp],ymm1
vmovups [rsp+32],ymm2''',
              '''vmovups ymm0,[rsp]
vmovups ymm1,[rsp+32]
vfmadd213ps ymm0,ymm0,[rsp+32]
vmovups ymm2,[rsp]
vfmadd231ps ymm1,ymm2,ymm2
vmovups [rsp],ymm0
vmovups [rsp+32],ymm1''',
              '''vmovdqu ymm0,[rsp]
vpsrld ymm2,ymm0,23
vpsubd ymm2,ymm2,[rsp+32]
vpaddd ymm3,ymm2,[rsp]
vpslld ymm3,ymm3,23
vmovdqu [rsp],ymm2
vmovdqu [rsp+32],ymm3''',
              '''vmovups ymm0,[rsp]
vandps ymm1,ymm0,[rsp+32]
vorps ymm2,ymm0,[rsp+32]
vxorps ymm3,ymm1,ymm2
pxor xmm3,xmm3
vpand ymm0,ymm0,ymm2
vpor ymm0,ymm0,ymm1
vmovups [rsp],ymm3
vmovups [rsp+32],ymm0''']
    for body in bodies:
        compare(body, rows)
    print(len(rows)*len(bodies), 'native YMM cases passed both layouts')
