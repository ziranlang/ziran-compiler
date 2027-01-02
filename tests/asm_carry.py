"""Exercise signed and unsigned predicates on carry and borrow boundaries."""


def check_carry(compare):
    flags = ('o', 'no', 'c', 'nc', 'z', 'nz', 'be', 'a', 's', 'ns', 'p', 'np', 'l', 'ge', 'le', 'g')
    save = '\n'.join(f'set{cc} [rsp+{32+i}]' for i, cc in enumerate(flags))
    count = 0
    for width, reg, rhs in [(8, 'al', 'cl'), (16, 'ax', 'cx'), (32, 'eax', 'ecx'), (64, 'rax', 'rcx')]:
        sign = 1 << (width-1)
        rows = []
        for x, y in [(0, 0), (0, -1), (-1, 0), (-1, -1), (sign-1, 0), (sign, 1),
                     (sign, sign), (sign-1, sign-1), (sign, sign-1), (1, 2), (2, 1)]:
            for cf in (0, 1):
                rows.append((x % 2**64).to_bytes(8, 'little') + (y % 2**64).to_bytes(8, 'little') + bytes([cf]) + bytes(47))
        for op in ('adc', 'sbb'):
            compare(f'''mov rax,[rsp]
mov rcx,[rsp+8]
cmp byte [rsp+16],1
cmc
{op} {reg},{rhs}
mov [rsp+24],rax
{save}''', rows)
            count += len(rows)
    compare('''jmp .live
test eax,eax
.live:
mov rax,[rsp]
bts rax,63
setc [rsp+17]
adc [rsp+8],rax
sbb rax,[rsp+8]
mov [rsp+24],rax
btr eax,31
setnc [rsp+18]
btc ax,1
setc [rsp+19]
mov [rsp+48],rax
cmp eax,0
cmc
setbe [rsp+20]
seta [rsp+21]''', rows)
    print(count+len(rows), 'native carry, borrow and bit updates passed both layouts')


def check_products(compare):
    import random
    import struct
    rng = random.Random(712)
    count = 0
    for width, rhs, size in [(8, 'ah', 'byte'), (16, 'dx', 'word'),
                             (32, 'edx', 'dword'), (64, 'rdx', 'qword')]:
        sign = 1 << (width - 1)
        edges = [0, 1, sign-1, sign, sign+1, 2*sign-1]
        rows = [struct.pack('<QQ', x, y) + bytes(48) for x in edges for y in edges]
        rows += [rng.randbytes(64) for _ in range(12)]
        for op in ('mul', 'imul'):
            for operand in (rhs, f'{size} [rsp+8]'):
                compare(f'''mov rax,[rsp]
mov rdx,[rsp+8]
{op} {operand}
mov [rsp+16],rax
mov [rsp+24],rdx
setc [rsp+32]
setnc [rsp+33]
seto [rsp+34]
setno [rsp+35]''', rows)
                count += len(rows)
    print(count, 'native full-width products passed both layouts')


def check_bit_strings(compare):
    import struct
    for width, reg, size in [(16, 'cx', 'word'), (32, 'ecx', 'dword'), (64, 'rcx', 'qword')]:
        rows = [struct.pack('<q', i) + bytes((j * 87 + i) % 256 for j in range(56))
                for i in (-129, -128, -width, -1, 0, 1, width-1, width, 127, 128)]
        compare(f'''mov rcx,[rsp]
bt {size} [rsp+32],{reg}
setc [rsp]
bts {size} [rsp+32],{reg}
setnc [rsp+1]
btc {size} [rsp+32],{reg}
setc [rsp+2]
btr {size} [rsp+32],{reg}
setc [rsp+3]
bts {size} [rsp+32],{width-1}
setc [rsp+4]''', rows)
    print('30 native memory bit strings passed both layouts')
