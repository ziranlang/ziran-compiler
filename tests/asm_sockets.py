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
    check_endpoints(probe, finish, opening, write, data)
    check_poll(probe, finish, pair, write, data)
    check_messages(probe, finish, pair, opening, data)
    check_listeners(probe, finish, opening, write, read, echo, data)


def check_endpoints(probe, finish, opening, write, data):
    from concurrent.futures import ThreadPoolExecutor
    import socket
    import struct
    import tempfile

    payload = b'\x00A\xff\x80Z'

    def address(peer):
        return data + '\npeer: db ' + ','.join(str(x) for x in peer)

    def ipv4(port):
        return b'\x02\0' + struct.pack('!H', port) + socket.inet_aton('127.0.0.1') + bytes(8)

    def connect(size):
        return f'mov edi,eax\nlea rsi,[rel peer]\nmov edx,{size}\nmov eax,42\nsyscall\n'

    for peer, status in ((ipv4(0), 234), (ipv4(1)[:-1], 234), (bytes(16), 159)):
        probe(opening() + connect(len(peer)) + finish + address(peer), status)
    probe(opening(1) + connect(2) + finish + address(bytes(2)), 234)
    with tempfile.TemporaryDirectory() as wd:
        for family in (socket.AF_INET, socket.AF_UNIX):
            with socket.socket(family) as listener:
                listener.settimeout(3)
                if family == socket.AF_INET:
                    listener.bind(('127.0.0.1', 0))
                    peer = ipv4(listener.getsockname()[1])
                else:
                    path = wd + '/endpoint'
                    listener.bind(path)
                    peer = b'\x01\0' + path.encode() + b'\0'
                listener.listen(1)
                probe(opening(int(family)) + connect(len(peer)) + write.replace('[rsp]', '3')
                      + finish + address(peer), 5)
                with listener.accept()[0] as connection:
                    connection.settimeout(3)
                    assert connection.recv(5, socket.MSG_WAITALL) == payload
    sendto = ('mov edi,3\nlea rsi,[rel payload]\nmov edx,5\nxor r10d,r10d\n'
              'lea r8,[rel peer]\nmov r9d,16\nmov eax,44\nsyscall\n')
    recvfrom = ('mov edi,3\nlea rsi,[rsp-8]\nmov edx,8\nxor r10d,r10d\nxor r8d,r8d\n'
                'xor r9d,r9d\nmov eax,45\nsyscall\n')
    probe(opening(2, 2050) + recvfrom + finish, 245)
    probe(opening(2, 2) + sendto.replace('edx,5', 'edx,65508') + finish + address(ipv4(1)), 166)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as listener, ThreadPoolExecutor(1) as pool:
        listener.bind(('127.0.0.1', 0))
        listener.settimeout(5)

        def echo():
            received, sender = listener.recvfrom(16)
            listener.sendto(received[::-1], sender)
            return received

        received = pool.submit(echo)
        probe(opening(2, 2) + sendto + recvfrom + 'mov edx,eax\nmov edi,1\nmov eax,1\nsyscall'
              + finish + address(ipv4(listener.getsockname()[1])), 5, stdout=payload[::-1])
        assert received.result() == payload


def check_poll(probe, finish, pair, write, data):
    poll = 'mov esi,1\nxor edx,edx\nmov eax,7\nsyscall\n'
    probe('xor edi,edi\n' + poll + finish, 242)
    probe('xor edi,edi\n' + poll.replace('esi,1', 'esi,0') + finish, 0)
    probe('xor edi,edi\n' + poll.replace('esi,1', 'esi,65') + finish, 234)
    setup = 'sub rsp,24\nmov rdi,rsp\nmov dword [rdi],4\nmov dword [rdi+4],-65535\n'
    probe(pair + setup + poll + 'movzx eax,word [rdi+6]' + finish, 0)
    probe(pair + write + setup + poll + 'movzx eax,word [rdi+6]' + finish + data, 1)
    rows = (setup + 'mov dword [rdi+8],-1\nmov dword [rdi+12],-1\n'
            'mov dword [rdi+16],67\nmov dword [rdi+20],1\n')
    many = poll.replace('esi,1', 'esi,3').replace('xor edx,edx', 'mov edx,-1')
    probe(pair + write + rows + many + finish + data, 2)
    probe(pair + rows + many + 'movzx eax,word [rdi+22]' + finish, 32)
    probe(pair + rows + many + 'movzx eax,word [rdi+14]' + finish, 0)
    mapped = ('mov esi,8192\nmov edx,3\nmov r10d,34\nxor r9d,r9d\nmov eax,9\nsyscall\n'
              'lea rdi,[rax+4090]\nmov dword [rdi],3\nmov dword [rdi+4],4\n')
    probe(pair + mapped + poll + 'movzx eax,word [rdi+6]' + finish, 4)
    probe(pair + mapped + 'mov rdi,rax\nmov esi,8192\nmov edx,2\nmov eax,10\nsyscall\n'
          'add rdi,4090\n' + poll + finish, 242)


