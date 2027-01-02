"""Check direct NASM image publication through the SDK driver."""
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

        def build(*files, error=None):
            result = subprocess.run([SDK / 'ziran', 'build', entry, *files, '--target',
                                     'zx', '-o', image], cwd=SDK.parents[1],
                                    env=dict(os.environ, ZIRAN_NASM_IR='1'),
                                    capture_output=True, timeout=30)
            if error:
                assert result.returncode > 0 and error in result.stderr, result
                return
            result.check_returncode()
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
        print('NASM driver verified includes, links, failure atomicity and single input')


if __name__ == '__main__':
    main()
