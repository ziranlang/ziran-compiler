"""Run the shared Voyager x87 corpus through both direct IR layouts."""
from functools import partial
import os
from pathlib import Path
import signal
import subprocess
import sys

from asm_process import disable_core


def check_x87(writer, work):
    root = Path(__file__).resolve().parents[3]
    sys.path.insert(0, str(root / 'modules/asm/tests'))
    try:
        import portable_x87 as corpus
    finally:
        sys.path.pop(0)
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)

    def build(tmp, code, sdk, native=True):
        source = f'''global main
main: sub rsp,32
xor eax,eax
xor edi,edi
mov rsi,rsp
mov edx,32
syscall
{code}
mov eax,1
mov edi,1
mov rsi,rsp
mov edx,32
syscall
add rsp,32
xor eax,eax
ret
'''
        asm, obj, ref = (tmp / ('x87.' + ext) for ext in ('asm', 'o', 'exe'))
        if native:
            asm.write_text(source)
            corpus.check('nasm', '-felf64', asm, '-o', obj)
            corpus.check(env.get('CC', 'cc'), '-Wl,-z,noexecstack', obj, '-o', ref)
        targets = []
        for mode in ('2', '6'):
            image = tmp / f'x87-{mode}.zx'
            subprocess.run([writer, '1', image, mode], cwd=root, env=env,
                           input=source.encode(), check=True, timeout=10)
            corpus.check(corpus.READER, image)
            targets.append((corpus.RUNNER, image))
        return ref, targets

    corpus.kernels(work, False, partial(corpus.compare, build=build))
    for fault in ('fstp st0', 'fld1\nfyl2x', 'fld1\nfxch st1', 'fld1\n' * 9,
                  'fld1\n' * 8 + 'fsincos', 'fld qword [rsp + 33]', 'fld1\nemms\nfstp st0'):
        _, targets = build(work, fault, False, False)
        for cmd in targets:
            result = subprocess.run(cmd, capture_output=True, input=bytes(32), timeout=10,
                                    preexec_fn=disable_core)
            assert result.returncode == -signal.SIGABRT, (fault, result)
    print('7 x87 traps passed both layouts')