def check_messages(probe, finish, pair, opening, data):
    import os
    import socket
    import struct
    import tempfile

    setup = ('sub rsp,128\nxor eax,eax\nmov [rsp],rax\nmov [rsp+8],rax\n'
             'mov [rsp+32],rax\nmov [rsp+40],rax\nlea rax,[rsp+56]\nmov [rsp+16],rax\n'
             'mov qword [rsp+24],2\nlea rax,[rel payload]\nmov [rsp+56],rax\n'
             'mov qword [rsp+64],2\nadd rax,2\nmov [rsp+72],rax\nmov qword [rsp+80],3\n')
    send = 'mov edi,3\nmov rsi,rsp\nmov edx,16448\nmov eax,46\nsyscall\n'
    dest = ('lea rax,[rsp+96]\nmov [rsp+56],rax\nmov qword [rsp+64],1\n'
            'inc rax\nmov [rsp+72],rax\nmov qword [rsp+80],7\n')
    recv = 'mov edi,4\nmov rsi,rsp\nmov edx,64\nmov eax,47\nsyscall\n'
    echo = 'mov edx,eax\nmov edi,1\nlea rsi,[rsp+96]\nmov eax,1\nsyscall\n'
    packet = pair.replace('rsi,1', 'rsi,2053') + setup
    for change, status in (('mov qword [rsp+24],3', 166), ('mov qword [rsp+80],131071', 166),
                           ('mov qword [rsp+24],0', 0), ('mov qword [rsp+24],1', 2),
                           ('mov qword [rsp+72],0', 242), ('mov qword [rsp],1', 234)):
        probe(packet + change + '\n' + send + finish + data, status)
    probe(packet + dest + recv + finish + data, 245)
    probe(packet + dest + recv.replace('edx,64', 'edx,1') + finish + data, 161)
    probe(packet + send + dest + 'mov qword [rsp+24],1\n' + recv + 'mov eax,[rsp+48]' + finish + data, 32)
    bad = 'mov qword [rsp+72],0\n' + recv
    probe(packet + send + dest + bad + finish + data, 242)
    probe(packet + send + dest + bad + dest + recv + echo + finish + data, 5, stdout=b'\0A\xff\x80Z')
    attach = ('lea rax,[rsp+96]\nmov [rsp+32],rax\nmov qword [rsp+40],24\n'
              'mov qword [rax],20\nmov dword [rax+8],1\nmov dword [rax+12],1\nmov dword [rax+16],4\n')
    probe(packet + attach + send + finish + data, 247)
    probe(packet + attach.replace('[rax],20', '[rax],19') + send + finish + data, 234)
    with tempfile.TemporaryDirectory() as wd, socket.socket(socket.AF_UNIX) as listener:
        path = wd + '/rights'
        listener.bind(path)
        listener.listen(1)
        listener.settimeout(3)
        peer = b'\x01\0' + path.encode() + b'\0'
        connect = (f'mov edi,eax\nlea rsi,[rel peer]\nmov edx,{len(peer)}\nmov eax,42\nsyscall\n'
                   'lea rdi,[rel label]\nxor esi,esi\nmov eax,319\nsyscall\n'
                   'mov edi,eax\nmov esi,123\nmov eax,77\nsyscall\n')
        probe(opening(1) + connect + setup + attach + send + finish + data +
              '\nlabel: db 65,0\npeer: db ' + ','.join(map(str, peer)), 5)
        with listener.accept()[0] as connection:
            connection.settimeout(3)
            payload, ancillary, _, _ = connection.recvmsg(5, socket.CMSG_SPACE(4))
            assert len(ancillary) == 1
            level, kind, raw = ancillary[0]
            fd, = struct.unpack('i', raw)
            try:
                assert payload == b'\0A\xff\x80Z'
                assert (level, kind) == (socket.SOL_SOCKET, socket.SCM_RIGHTS)
                assert os.fstat(fd).st_size == 123
            finally:
                os.close(fd)


def check_listeners(probe, finish, opening, write, read, echo, data):
    bind = ('sub rsp,32\nmov qword [rsp],2\nmov dword [rsp+4],0x0100007f\nmov qword [rsp+8],0\n'
            'mov edi,3\nmov rsi,rsp\nmov edx,16\nmov eax,49\nsyscall\n')
    name = ('mov dword [rsp+16],16\nmov edi,3\nmov rsi,rsp\nlea rdx,[rsp+16]\nmov eax,51\nsyscall\n')
    listen = 'mov edi,3\nmov esi,2\nmov eax,50\nsyscall\n'
    accept = 'mov edi,3\nxor esi,esi\nxor edx,edx\nmov eax,43\nsyscall\n'
    shutdown = 'mov edi,4\nmov esi,1\nmov eax,48\nsyscall\n'
    server = opening(2, 2049)
    probe(server + listen + finish, 243)
    probe(server + bind.replace('0x0100007f', '0') + finish, 243)
    probe(server + bind + listen + accept + finish, 245)
    probe(server + bind + name.replace('lea rdx,[rsp+16]', 'xor edx,edx') + finish, 242)
    probe(server + bind + name.replace('[rsp+16],16', '[rsp+16],1') + 'mov eax,[rsp+16]' + finish, 16)
    probe(server + 'push 1\nmov r10,rsp\nmov edi,3\nmov esi,1\nmov edx,2\nmov r8d,4\nmov eax,54\nsyscall' + finish, 0)
    probe(opening(2, 2050) + bind + name + 'cmp word [rsp+2],0\nsetne al' + finish, 1)
    probe(opening(2, 2050) + 'mov edi,3\nmov esi,3\nxor edx,edx\nmov eax,72\nsyscall\nshr eax,8' + finish, 8)
    connected = (server + bind + name + listen + opening() +
                 'mov edi,eax\nmov rsi,rsp\nmov edx,16\nmov eax,42\nsyscall\n')
    probe(connected + accept + finish, 5)
    peer = accept.replace('xor esi,esi\nxor edx,edx', 'mov rsi,rsp\nlea rdx,[rsp+16]')
    probe(connected + peer + 'mov eax,[rsp+4]' + finish, 127)
    probe(connected + peer.replace('mov rsi,rsp', 'mov rsi,-1') + accept + finish, 5)
    probe(connected + accept + shutdown + read.replace('[rsp+4]', '5') + finish, 0)
    probe(connected + accept + write.replace('[rsp]', '4') + read.replace('[rsp+4]', '5') +
          echo + finish + data, 5, stdout=b'\0A\xff\x80Z')
