"""Run the direct assembly process ABI in the saved-image command-line host."""
import os
import resource
import signal
import subprocess
from pathlib import Path


def disable_core():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def check_process(writer, work):
    root = Path(__file__).resolve().parents[3]
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    image = work / 'process.zx'
    (work / 'include').mkdir(exist_ok=True)
    (work / 'include' / 'result.inc').write_text('%define RESULT 42\n')
    entry = work / 'includes.asm'
    entry.write_text('%include "result.inc"\nglobal main\nmain: endbr64\nnop\nmov eax,RESULT\nret\n')
    for mode in ('0', '4'):
        result = subprocess.run([writer.resolve(), '1', image.resolve(), mode, entry.name],
                                cwd=work, check=True, env=env, capture_output=True, timeout=10)
        assert result.stdout == b'42\n', result
    # Termination tests run out of process. A normal main return produces
    # host status zero, so explicit exits also check the returned register.
    for mode in ('2', '3', '6', '7'):
        def probe(body, status, stdin=b'', stdout=b'', stderr=b'', trap=None):
            source = 'global main\nmain: ' + body + '\n'
            subprocess.run([writer, '1', image, mode], cwd=root, env=env,
                           input=source.encode(), check=True, timeout=10)
            subprocess.run(['spec/zx-spec/build/zx01-check', image], cwd=root,
                           stdout=subprocess.PIPE, check=True, timeout=10)
            result = subprocess.run(['build/ziran-run', image], cwd=root, input=stdin,
                                    capture_output=True, timeout=10, preexec_fn=disable_core)
            if trap is not None:
                assert result.stderr.startswith(b'ziran: trap: ' + trap + b'\n'), (mode, source, result)
                assert (result.returncode, result.stdout) == (status, stdout), (mode, source, result)
                return
            assert (result.returncode, result.stdout, result.stderr) == (status, stdout, stderr), (mode, source, result)

        exit_result = '\nmov edi,eax\nmov eax,60\nsyscall'
        probe('mov edi,298\nmov eax,231\nsyscall\nhlt', 42)
        probe('mov eax,39\nsyscall\ntest rax,rax\nsetg al\nmovzx eax,al' + exit_result, 1)
        probe('mov eax,39\nsyscall\nmov eax,ecx' + exit_result, 7)
        probe('xor eax,eax\nstd\nmov eax,39\nsyscall\nmov rax,r11\nshr rax,2' + exit_result, 145)
        # R11 must retain the syscall's saved flags through a branch and a
        # back edge, even when the loop replaces DF and arithmetic flags.
        probe('xor eax,eax\nstd\nmov eax,39\nsyscall\ncld\nmov ecx,3\n'
              'again: sub ecx,1\njnz again\nmov rax,r11\nshr rax,2' + exit_result, 145)
        from asm_children import check_children
        check_children(probe)
        from asm_threads import check_threads
        check_threads(probe, exit_result)
        from asm_sandbox import check_sandbox
        check_sandbox(probe, work)
        probe('mov eax,24\nsyscall' + exit_result, 0)
        probe('mov edi,0\nxor esi,esi\nmov eax,35\nsyscall' + exit_result, 242)
        for seconds, nanos, expected in ((0, 0, 0), (0, 10000, 0), (-1, 0, 234),
                                         (0, -1, 234), (0, 1000000000, 234)):
            probe('lea rdi,[rel delay]\nmov esi,1\nmov eax,35\nsyscall' + exit_result +
                  f'\nsection .rodata\ndelay: dq {seconds},{nanos}', expected)
        for flags, length, expected in ((0, 0, 0), (1, 1, 1), (2, 16, 16), (4, 17, 17),
                                        (5, 257, 1), (6, 1, 234), (8, 1, 234), (0, 258, 242)):
            probe(f'sub rsp,257\nmov rdi,rsp\nmov esi,{length}\nmov edx,{flags}\n'
                  'mov eax,318\nsyscall' + exit_result, expected)
        from asm_sockets import check_sockets
        check_sockets(probe, exit_result)
        from asm_mapping import check_mapping
        check_mapping(probe, exit_result)
        arena = 1 << 32
        for address, size, expected in ((arena, 1, 0), (arena, arena, 0),
                                        (2 * arena - 4096, 4096, 0), (arena + 1, 1, 234),
                                        (arena, 0, 234), (0, 4096, 234), (2 * arena, 1, 234),
                                        (2 * arena - 4096, 4097, 234), (arena, -1, 234)):
            probe(f'mov rdi,{address}\nmov rsi,{size}\nmov eax,11\nsyscall' + exit_result, expected)
        for clock in (0, 1, 0x100000001):
            probe(f'''sub rsp,16
mov rdi,{clock}
mov rsi,rsp
mov eax,228
syscall
test rax,rax
jnz bad
cmp qword [rsp],0
jle bad
cmp qword [rsp+8],1000000000
jb finish
bad: mov eax,1
finish:''' + exit_result, 0)
        for clock, ptr, status in ((2, '0', 234), (1, '0', 242), (0, 'rel frozen', 242)):
            probe(f'mov edi,{clock}\nlea rsi,[{ptr}]\nmov eax,228\nsyscall' + exit_result +
                  '\nsection .rodata\nfrozen: dq 0,0', status)
        probe('''push 42
mov rsi,rsp
mov edi,1
mov eax,228
syscall
cmp rax,-14
jne partial
pop rax
jmp complete
partial: xor eax,eax
complete:''' + exit_result, 42)
        probe('ud2', -signal.SIGABRT)
        probe('hlt', -signal.SIGABRT)
        message = '\nsection .rodata\nmsg: db 0,255,65,10'
        for fd in (1, 2):
            body = f'mov eax,1\nmov edi,{fd}\nlea rsi,[rel msg]\nmov edx,4\nsyscall'
            data = bytes((0, 255, 65, 10))
            probe(body + exit_result + message, 4, stdout=data if fd == 1 else b'', stderr=data if fd == 2 else b'')
        probe('sub rsp,8\nmov rsi,rsp\nxor eax,eax\nxor edi,edi\nmov edx,8\nsyscall\nmov edx,eax\nmov eax,1\nmov edi,1\nsyscall' + exit_result, 3, b'A\0\xff', b'A\0\xff')
        probe('xor eax,eax\nxor edi,edi\nlea rsi,[rel msg]\nmov edx,1\nsyscall' + exit_result + message, 242, b'X')
        for fd, address, count, status in ((0, 'rsp', 1, 247), (1, 'rsp-1', 2, 242),
                                           (1, 'rsp', 65537, 234), (1, 'rsp', 0, 0)):
            probe(f'mov eax,1\nmov edi,{fd}\nlea rsi,[{address}]\nmov edx,{count}\nsyscall' + exit_result, status)
        from asm_files import check_files
        check_files(probe, work)
        for body in ('mov eax,39\nmov ah,0', 'mov eax,270'):
            result = subprocess.run([writer, '1', image, mode], cwd=root, env=env,
                                    input=f'global main\nmain: {body}\nsyscall\nret\n'.encode(),
                                    capture_output=True, timeout=10)
            assert result.returncode == 1, (body, result)
            assert b'expanded line' in result.stderr and b'syscall' in result.stderr, result
        source = (b'global main\nmain: mov eax,270\nsyscall\nmov eax,271\nsyscall\n'
                  b'mov eax,270\nsyscall\nret\nmov eax,473\nsyscall\nret\n')
        result = subprocess.run([writer, '1', image, mode], cwd=root, env=env, input=source,
                                capture_output=True, timeout=10)
        assert result.returncode == 1 and result.stderr.endswith(b'unsupported syscall 270, 271\n'), result
    print('Direct and compact process images passed saved-host checks')
    from asm_start import check_start
    check_start(writer, work, disable_core)
