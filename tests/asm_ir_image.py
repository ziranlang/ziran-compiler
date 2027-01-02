"""Compare native GNU/NASM programs with direct and mixed-producer ZX images."""
from pathlib import Path
import os
import runpy
import sys
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get('CC', 'cc')


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, timeout=90, **kwargs)


with tempfile.TemporaryDirectory(prefix='asm-ir-') as temp:
    work = Path(temp)
    run(CC, '-std=c99', '-O2', 'src/compiler/tests/asm_calls.c', '-o', work / 'calls')
    run(work / 'calls')
    writer = work / 'writer'
    run(CC, '-std=gnu11', '-O2', '-Isrc', 'src/compiler/tests/asm_ir_image.c',
        'src/compiler/codegen/zx01.c', 'modules/asm/ziran_asm.c',
        'modules/elf/ziran_elf.c', 'src/zx/context.c', 'build/libzx.a',
        '-lm', '-o', writer)
    from asm_regions import check_regions
    check_regions(run, writer, work)
    from asm_process import check_process
    check_process(writer, work)
    from asm_xmm import check_xmm
    check_xmm(writer, work)
    from asm_packed import check_packed
    check_packed(writer, work)
    from asm_targets import check_targets
    check_targets(writer, work)
    from asm_x87 import check_x87
    check_x87(writer, work)
    # Hold the set of operations fixed while varying register pairs and literals.
    # The unoptimized IR value count must stay fixed for the compact layout.
    program, image = work / 'rows.asm', work / 'rows.zx'
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    measurements = []
    for count in (32, 1024):
        lines = ['global main', 'main: push 1', 'pop rax', 'mov ecx,2']
        x, y = 1, 2
        for i in range(count):
            lines += [f'add eax,{i+2}', 'xor ecx,eax', f'add ecx,{i+3}', 'xor eax,ecx']
            x += i+2
            y = (y ^ x) + i+3
            x ^= y
        program.write_text('\n'.join(lines + ['ret', '']))
        for layout in ('8', '12'):
            result = run(writer, '1', image, layout, program, capture_output=True, env=env)
            assert int(result.stdout) == x
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
            measurements.append((int(result.stderr), image.stat().st_size))
    assert measurements[1][0] == measurements[3][0], measurements
    assert measurements[3][1] < measurements[2][1], measurements
    print('32 and 1024 groups, plain then compact (IR values, image bytes)', measurements, flush=True)
    # Every return site shares one bounds check and indexed continuation load.
    calls = []
    for count in (4, 256):
        program.write_text('global main\nmain: xor eax,eax\n' + 'call tick\n'*count +
                           'ret\ntick: add eax,1\nret\n')
        result = run(writer, '1', image, '12', program, capture_output=True)
        assert int(result.stdout) == count
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        calls.append(int(result.stderr))
    assert calls[0] == calls[1], calls
    offsets = []
    for count in (2, 258):
        program.write_text('global main\nmain: xor eax,eax\n' + ''.join(
            f'lea rax,[rax-{i}]\nlea rax,[rax+{i}]\n' for i in range(1, count+1)) +
            'lea rax,[rax-32768]\nlea rax,[rax+32768]\nlea rax,[rax+32767]\n'
            'lea rax,[rax-32769]\nadd rax,44\nret\n')
        result = run(writer, '1', image, '12', program, capture_output=True)
        assert int(result.stdout) == 42
        offsets.append(int(result.stderr))
    assert offsets[0] == offsets[1], offsets
    # Distinct destination, base and scaled-index bindings share one body,
    # including the case where the destination overwrites the base.
    indexed = []
    for count in (1, 8):
        program.write_text('global main\nmain: sub rsp,32\n' + ''.join(
            f'mov r{i},rsp\nxor ecx,ecx\nmov eax,42\nmov [r{i}+rcx*4+8],eax\n'
            f'mov r{i}d,[r{i}+rcx*4+8]\nmov eax,r{i}d\n' for i in range(8, 8 + count)) +
            'add rsp,32\nret\n')
        result = run(writer, '1', image, '12', program, capture_output=True)
        assert int(result.stdout) == 42
        indexed.append(int(result.stderr))
    assert indexed[0] == indexed[1], indexed
    # Static guest addresses share code even across odd-sized sections.
    fixed = []
    for count in (2, 258):
        program.write_text('global main\nmain: mov eax,41\n' + ''.join(
            f'mov [rel data+{i*4}],eax\nmov eax,[rel data+{i*4}]\n' for i in range(count)) +
            'add eax,[rel one]\nret\nsection .rodata\npad: db 3\nsection .data\n'
            f'data: times {count} dd 0\none: dd 1\n')
        result = run(writer, '1', image, '12', program, capture_output=True)
        assert int(result.stdout) == 42
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        fixed.append(int(result.stderr))
    assert fixed[0] == fixed[1], fixed
    print('2 and 258 pairs of fixed data accesses, compact IR values', fixed, flush=True)
    sites = []
    for count in (2, 258):
        program.write_text('global main\nmain: mov edi,67\n' +
                           'mov eax,3\nsyscall\n' * count + 'mov eax,ecx\nret\n')
        result = run(writer, '1', image, '12', program, capture_output=True)
        assert int(result.stdout) == 0x80000005 + 7 * count, result
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        sites.append(int(result.stderr))
    assert sites[0] == sites[1], sites
    print('2 and 258 syscall sites, compact IR values', sites, flush=True)
    # Vary the opcode because register numbers share a template. The entry jump, MOV and RET
    # add three shapes. Exercise zero, one and several extended leaves.
    shifts = [f'{op} r8,{shift}\n' for op in ('shl', 'shr', 'sar', 'rol', 'ror')
              for shift in range(1, 64)]
    for count in (252, 253, 254, 315):
        program.write_text('global main\nmain: mov eax,42\n' + ''.join(shifts[:count]) + 'ret\n')
        result = run(writer, '1', image, '4', program, stdout=subprocess.PIPE)
        assert int(result.stdout) == 42
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
    cases = [(42, (
        '.text\n.globl main\nmain: movl $41,%eax\naddl $3,%eax\nsubl $2,%eax\nret\n',
        'global main\nmain: mov eax,41\nadd eax,3\nsub eax,2\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $6,%ecx\nxorl %eax,%eax\n.Lloop: addl $7,%eax\nsubl $1,%ecx\njne .Lloop\nret\n',
        'global main\nmain: mov ecx,6\nxor eax,eax\n.loop: add eax,7\nsub ecx,1\njne .loop\nret\n',
    ))]
    # Taken ADD/JZ must write back AL while preserving AH. INC/JNC reads old carry.
    cases.append((42, (
        '.text\n.globl main\nmain: movl $11007,%eax\naddb $1,%al\njz .Lyes\n.Lbad: xorl %eax,%eax\nret\n.Lyes: testb %al,%al\njnz .Lbad\nshrl $8,%eax\ncmpl $43,%eax\nincl %eax\njnc .Lbad\ndecl %eax\nret\n',
        'global main\nmain: mov eax,11007\nadd al,1\njz .yes\n.bad: xor eax,eax\nret\n.yes: test al,al\njnz .bad\nshr eax,8\ncmp eax,43\ninc eax\njnc .bad\ndec eax\nret\n',
    )))
    # The first branches share compare templates with distinct targets. The
    # final pair must keep carry live on the taken edge and at the join.
    cases.append((42, (
        '.text\n.globl main\nmain: movl $42,%eax\ncmpl $40,%eax\nje .Lbad\ncmpl $42,%eax\nje .Lgood\n.Lbad: xorl %eax,%eax\nret\n.Lgood: cmpl $43,%eax\njb .Lcheck\ntestl %eax,%eax\n.Lcheck: jnc .Lbad\nret\n',
        'global main\nmain: mov eax,42\ncmp eax,40\nje .bad\ncmp eax,42\nje .good\n.bad: xor eax,eax\nret\n.good: cmp eax,43\njb .check\ntest eax,eax\n.check: jnc .bad\nret\n',
    )))
    cases.extend([(42, (
        '.text\n.globl main\nmain: movl $10753,%eax\nmovb %al,%ah\naddb $41,%ah\nmovb %ah,%al\nmovb $0,%ah\nret\n',
        'global main\nmain: mov eax,10753\nmov ah,al\nadd ah,41\nmov al,ah\nmov ah,0\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $65535,%eax\naddw $1,%ax\njnc .Ldone\nmovb $127,%ah\naddb $1,%ah\njno .Ldone\nmovw $42,%ax\n.Ldone: ret\n',
        'global main\nmain: mov eax,65535\nadd ax,1\njnc .done\nmov ah,127\nadd ah,1\njno .done\nmov ax,42\n.done: ret\n',
    ))])
    cases.extend([(42, (
        '.text\n.globl main\nmain: movabsq $0x123456789abcdef0,%rax\nmovq %rax,%rcx\nmovw $42,%ax\nmovw $42,%cx\ncmpq %rcx,%rax\njne .Lbad\nmovl %eax,%eax\ncmpq %rcx,%rax\njae .Lbad\nmovl $42,%eax\nret\n.Lbad: movl $1,%eax\nret\n',
        'global main\nmain: mov rax,0x123456789abcdef0\nmov rcx,rax\nmov ax,42\nmov cx,42\ncmp rax,rcx\njne .bad\nmov eax,eax\ncmp rax,rcx\njae .bad\nmov eax,42\nret\n.bad: mov eax,1\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movabsq $0x7fffffffffffffff,%rcx\naddq $1,%rcx\njno .Lbad\nmovq $-1,%rax\naddq $1,%rax\njnc .Lbad\nmovq $6,%rcx\n.Lloop: addq $7,%rax\nsubq $1,%rcx\njne .Lloop\nret\n.Lbad: movl $1,%eax\nret\n',
        'global main\nmain: mov rcx,0x7fffffffffffffff\nadd rcx,1\njno .bad\nmov rax,-1\nadd rax,1\njnc .bad\nmov rcx,6\n.loop: add rax,7\nsub rcx,1\njne .loop\nret\n.bad: mov eax,1\nret\n',
    ))])
    cases.extend([(42, (
        '.text\n.globl main\nmain: pushq $42\npopq %rax\nret\n',
        'global main\nmain: push 42\npop rax\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: subq $16,%rsp\nmovl $42,%eax\nmovl %eax,3(%rsp)\nmovl $1,%ecx\nleaq 1(%rsp,%rcx,2),%rdx\nxorl %eax,%eax\nmovl (%rdx),%eax\naddq $16,%rsp\nret\n',
        'global main\nmain: sub rsp,16\nmov eax,42\nmov [rsp+3],eax\nmov ecx,1\nlea rdx,[rsp+rcx*2+1]\nxor eax,eax\nmov eax,[rdx]\nadd rsp,16\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: pushq %rsp\npopq %rsp\nmovl $10752,%eax\nmovb %ah,-1(%rsp)\nxorl %eax,%eax\nmovb -1(%rsp),%al\nret\n',
        'global main\nmain: push rsp\npop rsp\nmov eax,10752\nmov [rsp-1],ah\nxor eax,eax\nmov al,[rsp-1]\nret\n',
    ))])
    cases.append((42, (
        '.text\n.globl main\nmain: movl $12,%eax\ncall .Louter\ncall .Lplus\nret\n.Louter: pushq %rax\ncall .Lplus\npopq %rcx\naddl %ecx,%eax\nret\n.Lplus: addl $9,%eax\nret\n',
        'global main\nmain: mov eax,12\ncall outer\ncall plus\nret\nouter: push rax\ncall plus\npop rcx\nadd eax,ecx\nret\nplus: add eax,9\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $6,%ecx\nxorl %eax,%eax\ncall .Lrec\nret\n.Lrec: addl $7,%eax\nsubl $1,%ecx\nje .Lstop\ncall .Lrec\n.Lstop: ret\n',
        'global main\nmain: mov ecx,6\nxor eax,eax\ncall recurse\nret\nrecurse: add eax,7\nsub ecx,1\nje done\ncall recurse\ndone: ret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $41,%eax\ncall .Lflag\njne .Lexit\naddl $1,%eax\n.Lexit: ret\n.Lflag: cmpl $41,%eax\nret\n',
        'global main\nmain: mov eax,41\ncall flag\njne done\nadd eax,1\ndone: ret\nflag: cmp eax,41\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: xorl %eax,%eax\n' + 'call .Lone\n' * 42 + 'ret\n.Lone: addl $1,%eax\nret\n',
        'global main\nmain: xor eax,eax\n' + 'call one\n' * 42 + 'ret\none: add eax,1\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movq addr(%rip),%rdx\nmovl (%rdx),%eax\nmovl %eax,buf+4(%rip)\nxorl %eax,%eax\nmovl buf+4(%rip),%eax\nret\n.data\naddr: .quad item\n.section .rodata\nitem: .long 42\n.bss\nbuf: .zero 16\n',
        'global main\nmain: mov rdx,[rel addr]\nmov eax,[rdx]\nmov [rel buf+4],eax\nxor eax,eax\nmov eax,[rel buf+4]\nret\nsection .data\naddr: dq item\nsection .rodata\nitem: dd 42\nsection .bss\nbuf: resb 16\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: leaq item(%rip),%rdx\nxorl %eax,%eax\nmovb 4(%rdx),%al\nret\n.section .rodata\nitem: .byte 255,0,0,216,42\n',
        'global main\nmain: lea rdx,[rel item]\nxor eax,eax\nmov al,[rdx+4]\nret\nsection .rodata\nitem: db 255,0,0,216,42\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $1280,item(%rip)\nsubl $1239,item(%rip)\ncmpl $41,item(%rip)\njne .Lbad\nmovzbl item(%rip),%eax\naddl $1,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n.data\nitem: .long 0\n',
        'global main\nmain: mov dword [rel item],1280\nsub dword [rel item],1239\ncmp dword [rel item],41\njne .bad\nmovzx eax,byte [rel item]\nadd eax,1\nret\n.bad: xor eax,eax\nret\nsection .data\nitem: dd 0\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movb $-2,-1(%rsp)\nmovsbq -1(%rsp),%rcx\nmovl $44,%eax\naddq %rcx,%rax\nmovl %eax,-8(%rsp)\nxorl %eax,%eax\naddl -8(%rsp),%eax\nret\n',
        'global main\nmain: mov byte [rsp-1],-2\nmovsx rcx,byte [rsp-1]\nmov eax,44\nadd rax,rcx\nmov [rsp-8],eax\nxor eax,eax\nadd eax,[rsp-8]\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $65280,%eax\nmovsbl %ah,%ecx\nmovzbl %ah,%eax\naddl %ecx,%eax\nsubl $212,%eax\nret\n',
        'global main\nmain: mov eax,65280\nmovsx ecx,ah\nmovzx eax,ah\nadd eax,ecx\nsub eax,212\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $41,%eax\ncmpl $42,%eax\nincl %eax\njnc .Lbad\nja .Lbad\nmovb $1,-1(%rsp)\ndecb -1(%rsp)\njne .Lbad\njnc .Lbad\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov eax,41\ncmp eax,42\ninc eax\njnc .bad\nja .bad\nmov byte [rsp-1],1\ndec byte [rsp-1]\njne .bad\njnc .bad\nret\n.bad: xor eax,eax\nret\n',
    )))
    cases.append((42, (
        '.text\n.globl main\nmain: xorl %eax,%eax\nmovb $127,%cl\nincb %cl\njno .Ldone\njbe .Ldone\ndecb %cl\njnc .Lok\n.Ldone: ret\n.Lok: movl $42,%eax\nret\n',
        'global main\nmain: xor eax,eax\nmov cl,127\ninc cl\njno .done\njbe .done\ndec cl\njnc .ok\n.done: ret\n.ok: mov eax,42\nret\n',
    )))
    cases.extend([(42, (
        '.text\n.globl main\nmain: movq $21,%rax\nshlq $65,%rax\nmovl $32,%ecx\ncmpl $33,%ecx\nshrl %cl,%eax\njnc .Lbad\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov rax,21\nshl rax,65\nmov ecx,32\ncmp ecx,33\nshr eax,cl\njnc .bad\nret\n.bad: xor eax,eax\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movw $-84,-2(%rsp)\nsarw $1,-2(%rsp)\nmovzwl -2(%rsp),%eax\naddw $84,%ax\nret\n',
        'global main\nmain: mov word [rsp-2],-84\nsar word [rsp-2],1\nmovzx eax,word [rsp-2]\nadd ax,84\nret\n',
    ))])
    cases.append((42, (
        '.text\n.globl main\nmain: movl $42,%eax\nmovl $33,%ecx\nbtl %ecx,%eax\njnc .Lbad\nbtl $2,%eax\njc .Lbad\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov eax,42\nmov ecx,33\nbt eax,ecx\njnc .bad\nbt eax,2\njc .bad\nret\n.bad: xor eax,eax\nret\n',
    )))
    cases.extend([(42, (
        '.text\n.globl main\nmain: movl $10753,%eax\nxchgb %al,%ah\nmovzbl %al,%eax\nret\n',
        'global main\nmain: mov eax,10753\nxchg al,ah\nmovzx eax,al\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: pushq $42\nmovq %rsp,%rax\nxchgq %rax,(%rax)\npopq %rcx\nret\n',
        'global main\nmain: push 42\nmov rax,rsp\nxchg [rax],rax\npop rcx\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $41,-7(%rsp)\nleaq -7(%rsp),%rax\nmovq %rax,%rcx\nlock xaddl %eax,(%rax)\naddl %eax,%ecx\ncmpl %ecx,-7(%rsp)\njne .Lbad\naddl $1,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov dword [rsp-7],41\nlea rax,[rsp-7]\nmov rcx,rax\nlock xadd [rax],eax\nadd ecx,eax\ncmp [rsp-7],ecx\njne .bad\nadd eax,1\nret\n.bad: xor eax,eax\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movq $2,%rcx\nlock incq item(%rip)\nlock decq item(%rip)\nlock addq %rcx,item(%rip)\nmovq item(%rip),%rax\nret\n.data\nitem: .quad 40\n',
        'global main\nmain: mov rcx,2\nlock inc qword [rel item]\nlock dec qword [rel item]\nlock add [rel item],rcx\nmov rax,[rel item]\nret\nsection .data\nitem: dq 40\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $21,%eax\nxaddl %eax,%eax\nret\n',
        'global main\nmain: mov eax,21\nxadd eax,eax\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $1,%eax\nmovb $255,-1(%rsp)\nlock xaddb %al,-1(%rsp)\njnc .Lbad\njne .Lbad\naddb $43,%al\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov eax,1\nmov byte [rsp-1],255\nlock xadd [rsp-1],al\njnc .bad\njne .bad\nadd al,43\nret\n.bad: xor eax,eax\nret\n',
    ))])
    cases.extend([(42, (
        '.text\n.globl main\nmain: pushq $42\nmovq %rsp,%rsi\nleaq 1(%rsp),%rdi\nmovl $7,%ecx\ncld\nrep movsb\nmovzbl -1(%rdi),%eax\npopq %rdx\nret\n',
        'global main\nmain: push 42\nmov rsi,rsp\nlea rdi,[rsp+1]\nmov ecx,7\ncld\nrep movsb\nmovzx eax,byte [rdi-1]\npop rdx\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: pushq $0\nmovb $42,7(%rsp)\nleaq 7(%rsp),%rsi\nleaq 6(%rsp),%rdi\nmovl $7,%ecx\nstd\njmp .Lcopy\n.Lcopy: rep movsb\ncld\npopq %rax\nmovzbl %al,%eax\nret\n',
        'global main\nmain: push 0\nmov byte [rsp+7],42\nlea rsi,[rsp+7]\nlea rdi,[rsp+6]\nmov ecx,7\nstd\njmp .copy\n.copy: rep movsb\ncld\npop rax\nmovzx eax,al\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: leaq -8(%rsp),%rdi\nmovq %rdi,%rsi\nmovl $42,%eax\nmovl $2,%ecx\nrep stosl\nxorl %eax,%eax\nmovl $2,%ecx\nrep lodsl\naddl %ecx,%eax\nret\n',
        'global main\nmain: lea rdi,[rsp-8]\nmov rsi,rdi\nmov eax,42\nmov ecx,2\nrep stosd\nxor eax,eax\nmov ecx,2\nrep lodsd\nadd eax,ecx\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: xorq %rcx,%rcx\nmovq $-1,%rsi\nmovq $-1,%rdi\nmovl $42,%eax\nrep movsq\nrep stosq\nrep lodsq\njne .Lbad\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: xor rcx,rcx\nmov rsi,-1\nmov rdi,-1\nmov eax,42\nrep movsq\nrep stosq\nrep lodsq\njne .bad\nret\n.bad: xor eax,eax\nret\n',
    ))])
    cases.extend([(42, (
        '.text\n.globl main\nmain: movabsq $0x2a00000001,%rax\nmovl $1,%edx\nmovl $7,%ecx\ncmpxchgl %ecx,%edx\nshrq $32,%rax\nret\n',
        'global main\nmain: mov rax,0x2a00000001\nmov edx,1\nmov ecx,7\ncmpxchg edx,ecx\nshr rax,32\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $42,%eax\ncmpl $42,%eax\nclc\nja .Lbad\nstc\njbe .Lok\n.Lbad: xorl %eax,%eax\n.Lok: ret\n',
        'global main\nmain: mov eax,42\ncmp eax,42\nclc\nja .bad\nstc\njbe .ok\n.bad: xor eax,eax\n.ok: ret\n',
    ))])
    for x, y in [(-2**63, -1), (-2**63, 1), (2**62, 2), (-2**63, 0), (-7, -6)]:
        branch = 'jno' if not -2**63 <= x*y < 2**63 else 'jc'
        cases.append((42, (
            f'.text\n.globl main\nmain: movabsq ${x},%rax\nmovq ${y},%rcx\nimulq %rcx,%rax\n{branch} .Lbad\nmovabsq ${(x*y) % 2**64},%rcx\ncmpq %rcx,%rax\njne .Lbad\nmovl $42,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n',
            f'global main\nmain: mov rax,{x}\nmov rcx,{y}\nimul rax,rcx\n{branch} .bad\nmov rcx,{(x*y) % 2**64}\ncmp rax,rcx\njne .bad\nmov eax,42\nret\n.bad: xor eax,eax\nret\n',
        )))
    cases.append((42, (
        '.text\n.globl main\nmain: movl $-2,-4(%rsp)\nimull $-3,-4(%rsp),%ecx\nimulw $7,%cx,%ax\nmovzwl %ax,%eax\nret\n',
        'global main\nmain: mov dword [rsp-4],-2\nimul ecx,[rsp-4],-3\nimul ax,cx,7\nmovzx eax,ax\nret\n',
    )))
    for dividend, divisor in [(-127, 3), (127, -3), (-127, -3), (-2**63, 1),
                               (-2**64, 5), (-2**110+7, -2**60), (2**90+19, -2**63)]:
        q = abs(dividend) // abs(divisor)
        if (dividend < 0) != (divisor < 0):
            q = -q
        r = dividend - divisor*q
        hi, lo = divmod(dividend, 2**64)
        gas = 'cqto' if -2**63 <= dividend < 2**63 else f'movabsq ${hi},%rdx'
        intel = 'cqo' if -2**63 <= dividend < 2**63 else f'mov rdx,{hi}'
        cases.append((42, (
            f'.text\n.globl main\nmain: movabsq ${lo},%rax\n{gas}\nmovabsq ${divisor},%rcx\nidivq %rcx\nmovabsq ${q},%rcx\ncmpq %rcx,%rax\njne .Lbad\nmovabsq ${r},%rcx\ncmpq %rcx,%rdx\njne .Lbad\nmovl $42,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n',
            f'global main\nmain: mov rax,{lo}\n{intel}\nmov rcx,{divisor}\nidiv rcx\nmov rcx,{q}\ncmp rax,rcx\njne .bad\nmov rcx,{r}\ncmp rdx,rcx\njne .bad\nmov eax,42\nret\n.bad: xor eax,eax\nret\n',
        )))
    cases.extend([(42, (
        '.text\n.globl main\nmain: movl $-127,%eax\ncbtw\nmovl $-3,%ecx\nidivb %cl\nmovzbl %al,%eax\nret\n',
        'global main\nmain: mov eax,-127\ncbw\nmov ecx,-3\nidiv cl\nmovzx eax,al\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $-127,%eax\ncwtd\nmovl $-3,%ecx\nidivw %cx\ncwtl\ncltq\nret\n',
        'global main\nmain: mov eax,-127\ncwd\nmov ecx,-3\nidiv cx\ncwde\ncdqe\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $-127,%eax\ncltd\nmovl $-3,-4(%rsp)\nidivl -4(%rsp)\naddl %edx,%eax\nincl %eax\nret\n',
        'global main\nmain: mov eax,-127\ncdq\nmov dword [rsp-4],-3\nidiv dword [rsp-4]\nadd eax,edx\ninc eax\nret\n',
    ))])
    for hi, lo, divisor in [(0, 127, 3), (1, 13, 7), (2**64-2, 2**64-1, 2**64-1),
                            (2**63+5, 0xdeadbeef01234567, 2**63+19)]:
        q, r = divmod((hi << 64) | lo, divisor)
        cases.append((42, (
            f'.text\n.globl main\nmain: movabsq ${hi},%rdx\nmovabsq ${lo},%rax\nmovabsq ${divisor},%rcx\ndivq %rcx\nmovabsq ${q},%rcx\ncmpq %rcx,%rax\njne .Lbad\nmovabsq ${r},%rcx\ncmpq %rcx,%rdx\njne .Lbad\nmovl $42,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n',
            f'global main\nmain: mov rdx,{hi}\nmov rax,{lo}\nmov rcx,{divisor}\ndiv rcx\nmov rcx,{q}\ncmp rax,rcx\njne .bad\nmov rcx,{r}\ncmp rdx,rcx\njne .bad\nmov eax,42\nret\n.bad: xor eax,eax\nret\n',
        )))
    cases.extend([(42, (
        '.text\n.globl main\nmain: movl $127,%eax\nmovl $768,%ecx\ndivb %ch\nmovzbl %ah,%edx\naddl $41,%edx\nmovl %edx,%eax\nret\n',
        'global main\nmain: mov eax,127\nmov ecx,768\ndiv ch\nmovzx edx,ah\nadd edx,41\nmov eax,edx\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $127,%eax\nxorl %edx,%edx\nmovl $3,-4(%rsp)\ndivl -4(%rsp)\nmovl $3,%ecx\ndivw %cx\nmovzwl %dx,%eax\naddl $41,%eax\nret\n',
        'global main\nmain: mov eax,127\nxor edx,edx\nmov dword [rsp-4],3\ndiv dword [rsp-4]\nmov ecx,3\ndiv cx\nmovzx eax,dx\nadd eax,41\nret\n',
    ))])
    cases.extend([(42, (
        '.text\n.globl main\nmain: movq $-1,%rax\nmovl $42,-4(%rsp)\nxorl %ecx,%ecx\ncmovnel %ecx,%eax\nshrq $32,%rax\ntestq %rax,%rax\ncmovel -4(%rsp),%eax\nret\n',
        'global main\nmain: mov rax,-1\nmov dword [rsp-4],42\nxor ecx,ecx\ncmovne eax,ecx\nshr rax,32\ntest rax,rax\ncmove eax,[rsp-4]\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movl $0,%eax\ncmpl $1,%eax\nsetc -1(%rsp)\nsetb %ah\nnegb -1(%rsp)\njnc .Lbad\nnotb %ah\nmovzbl -1(%rsp),%ecx\nsubb %ah,%cl\nmovzbl %cl,%eax\naddl $41,%eax\nret\n.Lbad: xorl %eax,%eax\nret\n',
        'global main\nmain: mov eax,0\ncmp eax,1\nsetc [rsp-1]\nsetb ah\nneg byte [rsp-1]\njnc .bad\nnot ah\nmovzx ecx,byte [rsp-1]\nsub cl,ah\nmovzx eax,cl\nadd eax,41\nret\n.bad: xor eax,eax\nret\n',
    )), (42, (
        '.text\n.globl main\nmain: movabsq $0x010203042a060708,%rax\nbswapq %rax\nshrq $32,%rax\nbswapl %eax\nshrl $24,%eax\nret\n',
        'global main\nmain: mov rax,0x010203042a060708\nbswap rax\nshr rax,32\nbswap eax\nshr eax,24\nret\n',
    ))])
    for branch in ('jo', 'jno', 'jb', 'jae', 'je', 'jne', 'jbe', 'ja', 'js', 'jns', 'jp', 'jnp', 'jl', 'jge', 'jle', 'jg'):
        cond = branch[1:]
        cases.append((42, (
            f'.text\n.globl main\nmain: movl $42,%eax\nmovl $11,%edx\ncmpl $43,%eax\nset{cond} %cl\ncmov{cond} %edx,%eax\ntestb %cl,%cl\nje .Ldone\naddl $31,%eax\n.Ldone: ret\n',
            f'global main\nmain: mov eax,42\nmov edx,11\ncmp eax,43\nset{cond} cl\ncmov{cond} eax,edx\ntest cl,cl\nje .done\nadd eax,31\n.done: ret\n',
        )))
        for op, left, right in [('cmp', -1, 1), ('add', 2147483647, 1), ('add', -1, 1), ('test', 5, 3), ('shl', -2147483648, 1), ('shr', -1, 1), ('sar', -3, 1)]:
            cases.append((None, (
                f'.text\n.globl main\nmain: movl ${left},%ecx\n{op}l ${right},%ecx\nmovl $7,%eax\n{branch} .Lyes\nmovl $11,%eax\njmp .Ldone\n.Lyes: addl $2,%eax\n.Ldone: ret\n',
                f'global main\nmain: mov ecx,{left}\n{op} ecx,{right}\nmov eax,7\n{branch} .yes\nmov eax,11\njmp .done\n.yes: add eax,2\n.done: ret\n',
            )))
    for expected, sources in cases:
        images = set()
        for intel, source in enumerate(sources):
            asm, obj, native = work / 'main.s', work / 'main.o', work / 'native'
            asm.write_text(source)
            if intel:
                run('nasm', '-f', 'elf64', asm, '-o', obj)
            else:
                run(CC, '-c', asm, '-o', obj)
            run(CC, '-Wl,-z,noexecstack', obj, '-o', native)
            status = subprocess.run([native], check=False, timeout=5).returncode
            assert status == expected if expected is not None else status in (9, 11)
            for mixed in ('0', '1'):
                image = work / 'main.zx'
                result = run(writer, str(intel), image, mixed, input=source.encode(),
                             stdout=subprocess.PIPE)
                assert int(result.stdout) == status, (source, result.stdout, status)
                run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
                run('build/ziran-run', image)
                images.add(image.read_bytes())
        assert len(images) == 1, sources
    # Reuse the module's complete memory/flags corpus. Its own test compares
    # each fixture against the NASM executable and validates the oracle 73.
    fixtures = ROOT / 'modules/asm/tests'
    sys.path.insert(0, str(fixtures))
    atomic = dict(runpy.run_path(str(fixtures / 'x86-atomic.py'))['cases']())
    sys.path.pop(0)
    for name, source in atomic.items():
        result = subprocess.run(
            [writer, '1', image, '0'], cwd=ROOT, input=source.encode(), capture_output=True, timeout=10)
        assert result.returncode == 0 and result.stdout.strip() == b'73', (name, result)
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        run('build/ziran-run', image)
    print(f'{len(atomic)} direct atomic fixtures passed')
    # libzx alone has no host.machine. Compare each word in the saved image
    # under the real Linux provider, trapping on any unexpected value.
    if hasattr(os, 'sched_getaffinity'):
        os.sched_setaffinity(0, {min(os.sched_getaffinity(0))})
        query = work / 'query.c'
        query.write_text('''#include <stdio.h>
#include <cpuid.h>
int main(void) {
  unsigned a,b,c,d;
  __cpuid_count(1,0,a,b,c,d);
  printf("%u %u %u %u\\n",a,b,c,d);
  if (c & (1u<<27)) {
    __asm__("xgetbv" : "=a"(a), "=d"(d) : "c"(0));
    printf("%u %u\\n",a,d);
  }
}
''')
        run(CC, query, '-o', native)
        rows = run(native, capture_output=True, text=True).stdout.splitlines()
        lines = ['global main', 'main: push rbx', 'mov rax,0x8000000000000001',
                 'mov rcx,0x8000000000000000', 'cmp eax,2', 'cpuid', 'jnc .bad']
        for i, row in enumerate(rows):
            if i:
                lines.extend(['xor ecx,ecx', 'xgetbv'])
            regs = ('rax','rdx') if i else ('rax','rbx','rcx','rdx')
            for reg, value in zip(regs, row.split(), strict=True):
                lines.extend([f'mov r8,{value}', f'cmp {reg},r8', 'jne .bad'])
        lines.extend(['pop rbx', 'xor eax,eax', 'ret', '.bad: mov eax,[rsp+8]', 'ret'])
        images = set()
        for mode in ('2','3'):
            run(writer,'1',image,mode,input=('\n'.join(lines)+'\n').encode())
            run('spec/zx-spec/build/zx01-check',image,stdout=subprocess.PIPE)
            run('build/ziran-run',image)
            images.add(image.read_bytes())
        assert len(images) == 1
        run(writer,'1',image,'2',input=b'global main\nmain: mov ecx,1\nxgetbv\nret\n')
        error = subprocess.run(['build/ziran-run',image],cwd=ROOT,capture_output=True,timeout=5)
        assert error.returncode == 1 and b'Invalid argument' in error.stderr, error
        print('CPU provider matched native queries and reported invalid XGETBV')
    # Repeated private names and section names belong to their source unit.
    linked = [
        'global main\nextern helper, datum\nmain: mov eax,[rel datum]\ncall helper\n.private: ret\nsection .data\nlocal_data: dd 99\n',
        'global helper\nhelper: mov ecx,[rel local_data]\nadd eax,ecx\n.private: ret\nsection .data\nlocal_data: dd 7\n',
        'global datum\nsection .data\ndatum: dd 35\n',
    ]
    inputs, objects = [], []
    for index, text in enumerate(linked):
        path = work / f'unit-{index}.asm'
        path.write_text(text)
        inputs.append(path)
        objects.append(path.with_suffix('.o'))
        run('nasm', '-f', 'elf64', path, '-o', objects[-1])
    run(CC, '-Wl,-z,noexecstack', *objects, '-o', native)
    status = subprocess.run([native], check=False, timeout=5).returncode
    assert status == 42
    for order in (inputs, inputs[::-1]):
        images = set()
        for mixed in ('0', '1'):
            result = run(writer, '1', image, mixed, *order, stdout=subprocess.PIPE)
            assert int(result.stdout) == status
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
            run('build/ziran-run', image)
            images.add(image.read_bytes())
        assert len(images) == 1
    # Two continuations consume different flags from the same callee. The
    # first is also a backedge target and the second reaches a flag reader
    # through a forward jump, so the return union must grow on revisits.
    program.write_text('global main\nmain: mov eax,41\ncall check\nagain: jae bad\n'
                       'inc eax\ncall check\njmp verify\ncheck: cmp eax,42\nret\n'
                       'verify: jne bad\ncmp eax,42\njne again\nret\nbad: xor eax,eax\nret\n')
    for mode in ('0', '4'):
        result = run(writer, '1', image, mode, program, stdout=subprocess.PIPE)
        assert int(result.stdout) == 42
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
    # Only the second caller needs ZF. The first callee returns with just
    # CF defined and must not inherit the other continuation's requirement.
    for body in ('bt eax,1', 'imul eax,1', 'xor edx,edx\nmov ecx,1\ndiv ecx'):
        source = ('global main\nmain: mov eax,42\ncall first\ncall second\njnz bad\nret\n'
                  'bad: xor eax,eax\nret\nfirst: ' + body + '\nret\nsecond: cmp eax,42\nret\n')
        for mode in ('0', '4'):
            result = run(writer, '1', image, mode, input=source.encode(), stdout=subprocess.PIPE)
            assert int(result.stdout) == 42
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
    for body in ('mov rax,0x100000000\nmov eax,[rax]\nxor eax,eax',
                 'xor ecx,ecx\ncmovne eax,[rsp]', 'mov rdi,rsp\nmov ecx,1\nrep stosb', 'mov eax,[rsp-3]', 'pop rax', 'sub rsp,1\npush rax',
                 'push rax', 'mov [rsp],al',
                 'mov eax,128\nmov ecx,1\nidiv cl', 'mov eax,-129\nmov ecx,1\nidiv cl',
                 'mov rax,0x8000000000000000\ncqo\nmov rcx,-1\nidiv rcx',
                 'xor eax,eax\ncdq\nidiv edx',
                 'xor edx,edx\ndiv rdx', 'mov edx,1\nmov ecx,1\ndiv ecx',
                 'call bad\nret\nbad: xor eax,eax\nmov [rsp],rax',
                 'call bad\njz bad\nret\nbad: bt eax,1',
                 'call bad\njz bad\nret\nbad: imul eax,1',
                 'call bad\njz bad\nret\nbad: xor edx,edx\nmov ecx,1\ndiv ecx',
                 'call bad\nret\nbad: mov rax,0x100000001\nmov [rsp],rax',
                 'call recurse\nret\nrecurse: call recurse'):
        source = f'global main\nmain: {body}\nret\n'
        run(writer, '1', image, '2', input=source.encode())
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        trap = subprocess.run(['build/ziran-run', image], cwd=ROOT,
                              capture_output=True, timeout=5)
        reason = (b'uncaught undefined value' if body == 'push rax' or body.startswith('call bad') or '\ndiv ' in body or '\nidiv ' in body else
                  b'trap: memory access out of range')
        assert trap.returncode == 1 and reason in trap.stderr, (source, trap)
    for operation in ('mov [rel item],al', 'mov eax,[rel item+1]',
                      'mov al,[rel item-1]', 'lock inc dword [rel item]',
                      'xchg [rel item],eax', 'xor eax,eax\nlock cmpxchg [rel item],ecx'):
        source = f'global main\nmain: {operation}\nret\nsection .rodata\nitem: dd 42\n'
        run(writer, '1', image, '2', input=source.encode())
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        trap = subprocess.run(['build/ziran-run', image], cwd=ROOT,
                              capture_output=True, timeout=5)
        assert trap.returncode == 1 and b'trap: memory access out of range' in trap.stderr, (source, trap)
    print(f'{len(cases)} native comparisons passed in both dialects and both IR modes, plus two link orders and twenty-six traps')
