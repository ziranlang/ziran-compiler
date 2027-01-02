"""Check direct assembly image publication through the SDK driver."""
import json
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
            if option:
                env[option] = '1'
            result = subprocess.run([SDK / 'ziran', 'build', entry, *files, '--target',
                                     target, '-o', image], cwd=SDK.parents[1],
                                    env=env,
                                    capture_output=True, timeout=30)
            if error:
                assert result.returncode > 0 and error in result.stderr, result
                return
            result.check_returncode()
            profiles = [json.loads(line) for line in result.stderr.splitlines()
                        if line.startswith(b'{"compiler_profile":')]
            # The SDK may rebuild its own tools before compiling this entry.
            profiles = [p for p in profiles if any(r['module'] == str(entry)
                                                   for r in p['records'])]
            assert len(profiles) == 1 and not profiles[0]['incomplete'], result.stderr
            records = profiles[0]['records']

            def total(phase, field='count'):
                return sum(r[field] for r in records if r['phase'] == phase)

            assert total('image.bytes') == image.stat().st_size, records
            assert total('ir.register.functions') == total('encode.lower', 'calls'), records
            through_c = [total('assembly.c99.bytes'), total('c99.lex', 'calls'),
                         total('c99.tokens.lexed'), total('c99.parse', 'calls'),
                         total('c99.modules.parsed'), total('ir.register.functions')]
            if option:
                phase = 'nasm' if entry.suffix == '.asm' else 'assembly'
                assert total(phase, 'calls') == 1 and total('ir.direct.functions') > 0, records
                assert not any(through_c), records
            else:
                assert all(through_c), records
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
            build(option='ZIRAN_ASM_IR', error=arch + b' line')
            assert image.read_bytes() == saved
        for suffix, reg, branch, ret in [('arm32', 'r', 'b', 'bx lr'),
                                         ('aarch64', 'x', 'b.', 'ret')]:
            entry = root / f'main.{suffix}.s'
            cases = [('mov R0,#8\nmov R1,#1\n1: mul R1,R1,R0\nsub R0,R0,#1\n'
                      'cmp R0,#1\nBgt 1b\nmov R0,R1', 128),
                     ('mov R0,#-1\ncmp R0,#1\nmov R0,#42\nBlt 1f\nmov R0,#3\n'
                      '1: Bhi 2f\nmov R0,#7\n2:', 42),
                     ('mov R0,#13\nmov R1,#7\neor R0,R0,R1\norr R0,R0,#4\n'
                      'and R0,R0,#12\nb 1f\nmov R0,#2\n1:', 12),
                     ('mov R0,#-1\nadd R0,R0,#1\ncmp R0,#0\nBne 1f\nmov R0,#37\n1:', 37)]
            maximum = (1 << (63 if reg == 'x' else 31)) - 1
            cases.extend([
                ('mov R0,#0\nmov R1,#9\n1: add R0,R0,R1\nsubs R1,R1,#1\nBne 1b', 45),
                ('mov R1,#-1\nadds R1,R1,#1\nmov R0,#1\nBhi 1f\nBlo 1f\n'
                 'Bne 1f\nmov R0,#43\n1:', 43),
                ('mov R1,#-1\ncmn R1,#2\nmov R0,#1\nBls 1f\nBlo 1f\nmov R0,#44\n1:', 44),
                (f'mov R1,#{maximum}\nadds R1,R1,#1\nmov R0,#1\nBle 1f\nBhs 1f\n'
                 'mov R0,#46\n1:', 46),
            ])
            if reg == 'x':
                cases.append(('mov x0,#-1\nmov w0,#1\nadd x0,x0,xzr\ncmp x0,#1\n'
                              'b.ne 1f\nmov x0,#53\n1:', 53))
            for body, status in cases:
                body = body.replace('R', reg).replace('B', branch)
                entry.write_text(f'.text\n.globl main\n{ret}\nmain:\n{body}\n{ret}\n')
                for option in ('ZIRAN_ASM_IR', None):
                    actual = build(option=option)
                    assert actual == status, (suffix, body, option, actual, status)
            saved = image.read_bytes()
            entry.write_text(f'main: b missing\n{ret}\n')
            build(option='ZIRAN_ASM_IR', error=b'invalid or unsupported direct assembly')
            assert image.read_bytes() == saved
        print('Direct NASM, GNU x86, ARM32 and AArch64 passed saved execution and failure atomicity')


if __name__ == '__main__':
    main()
