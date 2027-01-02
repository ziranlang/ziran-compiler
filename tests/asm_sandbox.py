"""Exercise renderer self-restrictions in disposable saved-image processes."""


def check_sandbox(probe, work):
    finish = '\nmov edi,eax\nmov eax,60\nsyscall'
    restrict = '''mov edi,38
mov esi,1
xor edx,edx
xor r10d,r10d
xor r8d,r8d
mov eax,157
syscall
'''
    probe(restrict + finish, 0)
    for reg in ('edi', 'esi', 'edx', 'r10d', 'r8d'):
        probe(restrict.replace('mov eax,157', f'mov {reg},2\nmov eax,157') + finish, 234)
    probe('xor edi,edi\nmov eax,272\nsyscall' + finish, 234)
    filter_call = '''mov edi,1
xor esi,esi
mov rdx,rsp
mov eax,317
syscall'''
    probe(filter_call + finish, 242)
    for count, expected in ((0, 234), (4097, 234), (1, 242)):
        probe(f'push 0\npush {count}\n' + filter_call + finish, expected)
    # A single RET ALLOW confirms the complete request reaches the kernel.
    probe(restrict + 'lea rax,[rel program]\npush rax\npush 1\n' + filter_call + finish +
          '\nsection .rodata\nprogram: dd 6,2147418112', 0)
    create = '''push 4
mov rdi,rsp
mov esi,8
xor edx,edx
mov eax,444
syscall
'''
    probe(create + finish, 3)
    for mask in (0, 8192):
        probe(create.replace('push 4', f'push {mask}') + finish, 234)
    for nr in (445, 446):
        probe(f'mov edi,3\nmov eax,{nr}\nsyscall' + finish, 247)
    allowed, denied = (work / 'permitted').resolve(), (work / 'denied').resolve()
    allowed.write_bytes(b'a')
    denied.write_bytes(b'b')
    data = f'\nsection .rodata\nname: db "{allowed}",0\nother: db "{denied}",0'
    opening = '''mov edi,-100
lea rsi,[rel name]
mov edx,2097152
xor r10d,r10d
mov eax,257
syscall
'''
    probe(opening + 'mov edi,eax\nmov eax,3\nsyscall' + finish + data, 0)
    probe(opening + 'mov edi,eax\nmov eax,446\nsyscall' + finish + data, 247)
    probe(opening + 'mov edi,eax\nmov eax,74\nsyscall' + finish + data, 247)
    probe(opening.replace('2097152', '2097153') + finish + data, 234)
    add = '''cmp eax,4
jne failed
push rax
push 4
mov edi,3
mov esi,1
mov rdx,rsp
xor r10d,r10d
mov eax,445
syscall
test eax,eax
jnz failed
mov edi,4
mov eax,3
syscall
test eax,eax
jnz failed
'''
    enforce = '''test eax,eax
jnz failed
mov edi,3
xor esi,esi
mov eax,446
syscall
test eax,eax
jnz failed
mov edi,3
mov eax,3
syscall
test eax,eax
jnz failed
'''
    read = opening.replace('2097152', '0')
    probe(create + opening + add + restrict + enforce + read + 'cmp eax,3\njne failed\n' +
          read.replace('rel name', 'rel other') + 'jmp done\nfailed: mov eax,1\ndone:' +
          finish + data, 243)
    allowed.unlink()
    denied.unlink()
