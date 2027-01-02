"""Private guest page reservations in saved assembly images."""


def check_mapping(probe, exit_result):
    def reserve(length, prot=3, flags=34, offset=0):
        return (f'mov rsi,{length}\nmov edx,{prot}\nmov r10d,{flags}\n'
                f'mov r9,{offset}\nmov eax,9\nsyscall\n')

    probe('mov r12,rsp\n' + reserve(65536) + 'lea rsp,[rax+65520]\ncall work\nmov rsp,r12'
          + exit_result + '\nwork: push 42\npop rax\nret', 42)
    for args, status in (((0,), 234), ((1, 4), 234), ((1, 3, 50), 234),
                         ((1, 3, 34, 1), 234), ((2**32 + 1,), 244), ((-1,), 244)):
        probe(reserve(*args) + exit_result, status)
    probe(reserve(1, 0) + 'shr rax,32' + exit_result, 1)
    probe(reserve(4097) + reserve(1) + 'shr rax,12' + exit_result, 2)
    # A larger request skips a one-page hole. The next small request reuses it.
    hole = reserve(12288) + 'lea rdi,[rax+4096]\nmov esi,1\nmov eax,11\nsyscall\n'
    probe(hole + reserve(8192) + 'shr rax,12' + exit_result, 3)
    probe(hole + reserve(8192) + reserve(1) + 'shr rax,12' + exit_result, 1)
    probe(reserve(4194305) + 'lea rdi,[rax+4190208]\nmov esi,8192\nmov eax,11\nsyscall\n'
          + reserve(8192) + 'shr rax,12' + exit_result, 255)
    probe(reserve(8192, 1) + 'mov rax,[rax+4093]' + exit_result, 0)
    probe(reserve(8192) + 'mov qword [rax+4093],-1\nmovzx eax,byte [rax+4100]' + exit_result, 255)
    probe(reserve(8192) + 'mov byte [rax+4096],45\nmov rax,[rax+4093]\nshr rax,24' + exit_result, 45)
    probe(reserve(8192) + 'mov qword [rax+4093],42\nlock add qword [rax+4093],1\n'
          'mov eax,[rax+4093]' + exit_result, 43)
    probe(reserve(8192) + 'mov rdi,rax\nadd rdi,4093\nmov rbx,rdi\nmov eax,42\n'
          'mov ecx,2\ncld\nrep stosq\nmov eax,[rbx+8]' + exit_result, 42)
    probe(reserve(1) + 'mov byte [rax],42\nmov rdi,rax\nmov esi,1\nmov eax,11\nsyscall\n'
          + reserve(1) + 'movzx eax,byte [rax]' + exit_result, 0)
    probe(reserve(8192) + 'fld1\nfstp qword [rax+4092]\nmov eax,[rax+4096]\nshr eax,20'
          + exit_result, 255)
    probe(reserve(8192) + 'mov byte [rax],42\nmovdqu xmm0,[rax]\nmovdqu [rax+4092],xmm0\n'
          'movzx eax,byte [rax+4092]' + exit_result, 42)
    for body in (reserve(1, 0) + 'mov eax,[rax]', reserve(1, 1) + 'mov byte [rax],1',
                 reserve(1, 2) + 'mov eax,[rax]', reserve(1) + 'mov eax,[rax+4095]',
                 reserve(1) + 'mov rbx,rax\n' + reserve(1, 1) + 'mov qword [rbx+4095],42',
                 reserve(1) + 'mov rdi,rax\nmov esi,1\nmov eax,11\nsyscall\nmov eax,[rdi]'):
        probe(body + exit_result, 1, trap=b'memory access out of range')

    def protect(length, prot):
        return f'mov rsi,{length}\nmov edx,{prot}\nmov eax,10\nsyscall\n'

    base = reserve(8192) + 'mov rdi,rax\nmov byte [rdi+4096],37\n'
    probe(base + protect(4097, 0) + protect(8192, 1) + 'movzx eax,byte [rdi+4096]' + exit_result, 37)
    probe(base + protect(4097, 1) + 'mov byte [rdi+4096],1' + exit_result, 1,
          trap=b'memory access out of range')
    probe(base + protect(8193, 0) + 'mov byte [rdi],1' + exit_result, 244)
    probe(base + protect(8192, 4) + exit_result, 234)
    probe(base + 'inc rdi\n' + protect(4096, 3) + exit_result, 234)
    probe('mov rdi,4294967296\n' + protect(1, 3) + exit_result, 244)
    probe('mov rdi,4294967296\n' + protect(0, 3) + exit_result, 0)
    # Reserve every guest page, touch only the edges and reuse the final page.
    full = reserve(2**32) + 'mov byte [rax],42\nadd rax,rsi\nmov byte [rax-1],43\n'
    probe(full + reserve(1) + exit_result, 244)
    probe(full + 'lea rdi,[rax-4096]\nmov esi,4096\nmov eax,11\nsyscall\n'
          + reserve(1) + 'movzx eax,byte [rax+4095]' + exit_result, 0)
    probe(full + 'mov eax,[rax-1]' + exit_result, 1, trap=b'memory access out of range')
    probe(reserve(8192) + 'mov byte [rax],42\nmov byte [rax+4096],43\nmov rdi,rax\n'
          'mov esi,1\nmov eax,11\nsyscall\n' + reserve(1)
          + 'movzx eax,byte [rax+4096]' + exit_result, 43)

    # A short read must leave its suffix alone. Bad trailing pages must not
    # consume any input, even when earlier bytes are valid.
    io = reserve(12288) + 'mov rbx,rax\nlea rsi,[rbx+4094]\nmov byte [rsi+5],90\n'
    read = 'xor edi,edi\nmov edx,4100\nxor eax,eax\nsyscall\n'
    send = 'mov edi,1\nmov edx,6\nmov eax,1\nsyscall\n'
    probe(io + read + send + exit_result, 6, stdin=b'ab\x00\xffc', stdout=b'ab\x00\xffcZ')
    probe(io + 'lea rdi,[rbx+8192]\n' + protect(1, 1) + 'lea rsi,[rbx+4094]\n'
          + read + 'cmp eax,-14\njne failed\nmov edx,5\nxor eax,eax\nsyscall\n'
          + send + 'failed:' + exit_result, 6, stdin=b'hello', stdout=b'helloZ')
    probe(io + 'lea rdi,[rbx+8192]\n' + protect(1, 0) + 'lea rsi,[rbx+4094]\n'
          'mov edi,1\nmov edx,4100\nmov eax,1\nsyscall' + exit_result, 242)
    probe(io + 'mov rdi,rsi\nmov esi,4100\nxor edx,edx\nmov eax,318\nsyscall' + exit_result, 4)
    probe(io + 'xor edi,edi\nmov eax,228\nsyscall\nmov rax,[rsi]\ntest rax,rax\nsetg al' + exit_result, 1)
    probe(io + 'mov byte [rsi+5],0\nmov rdi,rsi\nxor esi,esi\nmov eax,35\nsyscall' + exit_result, 0)
    probe(io + 'mov rdi,1\nmov rdx,-1\nmov eax,1\nsyscall' + exit_result, 234)
