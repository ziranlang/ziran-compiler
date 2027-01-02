"""Run Voyager's actual four-worker pool with the direct assembly image writer."""
from pathlib import Path
import subprocess
import sys
import tempfile


PROGRAM = '''global _start
extern threads_init, threads_parallel_for, threads_shutdown
section .bss
calls: resd 1
items: resd 1
section .text
_start:
    mov edi,4
    call threads_init
    cmp eax,4
    jne failed
    mov ebp,3
again:
    xor edi,edi
    mov esi,71
    lea rdx,[rel stripe]
    lea rcx,[rel calls]
    call threads_parallel_for
    dec ebp
    jnz again
    call threads_shutdown
    cmp dword [rel calls],15
    jne failed
    cmp dword [rel items],213
    jne failed
    xor edi,edi
    mov eax,231
    syscall
failed:
    mov edi,1
    mov eax,231
    syscall
stripe:
    sub esi,edi
    lock inc dword [rdx]
    lock add [rdx+4],esi
    ret
'''


def main(writer):
    sdk = Path(__file__).resolve().parents[3]
    root = sdk.parents[1] / 'kryon/voyager'
    with tempfile.TemporaryDirectory(dir=sdk / 'build') as wd:
        source = Path(wd) / 'worker.asm'
        source.write_text(PROGRAM)
        image = source.with_suffix('.zx')
        subprocess.run([writer, '1', image, '6', source, 'src/sys.asm', 'src/sys/threads.asm'],
                       cwd=root, check=True, timeout=30)
        subprocess.run([sdk / 'spec/zx-spec/build/zx01-check', image], check=True, timeout=10)
        subprocess.run([sdk / 'build/ziran-run', image], check=True, timeout=20)
        print('Four Voyager workers completed three batches, 15 stripes, 213 items and shutdown')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
