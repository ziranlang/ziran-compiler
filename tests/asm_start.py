"""Compare the process frame with Linux using only a controlled environment."""
from pathlib import Path
import signal
import subprocess


ENTRY = '''global _start
_start:
    test rsp,15
    jnz fail
    pop r12
    mov r13,rsp
    add r13,8
args:
    dec r12
    jz endargs
    mov rsi,[r13]
    call print_string
    add r13,8
    jmp args
endargs:
    cmp qword [r13],0
    jne fail
nextenv:
    add r13,8
    mov rsi,[r13]
    test rsi,rsi
    jz done
    call print_string
    jmp nextenv
print_string:
    xor edx,edx
length:
    inc edx
    cmp byte [rsi+rdx-1],0
    jne length
    mov edi,1
    mov eax,1
    syscall
    cmp rax,rdx
    jne fail
    ret
fail:
    mov edi,1
    jmp exit
done:
    xor edi,edi
exit:
    mov eax,60
    syscall
'''


def check_start(writer, work, disable_core):
    root = Path(__file__).resolve().parents[3]
    source, obj, native, image = (work / ('entry.' + ext) for ext in ('asm', 'o', 'exe', 'zx'))
    source.write_text(ENTRY)
    subprocess.run(['nasm', '-felf64', source, '-o', obj], check=True, timeout=10)
    subprocess.run(['ld', '-static', '-o', native, obj], check=True, timeout=10)
    for mode in ('2', '6'):
        def build(body):
            source.write_text(body)
            subprocess.run([writer, '1', image, mode, source], cwd=root, check=True, timeout=10)
            subprocess.run(['spec/zx-spec/build/zx01-check', image], cwd=root,
                           check=True, stdout=subprocess.PIPE, timeout=10)

        def run(args, env):
            with image.open('rb') as stream:
                fd = stream.fileno()
                return subprocess.run([image, *args], executable=root / 'build/ziran-run',
                                      env=dict(env, ZIRAN_RUN_IMAGE_FD=str(fd)), pass_fds=[fd],
                                      capture_output=True, timeout=10, preexec_fn=disable_core)

        build(ENTRY)
        for args, env in [([], {}), (['', 'hello world', 'á☀'], {'TEST_ENTRY': 'ok=1', 'EMPTY': ''}),
                          (['a'*20000], {'MARKER': 'overlap'})]:
            expected = subprocess.run([native, *args], env=env, capture_output=True, check=True, timeout=10)
            result = run(args, env)
            assert (result.returncode, result.stdout, result.stderr) == (0, expected.stdout, b''), (
                mode, result.returncode, result.stdout[:140], expected.stdout[:140], result.stderr[:120])
        assert run(['x'*33000], {}).returncode == -signal.SIGABRT
        for body in ('ret', 'call helper\npush 1\nret\nhelper: ret'):
            build('global _start\n_start: ' + body + '\n')
            assert run([], {}).returncode == -signal.SIGABRT
    print('Process argv, environment, alignment, overflow and return checks passed both layouts')
