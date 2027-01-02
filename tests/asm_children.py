"""Check saved guest child ownership, wait status and resource records."""


def check_children(probe):
    finish = '\nmov edi,eax\nmov eax,60\nsyscall'
    for pid, sig, expected in ((0, 0, 253), (-1, 0, 253), (1, 0, 253), (0, 65, 234)):
        probe(f'mov edi,{pid}\nmov esi,{sig}\nmov eax,62\nsyscall' + finish, expected)
    for pid, options, expected in ((1, 0, 246), (-1, 1, 246), (0, 0, 246),
                                   (-2147483648, 0, 253), (-1, 4, 234)):
        probe(f'mov edi,{pid}\nxor esi,esi\nmov edx,{options}\nxor r10d,r10d\n'
              'mov eax,61\nsyscall' + finish, expected)
    fork = '''mov eax,57
syscall
test eax,eax
js failed
jnz parent
mov edi,42
mov eax,60
syscall
parent: mov ebx,eax
sub rsp,160
'''
    for selector in ('ebx', '-1', '0'):
        probe(fork + f'''mov edi,ebx
xor esi,esi
mov eax,62
syscall
test eax,eax
jnz failed
mov edi,ebx
lea rsi,[rsp+158]
xor edx,edx
xor r10d,r10d
mov eax,61
syscall
cmp eax,-14
jne failed
mov edi,{selector}
mov rsi,rsp
lea r10,[rsp+8]
mov qword [r10+136],-1
mov eax,61
syscall
cmp eax,ebx
jne failed
cmp dword [rsp],10752
jne failed
cmp qword [r10+136],0
jl failed
mov edi,ebx
xor esi,esi
xor r10d,r10d
mov eax,61
syscall
cmp eax,-10
jne failed
xor eax,eax
jmp finish
failed: mov eax,1
finish:''' + finish, 0)
    probe('''mov esi,12288
mov edx,3
mov r10d,34
xor r9d,r9d
mov eax,9
syscall
mov r12,rax
''' + fork + '''mov edi,ebx
lea rsi,[r12+4095]
lea r10,[r12+8190]
mov qword [r10+136],-1
xor edx,edx
mov eax,61
syscall
cmp eax,ebx
jne failed
cmp dword [rsi],10752
jne failed
cmp qword [r10+136],0
jl failed
xor eax,eax
jmp finish
failed: mov eax,1
finish:''' + finish, 0)
