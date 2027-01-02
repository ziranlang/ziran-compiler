"""Differential tests for Voyager's HTML scanner and packed memory operations."""
import os
from pathlib import Path
import subprocess


SCANNER = """html_scan_byte:
mov rax, rsi
movzx r9d, cl
imul r9d, 0x01010101
movd xmm1, r9d
pshufd xmm1, xmm1, 0
cmp rdx, 16
jb .scalar
lea r8, [rdx - 16]
.vec_loop:
cmp rax, r8
ja .scalar
movdqu xmm0, [rdi + rax]
pcmpeqb xmm0, xmm1
pmovmskb r9d, xmm0
test r9d, r9d
jnz .found
add rax, 16
jmp .vec_loop
.found:
bsf r9d, r9d
add rax, r9
ret
.scalar:
cmp rax, rdx
jae .done
cmp byte [rdi + rax], cl
je .done
inc rax
jmp .scalar
.done:
ret
"""


def check_packed(writer, work):
    root = Path(__file__).resolve().parents[3]
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    asm, obj, native = (work / ('scan.' + ext) for ext in ('asm', 'o', 'exe'))

    def compare(body, rows, extra=''):
        source = f'''global main
main: mov r10,rsp
and rsp,-16
sub rsp,64
xor eax,eax
xor edi,edi
mov rsi,rsp
mov edx,64
syscall
{body}
mov eax,1
mov edi,1
mov rsi,rsp
mov edx,64
syscall
mov rsp,r10
xor eax,eax
ret
{extra}'''
        asm.write_text(source)
        subprocess.run(['nasm', '-felf64', asm, '-o', obj], check=True, timeout=10)
        subprocess.run([env.get('CC', 'cc'), '-Wl,-z,noexecstack', obj, '-o', native], check=True, timeout=10)
        images = []
        for mode in ('2', '6'):
            image = work / f'scan-{mode}.zx'
            subprocess.run([writer, '1', image, mode], cwd=root, input=source.encode(),
                           env=env, check=True, timeout=10)
            subprocess.run(['spec/zx-spec/build/zx01-check', image], cwd=root,
                           check=True, stdout=subprocess.PIPE, timeout=10)
            images.append(image)
        for row in rows:
            assert len(row) == 64
            expected = subprocess.run([native], input=row, stdout=subprocess.PIPE,
                                      check=True, timeout=5).stdout
            assert len(expected) == 64
            if extra == SCANNER:
                index = row[3:3+row[0]].find(row[2:3], row[1])
                assert expected[0] == (row[0] if index < 0 else index)
            for image in images:
                actual = subprocess.run(['build/ziran-run', image], cwd=root, input=row,
                                        stdout=subprocess.PIPE, check=True, timeout=5).stdout
                assert actual == expected, (body, image, row, expected, actual)

    rows = []
    for length in (0, 1, 15, 16, 17, 32, 61):
        for pos in range(length + 1):
            data = bytearray([length, 0, 60] + [61] * 61)
            if pos < length:
                data[pos+3] = 60
            rows.append(data)
    for start in (1, 3, 15, 16, 31, 45, 46, 61):
        rows.append(bytes([61, start, 255, 255] + [0] * 59 + [255]))
    compare('''movzx edx,byte [rsp]
movzx esi,byte [rsp+1]
movzx ecx,byte [rsp+2]
lea rdi,[rsp+3]
call html_scan_byte
mov [rsp],al''', rows, SCANNER)
    patterns = [bytes((i * x + 128) & 255 for i in range(64)) for x in (0, 1, 17, 127, 128, 255)]
    patterns += [bytes(1 << j if i == j else 0 for i in range(64)) for j in range(8)]
    compare('''lea r8,[rsp+24]
mov r9d,2
movdqu xmm15,[r8+r9*4-32]
movdqu xmm7,[r8+r9*4-16]
movdqu [r8+r9*4+16],xmm15
movdqu [r8+r9*4],xmm7''', patterns)
    compare('''movdqu xmm0,[rsp+1]
pshufd xmm0,xmm0,27
movups [rsp+33],xmm0
pshufd xmm1,[rsp],78
pcmpeqb xmm1,[rsp+16]
movdqu [rsp+16],xmm1
pmovmskb eax,xmm0
mov [rsp+52],eax
bsr ecx,eax
setz [rsp+56]
jz .skip
mov [rsp+57],ecx
.skip:
bsf ax,[rsp]
setz [rsp+61]
jnz .store
xor eax,eax
.store:
mov [rsp+62],ax''', patterns)
    from asm_rotate import check_rotates
    check_rotates(compare)
    from asm_carry import check_bit_strings, check_carry, check_products
    check_carry(compare)
    check_products(compare)
    check_bit_strings(compare)
    from asm_lanes import check_lanes
    check_lanes(compare)
    from asm_crypto import check_crypto
    check_crypto(compare)
    from asm_ymm import check_ymm
    check_ymm(compare)
    for mode in ('2', '6'):
        for body in ('movdqu xmm0,[rsp-15]', 'movdqu [rsp-15],xmm0',
                     'movdqu [rel bytes],xmm0', 'movups xmm0,[rel bytes+1]',
                     'movdqa xmm0,[rsp-17]', 'movaps [rsp-17],xmm0',
                     'pshufd xmm1,[rsp-17],0', 'vmovups ymm1,[rsp-17]',
                     'vmovups [rsp-17],ymm1', 'vaddps ymm0,ymm0,[rsp-17]'):
            source = f'global main\nmain: {body}\nxor eax,eax\nret\nsection .rodata\nbytes: times 16 db 0\n'
            image = work / 'scan-fault.zx'
            subprocess.run([writer, '1', image, mode], cwd=root, env=env, input=source.encode(),
                           check=True, timeout=10)
            trap = subprocess.run(['build/ziran-run', image], cwd=root, capture_output=True, timeout=5)
            assert trap.returncode == 1 and b'memory access out of range' in trap.stderr, (body, trap)
    print(len(rows), 'HTML scans,', 2 * len(patterns), 'packed cases and 10 traps passed both layouts')
