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

    for cmd in (0x80044100, 0xc2604110, 0xc2604111, 0xc0884113, 0x4140, 0x4143,
                0x4144, 0x40184150, 0xffff):
        probe(opening(2050) + 'mov edi,eax\nsub rsp,608\nmov rdx,rsp\n'
              f'mov esi,{cmd}\nmov eax,16\nsyscall' + finish + name,
              179 if cmd == 0x40184150 else 231)
    probe(opening(2050) + 'mov edi,eax\nmov rdx,rsp\nmov esi,0x80044100\nmov eax,16\nsyscall'
          + finish + name, 242)
    close = 'mov edi,eax\nmov eax,3\nsyscall\n'
    def private(length, prot=1, offset=0):
        return (f'mov r8d,eax\nmov esi,{length}\nmov edx,{prot}\nmov r10d,2\n'
                f'mov r9,{offset}\nmov eax,9\nsyscall\n')

    probe(opening() + private(5) + 'mov rbx,rax\nmov eax,r8d\n' + close
          + 'movzx eax,byte [rbx+4]' + finish + name, ord('o'))
    probe(opening() + private(5, 3) + 'mov byte [rax],42\nmovzx eax,byte [rax]'
          + finish + name, 42)
    assert path.read_bytes() == b'hello'
    probe(opening() + private(5) + 'mov byte [rax],42' + finish + name,
          1, trap=b'memory access out of range')
    probe(opening() + private(1, offset=1) + finish + name, 234)
    probe(opening(1) + private(1) + finish + name, 243)
    snapshot = work / 'snapshot.bin'
    snapshot.write_bytes(bytes(4096 + 65536) + b'\xfe\xff')
    probe(opening() + private(65538, offset=4096) + 'mov eax,[rax+65536]\nshr eax,8'
          + finish + f'db "{snapshot.resolve()}",0', 255)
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
    # Split a UTF-8 name, the stat record and the data transfer at separate
    # page boundaries. A path ending at the last byte needs no next page.
    mapped = ('mov esi,12288\nmov edx,3\nmov r10d,34\nxor r9d,r9d\nmov eax,9\nsyscall\n'
              'mov rbx,rax\nlea rsi,[rel name]\ncld\n')
    size = len(str(path).encode()) + 1
    for start in (4096 - size, 4096 - size + 4, 12288 - size):
        copy = mapped + f'lea rdi,[rbx+{start}]\nmov ecx,{size}\nrep movsb\n'
        probe(copy + opening(pointer=f'rbx+{start}') + 'mov edi,eax\nlea rsi,[rbx+8190]\n'
              'mov eax,5\nsyscall\nmov edi,1\nmov edx,144\nmov eax,1\nsyscall' + finish + name,
              144, stdout=expected)
    probe(mapped + 'mov byte [rbx+12287],65\n' + opening(pointer='rbx+12287') + finish + name, 242)
    probe(mapped + opening() + 'mov edi,eax\nlea rsi,[rbx+4094]\nmov edx,8193\nxor eax,eax\n'
          'syscall\nmov edx,eax\nmov edi,1\nmov eax,1\nsyscall' + finish + name, 5, stdout=b'hello')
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
    path.write_bytes(b'a\x00bc\xff')
    output = 'mov edx,eax\nmov edi,1\nmov eax,1\nsyscall'
    def transfer(nr, length, pos=0, dest='rsp'):
        return f'mov edi,ebx\nlea rsi,[{dest}]\nmov edx,{length}\nmov r10,{pos}\nmov eax,{nr}\nsyscall\n'
    read = opening() + 'mov ebx,eax\nsub rsp,16\n'
    probe(read + transfer(0, 10) + output + finish + name, 5, stdout=b'a\x00bc\xff')
    probe(read + transfer(0, 2) + transfer(17, 2, 3) + output + '\n' + transfer(0, 1) +
          output + finish + name, 1, stdout=b'c\xffb')
    probe(read + transfer(17, 2, 30) + finish + name, 0)
    probe(read + transfer(17, 2, -1) + finish + name, 234)
    probe(read + transfer(17, 2, 1 << 53) + finish + name, 181)
    probe(read + transfer(0, 17) + finish + name, 242)
    probe(read + transfer(0, 0, dest='0') + finish + name, 0)
    probe(read + transfer(0, 3, dest='rel name') + finish + name, 242)
    probe(read + transfer(1, 1) + finish + name, 247)
    probe('mov ebx,4\n' + transfer(1, 1) + finish + name, 247)
    probe('mov ebx,2\n' + transfer(1, 1, dest='rel name') + finish + name, 1, stderr=b'/')
    probe('xor ebx,ebx\nsub rsp,16\n' + transfer(0, 3) + output + finish + name, 3,
          stdin=b'abc', stdout=b'abc')
    data = name + '\nbytes: db 255,0,65'
    write = opening(1) + 'mov ebx,eax\n'
    probe(write + transfer(0, 1) + finish + name, 247)
    probe(write + transfer(1, 2, dest='rel bytes') + transfer(18, 1, 4, 'rel bytes+2') +
          transfer(1, 1, dest='rel bytes+2') + finish + data, 1)
    assert path.read_bytes() == b'\xff\x00AcA'
    probe(opening(1026) + 'mov ebx,eax\nsub rsp,16\n' + transfer(1, 3, dest='rel bytes') +
          transfer(0, 3) + finish + data, 0)
    assert path.read_bytes() == b'\xff\x00AcA\xff\x00A'
    path.write_bytes(b'z' * 20000)
    probe(opening() + 'mov ebx,eax\nsub rsp,20000\n' + transfer(0, 20000) +
          'shr eax,8' + finish + name, 64)
    path.unlink()

    def seek(offset, whence):
        return f'mov edi,ebx\nmov rsi,{offset}\nmov edx,{whence}\nmov eax,8\nsyscall\n'

    path.write_bytes(b'hello')
    for off, whence, result in ((3, 0, 3), (-1, 2, 4), (-6, 2, 234), (0, 3, 234),
                                (1 << 53, 0, 181), (-(1 << 63), 1, 234)):
        probe(read + seek(off, whence) + finish + name, result)
    probe(read + seek(3, 0) + seek(-2, 1) + seek(-2, 1) + transfer(0, 4) + output +
          finish + name, 4, stdout=b'ello')
    probe(read + transfer(217, 16) + finish + name, 236)
    path.unlink()
    path.mkdir()
    (path / 'entry').touch()
    directory = opening() + 'mov ebx,eax\nsub rsp,4096\n'
    listing = transfer(217, 4096)
    probe(directory + transfer(217, 4097) + finish + name, 242)
    probe(directory + transfer(217, 1) + finish + name, 234)
    probe(directory + listing + listing + finish + name, 0)
    probe(directory + seek(0, 0) + listing + 'test rax,rax\njle failed\nmov r12,rax\n' +
          seek(0, 0) + 'test rax,rax\njnz failed\n' + listing +
          'cmp rax,r12\njne failed\nxor eax,eax\njmp end\nfailed: mov eax,1\nend:' +
          finish + name, 0)
    (path / 'entry').unlink()
    path.rmdir()

    memory = 'lea rdi,[rel name]\nmov esi,3\nmov eax,319\nsyscall\n'
    probe(memory + close + finish + 'db 0', 0)
    probe(memory + finish + 'times 249 db 65\ndb 0', 3)
    probe(memory + finish + 'times 250 db 65\ndb 0', 234)
    probe(memory.replace('esi,3', 'esi,4') + finish + name, 234)
    probe(memory + finish + 'db 65', 242)
    seal = 'mov edi,3\nmov esi,1033\nmov edx,6\nmov eax,72\nsyscall\n'
    query = seal.replace('1033', '1034')
    probe(memory + seal + query + finish + name, 6)
    probe(memory + seal.replace('edx,6', 'edx,8') + finish + name, 234)
    probe(memory + seal + 'mov edi,3\nmov esi,8\nmov eax,77\nsyscall' + finish + name, 255)
    probe(memory + 'mov ebx,eax\nsub rsp,16\n' + transfer(1, 3, dest='rel bytes') +
          transfer(17, 3) + output + finish + data, 3, stdout=b'\xff\x00A')
    path.touch()
    probe(memory + close + opening() + query + finish + name, 234)
    path.unlink()
