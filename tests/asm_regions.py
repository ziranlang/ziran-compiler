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
    assert counts[0] < 10000 and counts[1] < 1100, counts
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
