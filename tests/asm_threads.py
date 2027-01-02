"""Saved thread contexts, private waits, clear-TID joins and group exit."""


def check_threads(probe, finish):
    wait = ('mov rdi,r12\nxor esi,esi\nmov edx,[r12]\nxor r10d,r10d\n'
            'mov eax,202\nsyscall\n')
    setup = 'sub rsp,32\nmov r12,rsp\nmov qword [r12],0\nmov qword [r12+8],0\n'
    for change, status in (('mov edx,1', 245), ('inc rdi', 234), ('xor edi,edi', 242),
                           ('mov esi,129', 0), ('mov esi,4', 218), ('mov r10d,1', 161)):
        probe(setup + wait.replace('mov eax,202', change + '\nmov eax,202') + finish, status)
    clone = ('mov edi,0x350f00\nlea rsi,[rsp-1024]\nmov rdx,r12\nmov r10,r12\n'
             'mov eax,56\nsyscall\n')
    probe(setup + clone.replace('0x350f00', '1') + finish, 234)
    probe(setup + clone.replace('rdx,r12', 'edx,0') + finish, 242)
    split = setup + clone + 'test eax,eax\njz child\n'
    child = ('\nchild: mov dword [r12+8],42\nxor edi,edi\nmov eax,60\nsyscall\n')
    probe(split + wait + 'mov eax,[r12+8]\nadd eax,[r12]' + finish + child, 42)
    probe(split + 'spin: cmp dword [r12],0\njne spin\nmov eax,[r12+8]' + finish + child, 42)
    probe(split + 'mov edi,33\nmov eax,231\nsyscall' + child, 33)
    probe(split + 'xor edi,edi\nmov eax,60\nsyscall' + child.replace('xor edi,edi', 'mov edi,39'), 39)
    wake = 'mov rdi,r12\nmov esi,1\nmov edx,1\nmov eax,202\nsyscall\n'
    probe(split + wait.replace('xor esi,esi', 'mov esi,128') + 'mov eax,[r12+8]' + finish +
          '\nchild: ' + wake + 'mov r13d,eax\n' + wake.replace('esi,1', 'esi,129') +
          'sub eax,r13d\nmov [r12+8],eax\nxor edi,edi\nmov eax,60\nsyscall', 1)
    probe(setup + 'mov eax,37\nmovd xmm0,eax\n' + clone + 'test eax,eax\njz child\n' + wait +
          'movd eax,xmm0\nadd eax,[r12+8]' + finish +
          '\nchild: movd eax,xmm0\nmov [r12+8],eax\npxor xmm0,xmm0\nxor edi,edi\nmov eax,60\nsyscall', 74)
