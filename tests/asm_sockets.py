"""Exercise private stream descriptors in saved assembly images."""


def check_sockets(probe, finish):
    def opening(family=2, kind=1, proto=0, nr=41):
        return f'mov edi,{family}\nmov rsi,{kind}\nmov edx,{proto}\nmov eax,{nr}\nsyscall\n'

    close = 'mov edi,eax\nmov eax,3\nsyscall\n'
    for invalid, status in (((0,), 159), ((1, 2), 234), ((1, 1, 6), 163),
                            ((2, 3), 234), ((2, 2, 6), 163), ((2, 1, 17), 163),
                            ((2, 2**32 + 1), 234)):
        probe(opening(*invalid) + finish, status)
    for valid in ((1, 1), (1, 526337), (2, 1, 6), (2, 2049), (2, 2, 17), (2, 2050)):
        probe(opening(*valid) + close + opening(*valid) + finish, 3)
    get = 'mov edi,3\nmov esi,3\nxor edx,edx\nmov eax,72\nsyscall\nshr eax,8\n'
    setfl = 'mov edi,3\nmov esi,4\nmov edx,2050\nmov eax,72\nsyscall\n'
    probe(opening() + get + finish, 0)
    probe(opening(2, 2049) + get + finish, 8)
    probe(opening() + setfl + get + finish, 8)
    probe(opening() + setfl.replace('2050', '1') + finish, 234)
    probe(opening(1) + setfl + finish, 168)
    option = ('push 1\nmov r10,rsp\nmov edi,3\nmov esi,6\nmov edx,1\nmov r8d,4\nmov eax,54\nsyscall\n')
    for args, status in ((option, 0), (option.replace('r10,rsp', 'r10,0'), 242),
                         (option.replace('esi,6', 'esi,0'), 164), (option.replace('r8d,4', 'r8d,3'), 234)):
        probe(opening() + args + finish, status)
    pair = 'sub rsp,8\nmov r10,rsp\n' + opening(1, 1, 0, 53)
    probe(pair + 'mov eax,[rsp+4]' + finish, 4)
    probe(pair.replace('r10,rsp', 'r10,0') + finish, 242)
    probe(pair.replace('rsi,1', 'rsi,2') + finish, 234)
    probe(opening() + opening() + 'mov eax,3\n' + close + pair +
          'mov eax,[rsp+4]\nsub eax,[rsp]' + finish, 2)
    probe(pair.replace('rsi,1', 'rsi,2053') + 'mov eax,[rsp]\n' + close +
          'mov eax,[rsp+4]\n' + close + opening() + finish, 3)
    write = 'mov edi,[rsp]\nlea rsi,[rel payload]\nmov edx,5\nmov eax,1\nsyscall\n'
    read = 'mov edi,[rsp+4]\nlea rsi,[rsp-8]\nmov edx,8\nxor eax,eax\nsyscall\n'
    echo = 'mov edx,eax\nmov edi,1\nmov eax,1\nsyscall\n'
    data = '\nsection .rodata\npayload: db 0,65,255,128,90'
    for kind in (2049, 2053):
        ready = pair.replace('rsi,1', f'rsi,{kind}')
        probe(ready + write + read + echo + finish + data, 5, stdout=b'\x00A\xff\x80Z')
        probe(ready + read + finish, 245)
        probe(ready + 'mov eax,[rsp]\n' + close + read + finish, 0)
        probe(ready + 'mov eax,[rsp+4]\n' + close + write + finish + data, 224)
