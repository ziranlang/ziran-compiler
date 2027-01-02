"""Exercise renderer self-restrictions in disposable saved-image processes."""


def check_sandbox(probe):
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
