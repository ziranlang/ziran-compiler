"""Check section lookup cost and isolation with a Voyager-sized directory."""
import os
import subprocess
from pathlib import Path


def check_regions(run, writer, work):
    root = Path(__file__).resolve().parents[3]
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    sources = [work / f'region-{i}.asm' for i in range(110)]
    for i, source in enumerate(sources):
        kind = 'data' if i % 2 else 'rodata'
        source.write_text(f'global l{i}\nsection .{kind}\nl{i}: dd {i + 1}\n')
    entry, image = work / 'regions.asm', work / 'regions.zx'
    imports = ''.join(f'extern l{i}\n' for i in range(len(sources)))
    start = 'global main\n' + imports + 'main: '
    loads = ''.join(f'lea rsi,[rel l{i}]\nadd eax,[rsi]\n' for i in range(len(sources)))
    entry.write_text(start + 'xor eax,eax\n' + loads + 'mov [rsi],eax\nmov eax,[rsi]\nret\n')
    counts = []
    for mode in ('8', '12'):
        result = run(writer, '1', image, mode, entry, *sources, capture_output=True, env=env)
        assert int(result.stdout) == sum(range(1, 111)), result
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        counts.append(int(result.stderr))
    assert counts[0] < 4000 and counts[1] < 1100, counts
    print('110 linked data sections, plain and compact IR values', counts, flush=True)
    # A high-word alias, write to constant bytes, or access crossing a section
    # must be rejected before an input call can consume bytes.
    for address, adjust, length, expected in ((0, '', 1, 242), (1, '', 5, 242),
                                             (109, 'mov rax,4294967296\nadd rsi,rax\n', 1, 242),
                                             (109, '', 4, 4)):
        entry.write_text(start + f'lea rsi,[rel l{address}]\n' + adjust +
                         f'mov edi,0\nmov edx,{length}\nmov eax,0\nsyscall\n'
                         'mov edi,eax\nmov eax,60\nsyscall\n')
        for mode in ('2', '6'):
            run(writer, '1', image, mode, entry, *sources, env=env)
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
            result = subprocess.run(['build/ziran-run', image], input=b'abcd', capture_output=True,
                                    timeout=10, env=env, cwd=root)
            assert result.returncode == expected, (address, mode, result)
    entry.write_text(start + 'mov edi,-100\nlea rsi,[rel name]\nxor edx,edx\nxor r10d,r10d\n'
                     'mov eax,257\nsyscall\nmov edi,eax\nmov eax,60\nsyscall\n'
                     f'section .rodata\nname: db "{sources[-1]}",0\n')
    for mode in ('2', '6'):
        run(writer, '1', image, mode, entry, *sources, env=env)
        run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
        result = subprocess.run(['build/ziran-run', image], capture_output=True,
                                timeout=10, env=env, cwd=root)
        assert result.returncode == 3, (mode, result)
    # Text literals start above INT32_MAX. A fixed address must survive
    # relocation, with the same bounds and write checks as ordinary data.
    for op, expected in (('mov eax,[rel .pool]', 42), ('mov eax,[rel .pool+1]', None),
                         ('mov [rel .pool],eax', None), ('lock inc dword [rel .pool]', None)):
        entry.write_text(f'global main\nmain: {op}\nret\n.pool: db 42,0,0,0\n')
        for layout in (0, 4):
            mode = str(layout | (2 if expected is None else 0))
            result = run(writer, '1', image, mode, entry, capture_output=True, env=env)
            run('spec/zx-spec/build/zx01-check', image, stdout=subprocess.PIPE)
            if expected is not None:
                assert int(result.stdout) == expected, (op, mode, result)
            else:
                trap = subprocess.run(['build/ziran-run', image], cwd=root, env=env,
                                      capture_output=True, timeout=5)
                assert trap.returncode == 1 and b'trap: memory access out of range' in trap.stderr, (op, mode, trap)
    # Truncating a 64-bit register sum would silently alias the pool.
    entry.write_text('global main\nmain: mov rsi,4294967296\nmov eax,[rsi+.pool]\n'
                     'ret\n.pool: db 42,0,0,0\n')
    rejected = subprocess.run([writer, '1', image, '2', entry], cwd=root, env=env,
                              capture_output=True, timeout=5)
    assert rejected.returncode == 1 and b'displacement out of range' in rejected.stderr, rejected
