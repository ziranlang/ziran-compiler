"""Check direct assembly image publication through the SDK driver."""
import os
from pathlib import Path
import subprocess
import tempfile

SDK = Path(__file__).resolve().parents[3]


def main():
    with tempfile.TemporaryDirectory(dir=SDK / 'build') as folder:
        root = Path(folder)
        entry = root / 'start.asm'
        helper = root / 'helper.asm'
        image = root / 'result.zx'
        entry.write_text('''global _start
extern status
section .text
_start:
    call status
    mov edi,eax
    mov eax,60
    syscall
''')
        helper.write_text('''%include "value.inc"
global status
section .text
status:
    mov eax,VALUE
    ret
''')
        header = root / 'value.inc'
        header.write_text('%define VALUE 37\n')

        def build(*files, error=None, option='ZIRAN_NASM_IR', target='zx'):
            env = dict(os.environ, ZIRAN_COMPILER_PROFILE='1')
            env.pop('ZIRAN_NASM_IR', None)
            env.pop('ZIRAN_ASM_IR', None)
            env[option] = '1'
            result = subprocess.run([SDK / 'ziran', 'build', entry, *files, '--target',
                                     target, '-o', image], cwd=SDK.parents[1],
                                    env=env,
                                    capture_output=True, timeout=30)
            if error:
                assert result.returncode > 0 and error in result.stderr, result
                return
            result.check_returncode()
            phase = b'"phase":"nasm"' if entry.suffix == '.asm' else b'"phase":"assembly"'
            assert phase in result.stderr, result.stderr
            subprocess.run([SDK / 'spec/zx-spec/build/zx01-check', image],
                           check=True, timeout=10)
            return subprocess.run([SDK / 'build/ziran-run', image], timeout=10).returncode

        assert build(helper) == 37
        for suffix in ('.h', '.lua', '.pyi', '.d.ts'):
            view = Path(str(image) + suffix).read_text()
            assert 'main' in view, view
        assert 'main(): number' in Path(str(image) + '.d.ts').read_text()
        saved = image.read_bytes()
        build(helper, helper, error=b'repeated NASM source')
        build(error=b'status')
        assert image.read_bytes() == saved
        header.write_text('%define VALUE 19\n')
        assert build(helper) == 19
        entry.write_text('global _start\nsection .text\n_start:\n mov edi,7\n mov eax,60\n syscall\n')
        assert build() == 7
        assert build(option='ZIRAN_ASM_IR') == 7
        for value in (0, 42, -1, 256):
            entry.write_text(f'global main\nmain: mov eax,{value}\nret\n')
            assert build() == (value & 255)
        entry.write_text('.globl main\nmain: mov eax,31\nret\n')
        assert build(option='ZIRAN_ASM_IR') == 31
        entry.write_text('%include "value.inc"\nglobal main\nmain: mov eax,VALUE\nret\n')
        assert build(option='ZIRAN_ASM_IR') == 19
        entry = root / 'main.s'
        gas = '.text\n.globl main\nmain: movl $17,%eax\naddl $8,%eax\nret\n'
        entry.write_text(gas)
        assert build(option='ZIRAN_ASM_IR') == 25
        entry.write_text('.intel_syntax noprefix\n.text\n.globl main\nmain: mov eax,28\nret\n')
        assert build(option='ZIRAN_ASM_IR', target='zx01') == 28
        saved = image.read_bytes()
        for suffix, arch in [('arm32', b'ARM32'), ('aarch64', b'AArch64')]:
            entry = root / f'main.{suffix}.s'
            entry.write_text(gas)
            build(option='ZIRAN_ASM_IR', error=b'direct IR unavailable for ' + arch)
            assert image.read_bytes() == saved
        print('Direct NASM and GNU assembly passed saved execution and failure atomicity')


if __name__ == '__main__':
    main()
