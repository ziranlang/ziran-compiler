"""Exercise guest file descriptors through saved ZX process-service calls."""


def check_files(probe, work):
    path = (work / 'test-π.txt').resolve()
    path.write_bytes(b'hello')
    finish = '\nmov edi,eax\nmov eax,60\nsyscall\nsection .rodata\nname: '
    name = f'db "{path}",0'

    def opening(flags=0, pointer='rel name', directory=-100):
        return f'''mov edi,{directory}
lea rsi,[{pointer}]
mov edx,{flags}
mov r10d,384
mov eax,257
syscall
'''

    close = 'mov edi,eax\nmov eax,3\nsyscall\n'
    probe(opening() + close + finish + name, 0)
    probe(opening() + close + opening() + finish + name, 3)
    probe(opening() + close + 'mov edi,3\nmov eax,3\nsyscall' + finish + name, 247)
    for fd in (0, 1, 2, 3, 66, 67, -1):
        probe(f'mov edi,{fd}\nmov eax,3\nsyscall' + finish + name, 247)
    probe(opening() + finish + f'db "{path}.missing",0', 254)
    probe(opening() + finish + 'db 0', 254)
    probe(opening() + finish + 'db 255,0', 172)
    probe(opening() + finish + 'db 65', 242)
    probe(opening() + finish + 'times 4096 db 65', 220)
    probe(opening(pointer='0') + finish + name, 242)
    probe(opening(directory=0) + finish + name, 247)
    for flags, result in ((3, 234), (512, 243), (4096, 234), (193, 239)):
        probe(opening(flags) + finish + name, result)
    probe('mov ebx,65\nmore: ' + opening() + 'dec ebx\njnz more' + finish + name, 232)
    assert path.read_bytes() == b'hello'
    path.unlink()
    probe(opening(193) + close + finish + name, 0)
    assert path.read_bytes() == b''
    path.unlink()
