"""Verify packed floating-point and widening operations byte-for-byte."""
import math
import struct


def check_lanes(compare):
    rows = [struct.pack('<8f', *values) + bytes(32) for values in (
        (0, -0., 1.5, -2.5, -0., 0, -1, 2),
        (32767.5, -32768.5, 65536, -65536, 0.5, -0.5, 1.5, -1.5),
        (math.nan, -math.inf, math.inf, 2**31, 2**30, -2**31, 42, math.nan),
        (0.1, 0.25, 0.75, 0.9, 0.5, 0.5, 0.5, 0.5),
    )]
    compare('''movaps xmm0,[rsp]
movaps xmm1,[rsp+16]
cmpltps xmm0,xmm1
movmskps eax,xmm0
mov [rsp+32],eax
andnps xmm0,xmm1
movups [rsp+48],xmm0
minps xmm1,[rsp]
maxps xmm1,[rsp+16]
movups [rsp],xmm1''', rows)
    compare('''cvtps2dq xmm0,[rsp]
cvttps2dq xmm1,[rsp+16]
packssdw xmm0,xmm1
movaps [rsp+32],xmm0
cvtdq2ps xmm1,xmm1
movaps [rsp+48],xmm1''', rows)
    compare('''movaps xmm0,[rsp]
movaps xmm1,[rsp+16]
shufps xmm0,xmm1,27
movaps [rsp+32],xmm0
shufps xmm0,xmm0,0
movaps [rsp+48],xmm0''', rows)
    compare('''movaps xmm0,[rsp]
mulps xmm0,[rsp+16]
addps xmm0,[rsp]
subps xmm0,[rsp+16]
divps xmm0,[rsp+16]
movaps [rsp+32],xmm0
cvtps2dq xmm0,xmm0
packssdw xmm0,xmm0
movaps [rsp+48],xmm0''', rows[1::2])
    patterns = [bytes(range(64)), bytes(reversed(range(64))), bytes([0, 255])*32]
    for op in ('punpcklbw', 'punpcklwd', 'punpckldq', 'punpcklqdq'):
        compare(f'''movdqa xmm0,[rsp]
{op} xmm0,[rsp+16]
movdqa [rsp+32],xmm0
{op} xmm0,xmm0
movdqa [rsp+48],xmm0''', patterns)
    print('26 native packed arithmetic and lane cases passed both layouts')
    patterns += [struct.pack('<16H', 32767, 32768, 65535, 0, 1, 255, 256, 32768,
                             1, 65535, 1, 65535, 32767, 256, 255, 32768) + bytes(32),
                 bytes((i * 91 + 173) % 256 for i in range(64))]
    for op in ('paddw', 'psubw', 'paddd', 'psubd', 'paddsw', 'pmullw', 'pmulhuw',
               'packuswb', 'pshufb', 'pshuflw', 'pshufhw'):
        imm = ',27' if op in ('pshuflw', 'pshufhw') else ''
        compare(f'''movdqa xmm0,[rsp]
{op} xmm0,[rsp+16]{imm}
movdqa [rsp+32],xmm0
{op} xmm0,xmm0{imm}
movdqa [rsp+48],xmm0''', patterns)
    for op, width in (('psrlw', 16), ('psraw', 16), ('pslld', 32), ('psrld', 32),
                      ('psllq', 64), ('psrlq', 64), ('pslldq', 16), ('psrldq', 16)):
        for first, second in ((0, 1), (width - 1, width), (6, 255)):
            compare(f'''movdqa xmm0,[rsp]
movdqa xmm1,[rsp+16]
{op} xmm0,{first}
{op} xmm1,{second}
movdqa [rsp+32],xmm0
movdqa [rsp+48],xmm1''', patterns)
    print('175 native packed integer cases passed both layouts')
