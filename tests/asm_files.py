"""Exercise guest file descriptors through saved ZX process-service calls."""


import struct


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
    info = path.stat()
    times = [v for t in (info.st_atime_ns, info.st_mtime_ns, info.st_ctime_ns)
             for v in divmod(t, 1000000000)]
    expected = struct.pack('<3Q4I10Q24x', info.st_dev, int(float(info.st_ino)), info.st_nlink,
                           info.st_mode, info.st_uid, info.st_gid, 0, info.st_rdev, info.st_size,
                           info.st_blksize, info.st_blocks, *times)
    for setup in ('lea rdi,[rel name]\nmov eax,4', opening() + 'mov edi,eax\nmov eax,5'):
        probe(setup + '\nsub rsp,144\nmov rsi,rsp\nsyscall\ntest rax,rax\njnz done\n'
              'mov edi,1\nmov edx,144\nmov eax,1\nsyscall\ndone:' + finish + name,
              144, stdout=expected)
        probe(setup + '\nlea rsi,[rsp-143]\nsyscall' + finish + name, 242)
    for nr in (5, 74, 77):
        probe(f'mov edi,67\nmov eax,{nr}\nsyscall' + finish + name, 247)
    for flags, size, result in ((0, 2, 234), (2, -1, 234), (2, 1 << 53, 181), (2, 3, 0)):
        probe(opening(flags) + f'mov edi,eax\nmov rsi,{size}\nmov eax,77\nsyscall' + finish + name, result)
    assert path.read_bytes() == b'hel'
    probe(opening(2) + 'mov edi,eax\nmov eax,74\nsyscall' + finish + name, 0)
    change = 'mov edi,-100\nlea rsi,[rel name]\n'
    dest = path.with_suffix('.other')
    probe(change + 'mov edx,-100\nlea r10,[rel dest]\nmov eax,264\nsyscall' + finish + name +
          f'\ndest: db "{dest}",0', 0)
    assert not path.exists() and dest.read_bytes() == b'hel'
    remove = change + 'mov edx,0\nmov eax,263\nsyscall'
    probe(remove + finish + f'db "{dest}",0', 0)
    assert not dest.exists()
    probe(change + 'mov edx,448\nmov eax,258\nsyscall' + finish + name, 0)
    assert path.is_dir()
    probe(change + 'mov edx,1\nmov eax,263\nsyscall' + finish + name, 234)
    probe(change + 'mov edx,512\nmov eax,263\nsyscall' + finish + name, 0)
    assert not path.exists()
    probe(opening(193) + close + finish + name, 0)
    assert path.read_bytes() == b''
    path.unlink()
