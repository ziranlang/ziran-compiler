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
        entry.write_text('''%include "./value.inc"
global _start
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

        def build(*files, error=None, option='ZIRAN_NASM_IR', target='zx', reused=0):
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

            streamed = files if option else ()
            assert total('assembly.stream.units') == len(streamed), records
            assert total('assembly.stream.bytes') == sum(p.stat().st_size for p in streamed), records
            assert total('assembly.includes.reused') == reused, records
            assert total('image.bytes') == image.stat().st_size, records
            assert total('ir.register.functions') == total('encode.lower', 'calls'), records
            through_c = [total('assembly.c99.bytes'), total('c99.lex', 'calls'),
                         total('c99.tokens.lexed'), total('c99.parse', 'calls'),
                         total('c99.modules.parsed'), total('ir.register.functions')]
            if option:
                phase = 'nasm' if entry.suffix == '.asm' else 'assembly'
                assert total(phase, 'calls') == 1 and total('ir.direct.functions') > 0, records
                for stage in ('assembly.inputs', 'assembly.lower', 'assembly.graph'):
                    assert total(stage, 'calls') == 1, records
                assert total('assembly.steps') > 0, records
                assert total('assembly.lower', 'inclusive_ns') >= total('assembly.graph', 'inclusive_ns'), records
                if entry.suffix == '.asm':
                    stages = ['calls', 'reach', 'live', 'layout', 'emit']
                    if total('assembly.graph.rows', 'calls'):
                        stages.extend(['rows', 'setup'])
                    elapsed = total('assembly.graph', 'self_ns')
                    for name in stages:
                        assert total('assembly.graph.' + name, 'calls') == 1, records
                        elapsed += total('assembly.graph.' + name, 'inclusive_ns')
                    assert elapsed == total('assembly.graph', 'inclusive_ns'), records
                assert not any(through_c), records
            else:
                assert not total('assembly.graph', 'calls'), records
                assert all(through_c), records
            subprocess.run([SDK / 'spec/zx-spec/build/zx01-check', image],
                           check=True, timeout=10)
            return subprocess.run([SDK / 'build/ziran-run', image], timeout=10).returncode

        assert build(helper, reused=1) == 37
        # Exercise multiple batches with fresh per-file macro scopes. Empty
        # declarations must not affect the saved image or its source order.
        serial = image.read_bytes()
        padding = [root / f'unit-{i}.asm' for i in range(18)]
        for i, path in enumerate(padding):
            path.write_text(f'%define VALUE {i}\n')
        padding[0].write_bytes(b'')
        padding[8].write_bytes(b'; comment\n' * 27000)
        assert build(*padding, helper, reused=1) == 37
        assert image.read_bytes() == serial
        # Failure after the last pair must also close the worker, even though
        # the linker never calls the graph emitter.
        build(*padding, error=b'unresolved extern: status')
        assert image.read_bytes() == serial
        padding[10].write_bytes(b'; invalid\x00source\n')
        build(*padding, helper, error=b'invalid NASM source')
        assert image.read_bytes() == serial
        padding[10].write_text('%include "missing.inc"\n')
        build(*padding, helper, error=b'source 12 (')
        # An existing directory is not readable source. Defer this failure
        # until earlier statements have been consumed and the worker joined.
        (root / 'not-source.inc').mkdir()
        padding[10].write_text('%include "not-source.inc"\n')
        build(*padding, helper, error=b'source 12 (')
        padding[4].write_text('broken\n')
        build(*padding, helper, error=b'source 6 (')
        assert image.read_bytes() == serial
        for suffix in ('.h', '.lua', '.pyi', '.d.ts'):
            view = Path(str(image) + suffix).read_text()
            assert 'main' in view, view
        assert 'main(): number' in Path(str(image) + '.d.ts').read_text()
        saved = image.read_bytes()
        build(helper, helper, error=b'repeated NASM source')
        build(error=b'status')
        assert image.read_bytes() == saved
        header.write_text('%define VALUE 19\n')
        assert build(helper, reused=1) == 19
        nested = root / 'nested'
        nested.mkdir()
        (nested / 'value.inc').write_text('%define VALUE 41\n')
        other = nested / helper.name
        other.write_text(helper.read_text())
        assert build(other) == 41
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
            cases.extend([
                ('mov R0,#9\nmov R1,#3\ncmp R0,#9\n1: sub R1,R1,#1\ncbnz R1,1b\n'
                 'Bne 2f\ncbz R1,3f\n2: mov R0,#1\n3:', 9),
                (f'mov R1,#{maximum}\nadds R1,R1,#1\nmov R0,#1\nBvc 1f\nBpl 1f\n'
                 'cmp R1,#1\nBmi 1f\nBvc 1f\nmov R0,#54\n1:', 54),
            ])
            cases.extend([
                ('mov R0,#2\nmov R1,#5\nadd R0,R0,R1,lsl #3', 42),
                ('mov R0,#-1\nmov R1,#2\nadds R0,R0,R1,lsr #1\nBne 1f\nBlo 1f\nmov R0,#42\n1:', 42),
                ('mov R0,#42\nmov R1,#84\ncmp R0,R1,lsr #1\nBeq 1f\nmov R0,#1\n1:', 42),
                ('mov R0,#44\nmov R1,#-4\nadd R0,R0,R1,asr #1', 42),
                ('mov R0,#0\nmov R1,#84\norr R0,R0,R1,ror #1', 42),
                ('mov R0,#21\nlsl R0,R0,#3\nlsr R0,R0,#2', 42),
                ('mov R1,#-84\nasr R0,R1,#1', 214),
                ('mov R0,#170\nubfx R0,R0,#2,#6', 42),
                ('mov R1,#168\nsbfx R0,R1,#2,#6', 234),
                ('mov R0,#255\nbfc R0,#1,#6', 129),
                ('mov R0,#194\nmov R1,#74\nbfi R0,R1,#2,#4', 234),
                ('mov R0,#2\nbfi R0,R0,#4,#4', 34),
                ('mov R1,#-85\nmov R0,#2\nsdiv R0,R1,R0', 214),
                ('mov R1,#-85\nmov R2,#-2\nsdiv R0,R1,R2', 42),
                ('mov R0,#85\nmov R1,#2\nudiv R0,R0,R1', 42),
                ('mov R0,#-1\nmov R1,#0\nsdiv R0,R0,R1', 0),
                ('mov R0,#42\nmov R1,#0\nudiv R0,R0,R1', 0),
                ('mov R1,#85\nmov R2,#1\nror R0,R1,R2', 42),
                ('mov R1,#42\nmov R2,#0\nror R0,R1,R2', 42),
            ])
            width = 32 if reg == 'r' else 64
            cases.extend([
                ('mov R0,#0\nclz R0,R0', width),
                ('mov R1,#42\nb 1f\n1: clz R0,R1', width - 6),
                ('mov R0,#42\nrev R0,R0\nclz R0,R0', 2),
                ('mov R1,#42\nrev16 R0,R1\nlsr R0,R0,#8', 42),
                (f'mov R0,#84\nrbit R0,R0\nlsr R0,R0,#{width - 8}', 42),
                ('mov R1,#1\ncmp R1,#1\nrbit R1,R1\nclz R0,R1\nBeq 1f\nmov R0,#5\n1:', 0),
            ])
            # Use unbounded signed arithmetic for V and modular arithmetic for C.
            # Branch to failure on any wrong predicate before checking all bits.
            limit = 1 << (width - 1)
            mask = 2 * limit - 1
            for op in ('adcs', 'sbcs'):
                for x, y in ((0, -1), (0, 0), (limit - 1, 0), (-limit, -1),
                             (-1, -1), (-limit, limit - 1), (limit - 1, -1)):
                    for incoming in (0, 1):
                        sub = op == 'sbcs'
                        exact = x - y - (1 - incoming) if sub else x + y + incoming
                        result = (exact + limit) % (2 * limit) - limit
                        carry = (x & mask) >= (y & mask) + 1 - incoming if sub else (
                            (x & mask) + (y & mask) + incoming > mask)
                        zero, negative, overflow = result == 0, result < 0, exact != result
                        less = negative != overflow
                        tests = [('eq', 'ne', zero), ('lt', 'ge', less), ('le', 'gt', less or zero),
                                 ('hs', 'lo', carry), ('hi', 'ls', carry and not zero),
                                 ('mi', 'pl', negative), ('vs', 'vc', overflow)]
                        checks = '\n'.join(f'B{no if value else yes} 3f' for yes, no, value in tests)
                        cases.append((f'mov R1,#{x}\nmov R2,#{y}\nmov R3,#0\ncmp R3,#{1-incoming}\n'
                                      f'b 1f\n1: {op} R1,R1,R2\nb 2f\n2: {checks}\n'
                                      f'mov R4,#{result}\ncmp R1,R4\nBne 3f\nmov R0,#42\nb 4f\n'
                                      '3: mov R0,#1\n4:', 42))
            cases.extend([
                ('mov R1,#-42\nneg R0,R1', 42),
                ('mov R1,#0\nnegs R0,R1\nBhs 1f\nmov R0,#1\n1:', 0),
                ('mov R1,#21\ncmp R1,#22\nadc R0,R1,R1\nBlo 1f\nmov R0,#1\n1:', 42),
            ])
            if reg == 'x':
                cases.extend([
                    ('mov x1,#-43\ncmp x1,x1\nngc x0,x1', 43),
                    ('mov w1,#0\ncmp w1,#1\nngcs w0,w1\nlsr x0,x0,#32', 0),
                ])
            if reg == 'r':
                cases.extend([
                    ('mov r1,#0\nmov r2,#21\ncmp r1,#0\nrsc r0,r1,r2,lsl #1', 42),
                    ('mov r1,#1\nrsbs r0,r1,#43\nmovlo r0,#1', 42),
                    ('mov r0,#42\ncmp r0,#42\nadcsne r0,r0,#1\nmovne r0,#1', 42),
                    ('mov r1,#84\nmov r2,#0\ncmp r2,#1\nadc r0,r2,r1,rrx', 42),
                    ('mov r0,#43\ncmp r0,#44\nsbc r0,#0', 42),
                    ('mov r1,#40\ncmp r1,#0\nadcs r0,r1,#4,#2\nmovhs r0,#1', 42),
                    ('mov r1,#43\ncmp r1,#44\nsbc r0,r1,#1,#2', 42),
                    ('mov r1,#1\ncmp r1,#1\nrsc r0,r1,#172,#2', 42),
                    ('mov r0,#168,#2\ncmp r0,#42,#0\nmovne r0,#1', 42),
                    ('mov r0,#1,#30\nadd r0,r0,#152,#2', 42),
                ])
                # Shift a bit at a time in the oracle. Check the entire result
                # and both simple and compound carry tests across the join.
                for op in ('lsl', 'lsr', 'asr', 'ror'):
                    for count in (0, 1, 2, 31, 32, 33, 64, 255, 256, 257):
                        for initial in (0, 1):
                            x, c = 0x80000003, initial
                            for _ in range(count & 255):
                                if op == 'lsl':
                                    x, c = x << 1 & 0xffffffff, x >> 31
                                else:
                                    top = x & 0x80000000 if op == 'asr' else (x & 1) << 31 if op == 'ror' else 0
                                    x, c = (x >> 1) | top, x & 1
                            expected = c + 2 * (not c) + 4 * (c and x != 0) + 8 * (not c or x == 0)
                            cases.append((f'mov r0,#0\nmov r1,#0x80000003\nmov r2,#{count}\n'
                                          f'cmp r0,#{1-initial}\nb 1f\n1: {op}s r2,r1,r2\nb 2f\n'
                                          '2: addhs r0,r0,#1\naddlo r0,r0,#2\naddhi r0,r0,#4\n'
                                          f'addls r0,r0,#8\nmov r3,#{x}\ncmp r2,r3\nmovne r0,#255', expected))
                cases.extend([
                    ('mov r0,#21\nasls r0,#1', 42),
                    ('mov r0,#1\nlsls r0,r0,#0\nmovlo r0,#42', 42),
                    ('mov r0,#-1\nlsrs r0,r0,#32\nmovhs r0,#42', 42),
                    ('mov r0,#1\nasrs r0,r0,#32\nmovlo r0,#42', 42),
                    ('mov r0,#-1\ncmp r0,#0\nrrx r0,r0\nlsr r0,r0,#31', 1),
                    ('mov r0,#85\ncmp r0,#86\nb 1f\n1: rrxs r0,r0\nmovlo r0,#1\nmovmi r0,#3', 42),
                    ('mov r0,#84\ncmp r0,#1\nrrxs r0,r0\nmovhs r0,#1\nmovpl r0,#3', 42),
                    ('mov r0,#84\ncmp r0,#84\nrrxsne r0,r0\nmoveq r0,#42', 42),
                    ('mov r1,#84\nmov r0,#0\ncmp r0,#0\nadd r0,r0,r1,rrx\nlsr r0,r0,#31', 1),
                    ('mov r0,#21\nmovs r0,r0,lsl #1\nmovhs r0,#1', 42),
                    ('mov r0,#-1\nmvns r0,r0,lsr #1\nmovhi r0,#42', 42),
                    ('mov r0,#42\nmov r1,#3\ntst r0,r1,lsr #1\nmovlo r0,#1\nmovne r0,#2', 42),
                    ('mov r0,#42\nmov r1,#85\nteq r0,r1,rrx\nmovlo r0,#1\nmovne r0,#2', 42),
                    ('mov r0,#-1\nmov r1,#85\nmov r2,#1\nands r0,r0,r1,lsr r2\nmovlo r0,#1', 42),
                    ('mov r0,#43\nmov r1,#3\nbics r0,r0,r1,lsr #1\nmovlo r0,#1', 42),
                    ('mov r0,#42\ncmp r0,#42\nlslsne r0,r0,#1\nmovne r0,#1\nmovlo r0,#2', 42),
                    ('mov r0,#21\ncmp r0,#21\nlslseq r0,r0,#1\nmoveq r0,#1\nmovhs r0,#2', 42),
                ])
                # Each condition crosses a block boundary. Some require a
                # preserved C or V even if no explicit carry/overflow test is live.
                for setup, carry, overflow in [
                        ('mov r3,#0\ncmp r3,#1', False, False),
                        ('mov r3,#1\ncmp r3,#1', True, False),
                        ('mov r3,#2147483647\nadds r3,r3,#1', False, True),
                        ('mov r3,#-2147483648\ncmp r3,#1', True, True)]:
                    for value in (-1, 0, 1):
                        neg, zero = value < 0, value == 0
                        lt = neg != overflow
                        expected = (zero, not zero, lt, lt or zero, not lt and not zero,
                                    not lt, not carry, not carry or zero, carry and not zero,
                                    carry, neg, not neg, overflow, not overflow)
                        for cc, truth in zip('eq ne lt le gt ge lo ls hi hs mi pl vs vc'.split(), expected):
                            cases.append((f'mov r0,#0\nmov r1,#{value}\nmov r2,#1\n{setup}\n'
                                          f'b 1f\n1: muls r1,r1,r2\nb 2f\n2: mov{cc} r0,#1', int(truth)))
                cases.extend([
                    ('mov r0,#-1\nmov r1,#1\ncmp r1,#0\nmlas r0,r1,r1,r0\nmoveq r0,#42', 42),
                    ('mov r0,#65536\nmov r1,#1\ncmp r1,#0\nmlas r0,r0,r0,r1\nmovne r0,#42', 42),
                    ('mov r2,#65536\numulls r0,r1,r2,r2\nmovne r0,#42', 42),
                    ('mov r2,#-1\nmov r3,#3\nsmulls r0,r1,r2,r3\nmovmi r0,#42', 42),
                    ('mov r0,#-1\nmov r1,#-1\nmov r2,#1\numlals r0,r1,r2,r2\nmoveq r0,#42', 42),
                    ('mov r0,#1\nmov r1,#0\nmov r2,#-1\nsmlals r0,r1,r2,r0\nmoveq r0,#42', 42),
                    ('mov r0,#21\nmov r1,#2\ncmp r1,#2\nmulseq r0,r1\nmoveq r0,#0', 42),
                    ('mov r0,#40\nmov r1,#2\ncmp r0,r0\nb 1f\n1: umlalsne r0,r1,r0,r1\naddeq r0,r0,r1', 42),
                    ('mov r0,#0\ncmp r0,#0\nmovs r0,#4,#2\nmovlo r0,#42', 42),
                    ('mov r0,#0\ncmp r0,#0\nmovs r0,#1\nmovhs r0,#42', 42),
                    ('mov r0,#0\ncmp r0,#1\nmvns r0,#2,#2\nmovhi r0,#42', 42),
                    ('mov r0,#42\ncmp r0,#0\ntst r0,#128\nmovne r0,#1', 42),
                    ('mov r0,#42\nteq r0,#42\nmovne r0,#1', 42),
                    ('mov r0,#42\nands r0,r0,#0\nmoveq r0,#42', 42),
                    ('mov r0,#42\neors r0,r0,r0\nmoveq r0,#42', 42),
                    ('mov r0,#40\norrs r0,r0,#2\nmoveq r0,#1', 42),
                    ('mov r0,#43\nbics r0,r0,#1\nmoveq r0,#1', 42),
                    ('mov r0,#0\norns r0,r0,r0\nmovmi r0,#42', 42),
                    ('.thumb\nmov r0,#42\ncmp r0,#0\ntst r0,#0x01010101\nmovlo r0,#1', 42),
                    ('mov r0,#2\nmov r1,#14\nmov r2,#14\nb 1f\n1: mla r0,r0,r1,r2', 42),
                    ('mov r0,#50\nmov r1,#4\nmov r2,#2\nmls r0,r1,r2,r0', 42),
                    ('mov r0,#-1\nmov r1,#43\numull r0,r1,r0,r1\nmov r0,r1', 42),
                    ('mov r0,#-1\nmov r1,#43\nsmull r1,r0,r0,r1', 255),
                    ('mov r0,#-1\nmov r1,#41\nmov r2,#2\nb 1f\n1: umlal r0,r1,r2,r2\nmov r0,r1', 42),
                    ('mov r0,#1\nmov r1,#43\nmov r2,#-2\nsmlal r0,r1,r2,r0\nmov r0,r1', 42),
                    ('mov r0,#40\nmov r1,#2\ncmp r0,r0\nb 1f\n1: umullne r0,r1,r0,r1\nadd r0,r0,r1', 42),
                    ('mov r0,#7\nmov r1,#6\ncmp r0,r1\nsmullne r0,r1,r0,r1\nmlaeq r0,r0,r0,r1', 42),
                    ('mov r0,#2\nmov r1,#3\nmov r2,#4\n1: umlal r0,r1,r2,r2\nsub r2,r2,#1\ncbnz r2,1b', 32),
                    ('mov r0,#42\nmov r1,#128\ncmp r1,r1\nrev16ne r0,r1\nrevshne r0,r1', 42),
                    ('mov r1,#128\nrevsh r0,r1\nlsr r0,r0,#24', 255),
                    ('mov r1,#127\nrevsh r0,r1\nlsr r0,r0,#24', 0),
                    ('mov r0,#1\nmov r1,#21\nmov r2,#0\nb 1f\n1: add r0,r2,r1,lsl r0', 42),
                    ('mov r1,#21\nmov r0,r1,lsl #1', 42),
                    ('mov r0,#42\nmov r1,#-1\nadd r0,r0,r1,lsr #32', 42),
                    ('mov r0,#21\nmov r1,#257\ncmp r1,#0\nlslne r0,r0,r1\nlsreq r0,r0,#1', 42),
                    ('mov r0,#-1\nmov r1,#32\nlsl r2,r0,r1\nlsr r0,r0,#32\nadd r0,r0,r2', 0),
                    ('mov r0,#-128\nmov r1,#255\nasr r0,r0,r1', 255),
                    ('mov r0,#63\nbic r0,r0,#21', 42),
                    ('mov r1,#-43\ncmp r1,r1\nmvneq r0,r1\nmovne r0,#1', 42),
                    ('mov r1,#-43\norn r0,r0,r1', 42),
                    ('mov r0,#1\nlsl r0,r0,#31\nmov r1,#-1\nsdiv r0,r0,r1\nlsr r0,r0,#31', 1),
                    ('mov r0,#84\nmov r1,#2\ncmp r0,r1\nudivhi r0,r0,r1\nsdivls r0,r0,r1', 42),
                    ('movw r0,#21\ncmp r0,#21\nmovteq r0,#21\nmovtne r0,#0\nadd r0,r0,r0,lsr #16', 42),
                    ('mov r0,#-1\nmovw r0,#65535\nlsr r0,r0,#16', 0),
                    ('mov r0,#42\nmov r1,#3\n1: bfi r0,r1,#16,#16\nsubs r1,r1,#1\nbne 1b\nlsr r0,r0,#16', 1),
                    ('mov r0,#42\ncmp r0,#42\nbfcne r0,#0,#32\nubfxeq r0,r0,#0,#32', 42),
                    ('mov r0,#21\nasl r0,#1', 42),
                    ('mov r0,#5\nmov r1,#4\ncmp r0,#5\n1: addsne r0,r0,#1\n'
                     'addeq r0,r0,#3\nsub r1,r1,#1\ncbnz r1,1b\nmovne r0,#1', 17),
                    ('mov r0,#12\ncmp r0,#12\naddsne r0,r0,#3\nmoveq r1,#7\n'
                     'addeq r0,r0,r1\nmovne r0,#1', 19),
                    ('mov r0,#3\ncmp r0,#3\n1: subseq r0,r0,#1\naddne r0,r0,#9\n'
                     'cmpeq r0,#0\naddgt r0,r0,#3', 14),
                ])
            if reg == 'x':
                # C and V are clear after TST even if CMP set carry first.
                for condition, expected in zip(
                        'eq ne lt le gt ge lo ls hi hs mi pl vs vc'.split(),
                        (0, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1)):
                    cases.append((f'mov w1,#-1\ncmp w1,#1\ntst w1,#0x80000000\ncset x0,{condition}', expected))
                cases.extend([
                    ('mov x1,#6\nmov x2,#7\nmadd x0,x1,x2,xzr', 42),
                    ('mov x0,#50\nmov x1,#4\nmov x2,#2\nb 1f\n1: msub x0,x1,x2,x0', 42),
                    ('mov x0,#-1\nmov w1,#7\nmadd w0,w1,w1,w0\nlsr x0,x0,#32', 0),
                    ('mov x0,#-6\nmov x1,#7\nmneg x0,x0,x1', 42),
                    ('mov x0,#-1\nmov x1,#43\numulh x0,x0,x1', 42),
                    ('mov x0,#-1\nmov x1,#43\nsmulh x0,x0,x1', 255),
                    ('mov x0,#-1\nsmulh x0,x0,x0', 0),
                    ('mov x0,#-1\numulh x0,x0,x0', 254),
                    ('mov x0,#1\nlsl x0,x0,#63\nsmulh x0,x0,x0\nlsr x0,x0,#62', 1),
                    ('mov x0,#-1\nmov x1,#43\numull x0,w0,w1\nlsr x0,x0,#32', 42),
                    ('mov x0,#-1\nmov x1,#43\nsmull x0,w0,w1\nlsr x0,x0,#32', 255),
                    ('mov x0,#-1\nmov x1,#43\nmov x2,#85\nsmaddl x0,w0,w1,x2', 42),
                    ('mov x0,#-1\nmov x1,#42\nmov x2,#42\numaddl x0,w0,w1,x2\nlsr x0,x0,#32', 42),
                    ('mov x0,#-1\nmov x1,#41\nmov x2,#1\nsmsubl x0,w0,w1,x2', 42),
                    ('mov x0,#-1\nmov x1,#42\numsubl x0,w0,w1,xzr\nlsr x0,x0,#32', 214),
                    ('mov x0,#-1\nmov x1,#42\nsmnegl x0,w0,w1\nlsr x0,x0,#32', 0),
                    ('mov x0,#-1\nmov x1,#42\numnegl x0,w0,w1\nlsr x0,x0,#32', 214),
                    ('mov x0,#-1\ncls x0,x0', 63),
                    ('mov x0,#-43\ncls w0,w0', 25),
                    ('mov x0,#42\ncls x0,x0', 57),
                    ('ctz x0,xzr', 64),
                    ('mov w1,#-1\nlsl w1,w1,#31\nctz w0,w1', 31),
                    ('mov x0,#-1\ncnt x0,x0', 64),
                    ('mov w1,#85\ncnt w0,w1', 4),
                    ('mov x0,#-42\nabs x0,x0', 42),
                    ('mov x0,#1\nlsl x0,x0,#63\nabs x0,x0\nlsr x0,x0,#63', 1),
                    ('mov x0,#-1\nabs w0,w0\nlsr x0,x0,#32', 0),
                    ('mov x0,#42\nrev32 x0,x0\nlsr x0,x0,#24', 42),
                    ('mov x0,#42\nrev64 x0,x0\nlsr x0,x0,#56', 42),
                    ('mov x1,#21\nmov x0,#1\nb 1f\n1: extr x0,x1,x0,#63', 42),
                    ('mov x0,#42\nextr x0,xzr,x0,#0', 42),
                    ('mov w0,#21\nmov w1,#1\nlsl w1,w1,#31\nextr w0,w0,w1,#31', 43),
                    ('mov x1,#21\nmvn x0,x1,lsl #1', 213),
                    ('mov x1,#-1\nmvn w0,wzr\nlsr x0,x0,#32', 0),
                    ('mov x0,#63\nmov x1,#21\ncmp x1,x1\nbic x0,x0,x1\nb.eq 1f\nmov x0,#1\n1:', 42),
                    ('mov x1,#-43\norn x0,xzr,x1', 42),
                    ('mov w1,#21\nmov w0,#-1\neon w0,w0,w1,ror #31', 42),
                    ('mov x1,#-1\ncmp x1,x1\nbics xzr,x1,x1\nb.ne 1f\nb.hs 1f\nmov x0,#42\n1:', 42),
                    ('mov w1,#-1\nbics w0,w1,wzr\ncset x0,mi', 1),
                    ('mov x0,#42\ntst x0,#1\nb.eq 1f\nmov x0,#1\n1:', 42),
                    ('mov x0,#-1\nands w0,w0,#15\nlsr x0,x0,#32', 0),
                    ('mov x0,#-1\nmov x1,#21\nands x0,x0,x1,ror #63\nb.gt 1f\nmov x0,#1\n1:', 42),
                    ('mov x0,#-1\nmov x1,#1\ntst x0,x1,lsl #63\ncset x0,mi', 1),
                    ('mov x0,#42\nands xzr,x0,xzr\nb.eq 1f\nmov x0,#1\n1:', 42),
                    ('mov x0,#44\nmov w1,#255\nadd x0,x0,w1,sxtb #1', 42),
                    ('mov x1,#-1\nmov x2,#0\nadd x0,x2,w1,uxtb\nlsr x0,x0,#8', 0),
                    ('mov w1,#65535\nmov x2,#0\nadd x0,x2,w1,sxth #4\nlsr x0,x0,#60', 15),
                    ('mov x1,#-1\nmov x2,#0\nsub x0,x2,w1,uxth\nasr x0,x0,#16', 255),
                    ('mov w1,#-1\nmov x2,#0\nadd x0,x2,w1,uxtw #4\nlsr x0,x0,#32', 15),
                    ('mov x0,#4\nmov w1,#-1\nadds x0,x0,w1,sxtw #2\nb.ne 1f\nb.lo 1f\nmov x0,#42\n1:', 42),
                    ('mov x0,#-2\nmov w1,#255\ncmp x0,w1,sxtb #1\ncset x0,eq', 1),
                    ('mov x1,#21\nmov x2,#0\nadd x0,x2,x1,sxtx #1', 42),
                    ('mov x1,#21\nmov x2,#0\nadd x0,x2,x1,uxtx #1', 42),
                    ('mov w1,#128\nsxtb w0,w1\nlsr x0,x0,#24', 255),
                    ('mov w1,#32768\nsxth x0,w1\nlsr x0,x0,#48', 255),
                    ('mov w1,#-1\nsxtw x0,w1\nlsr x0,x0,#32', 255),
                    ('mov w1,#-1\nuxtw x0,w1\nlsr x0,x0,#32', 0),
                    ('mov w1,#-1\nuxth w0,w1\nlsr w0,w0,#12', 15),
                    ('mov w1,#-1\nuxtb w0,w1\nlsr w0,w0,#4', 15),
                    ('mov x1,#0\nadd x0,x1,#1,lsl #12\nlsr x0,x0,#12', 1),
                    ('mov x0,#-1\nadd w0,w0,w0,lsl #1\nlsr x0,x0,#32', 0),
                    ('mov x0,#1\nlsl x0,x0,#63\nmov x1,#-1\nsdiv x0,x0,x1\nlsr x0,x0,#63', 1),
                    ('mov x0,#-85\nmov w1,#2\nsdiv w0,w0,w1\nlsr x0,x0,#32', 0),
                    ('mov x0,#-1\nmov x1,#2\nudiv x0,x0,x1\nlsr x0,x0,#62', 1),
                    ('mov x0,#42\nsdiv x0,x0,xzr', 0),
                    ('movz x0,#21,lsl #48\nb 1f\n1: movk x0,#21\nadd x0,x0,x0,lsr #48', 42),
                    ('movn x0,#0\nmovk x0,#42,lsl #32\nlsr x0,x0,#32', 42),
                    ('movn w0,#213\nlsr x1,x0,#32\nadd x0,x0,x1', 42),
                    ('mov x0,#-1\nmovk w0,#42,lsl #16\nlsr x0,x0,#32', 0),
                    ('mov x0,#-1\nmov x1,#168\nbfxil x0,x1,#2,#6', 234),
                    ('mov x0,#-1\nmov x1,#42\nbfm x0,x1,#0,#63', 42),
                    ('mov w0,#2\nmov w1,#10\nbfm w0,w1,#30,#3', 42),
                    ('mov x1,#85\nubfm x0,x1,#1,#6', 42),
                    ('mov x1,#21\nubfiz x0,x1,#1,#5', 42),
                    ('mov x1,#21\nsbfiz x0,x1,#1,#5', 234),
                    ('mov x1,#21\nsbfm x0,x1,#63,#4', 234),
                    ('mov x0,#-1\nbfc x0,#0,#64', 0),
                    ('mov x1,#1\nlsl x1,x1,#63\nsbfx x0,x1,#63,#1', 255),
                    ('mov x0,#21\nmov x1,#65\nlslv x0,x0,x1', 42),
                    ('mov w0,#84\nmov w1,#33\nlsrv w0,w0,w1', 42),
                    ('mov x0,#-84\nmov x1,#65\nasrv x0,x0,x1', 214),
                    ('mov w0,#21\nmov w1,#63\nrorv w0,w0,w1', 42),
                    ('mov x0,#-1\nlsl w0,w0,#31\nlsr x0,x0,#32', 0),
                    ('mov x1,#-1\nmov w0,#1\ntbz x1,#63,1f\ntbnz w1,#31,2f\n'
                     '1: ret\n2: mov w1,#2\ntbnz x1,#32,3f\nmov x0,#58\n3:', 58),
                    ('mov x0,#-1\ncmp x0,#0\ncset w0,mi\ncsetm x1,lt\n'
                     'cneg x2,x1,ne\ncinc x2,x2,pl\ncinv x1,x1,vs\n'
                     'csel x0,x0,x1,lt\nadd x0,x0,x2\nsub x0,x0,x1', 3),
                    ('mov w0,#9\ncmp w0,#8\ncsinc w1,wzr,w0,eq\ncsinv w2,wzr,wzr,lo\n'
                     'csneg w3,w0,w1,ne\nsub w0,w1,w2\nadd w0,w0,w3', 20),
                ])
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
