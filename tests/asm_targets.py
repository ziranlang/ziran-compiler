"""Compare checked indirect dispatch with native labels and pointer tables."""
import os
from pathlib import Path
import signal
import subprocess

from asm_process import disable_core


def check_targets(writer, work):
    root = Path(__file__).resolve().parents[3]
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    asm, obj, native, image = (work / ('target.' + ext) for ext in ('asm', 'o', 'exe', 'zx'))
    cases = [
        'lea r10,[rel alias]\ncall r10\ninc eax\nret\nalias:\ndest: mov eax,41\nret',
        'lea rdi,[rel dest]\njmp rdi\ndest: mov eax,42\nret',
        'lea rcx,[rel first]\ncall rcx\nret\nfirst: lea rcx,[rel second]\ncall rcx\ninc eax\nret\nsecond: mov eax,41\nret',
        'lea rax,[rel dest]\npush rax\ncall qword [rsp]\npop rcx\nret\ndest: mov eax,42\nret',
        'mov eax,1\nlea rdx,[rel table]\njmp qword [rdx+rax*8]\na: xor eax,eax\nret\nb: mov eax,42\nret\nsection .data\ntable: dq a,b',
        'lea rdx,[rel dest]\nmov eax,41\nstc\ncall rdx\nret\ndest: setc cl\nmovzx ecx,cl\nadd eax,ecx\nret',
    ]
    for body in cases:
        source = 'global main\nmain: ' + body + '\n'
        asm.write_text(source)
        subprocess.run(['nasm', '-felf64', asm, '-o', obj], check=True, timeout=10)
        subprocess.run([env.get('CC', 'cc'), '-no-pie', '-Wl,-z,noexecstack', obj, '-o', native], check=True, timeout=10)
        assert subprocess.run([native], timeout=5, preexec_fn=disable_core).returncode == 42
        for mode in ('0', '4'):
            actual = subprocess.run([writer, '1', image, mode], cwd=root, env=env,
                                    input=source.encode(), check=True, capture_output=True, timeout=10)
            assert int(actual.stdout) == 42, (body, actual)
            subprocess.run(['spec/zx-spec/build/zx01-check', image], cwd=root,
                           check=True, stdout=subprocess.PIPE, timeout=10)
            subprocess.run(['build/ziran-run', image], cwd=root, check=True, timeout=10)
    for mode in ('2', '6'):
        for body in ('xor eax,eax\njmp rax', 'lea rax,[rel dest]\ninc rax\njmp rax',
                     'lea rax,[rel dest]\nmov rdx,0x100000000\nadd rax,rdx\ncall rax\nret'):
            source = 'global main\nmain: ' + body + '\ndest: mov eax,42\nret\n'
            subprocess.run([writer, '1', image, mode], cwd=root, env=env,
                           input=source.encode(), check=True, timeout=10)
            result = subprocess.run(['build/ziran-run', image], cwd=root, capture_output=True,
                                    timeout=5, preexec_fn=disable_core)
            assert result.returncode == -signal.SIGABRT, (source, result)
    sizes = []
    for count in (8, 512):
        asm.write_text('global main\nmain: lea r10,[rel last]\ncall r10\nret\n' +
                       ''.join(f'label{i}: ret\n' for i in range(count)) +
                       'last: mov eax,42\nret\n')
        result = subprocess.run([writer, '1', image, '12', asm], cwd=root, env=env,
                                check=True, capture_output=True, timeout=10)
        assert int(result.stdout) == 42
        sizes.append(int(result.stderr))
    assert sizes[0] == sizes[1], sizes
    print(len(cases), 'native indirect transfers, 3 traps and constant compact IR size passed')
