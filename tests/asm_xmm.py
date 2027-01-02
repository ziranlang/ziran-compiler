"""Exercise scalar SSE lane rules, flags and conversions against native NASM."""
import os
from pathlib import Path
import struct
import subprocess


def check_xmm(writer, work):
    root = Path(__file__).resolve().parents[3]
    env = os.environ.copy()
    env.pop('ZIRAN_TEST_ASM_COMPACT', None)
    source, obj, native, image = (work / ('xmm.' + ext) for ext in ('asm', 'o', 'exe', 'zx'))
    cases = [
        'mov r8d,21\ncvtsi2sd xmm14,r8d\nmovaps xmm13,xmm14\naddsd xmm13,xmm14\ncvttsd2si r9d,xmm13\nmov eax,r9d',
        'mov edx,21\nmovd xmm15,edx\nmovdqa xmm11,xmm15\npaddd xmm11,xmm15\nmovd r8d,xmm11\nmov eax,r8d',
        'xorpd xmm0,xmm0\nmov eax,21\ncvtsi2sd xmm1,eax\naddsd xmm0,xmm1\nmulsd xmm0,[rel two]\ncvttsd2si eax,xmm0',
        'movsd xmm0,[rel two]\nmovsd [rsp-8],xmm0\nmov eax,84\ncvtsi2sd xmm0,eax\ndivsd xmm0,[rsp-8]\ncvttsd2si rax,xmm0',
        'mov eax,1764\ncvtsi2ss xmm0,eax\nsqrtss xmm1,xmm0\ncvtss2sd xmm2,xmm1\ncvtsd2ss xmm3,xmm2\ncvttss2si eax,xmm3',
        'mov eax,-21\ncvtsi2ss xmm1,eax\nmovss [rsp-4],xmm1\nmovss xmm2,[rsp-4]\naddss xmm1,xmm2\nxorps xmm2,xmm2\nsubss xmm2,xmm1\ncvttss2si eax,xmm2',
        'mov rax,0x2a00000000\nmovq xmm0,rax\npxor xmm1,xmm1\nmovss xmm0,xmm1\nmovq rax,xmm0\nshr rax,32',
        'mov rax,-1\nmovq xmm0,rax\nmovss xmm0,[rel two]\nmovq rax,xmm0\nshr rax,32\nadd eax,42',
        'mov eax,21\nmovd xmm1,eax\nmovaps xmm0,xmm1\npand xmm0,xmm1\npor xmm1,xmm0\nmovd eax,xmm1\nadd eax,eax',
        'movsd xmm2,[rel two]\nsubsd xmm2,xmm2\nminsd xmm2,[rel negative_zero]\nmovq rax,xmm2\nshr rax,63\nadd eax,41',
        'movsd xmm0,[rel nan]\nmaxsd xmm0,[rel two]\ncvttsd2si eax,xmm0\nadd eax,40',
        'cvttsd2si eax,[rel nan]\nshr eax,31\nadd eax,41',
        'cvttsd2si rax,[rel huge]\nshr rax,63\nadd eax,41',
        'mov rax,-84\ncvtsi2sd xmm0,rax\ndivsd xmm0,[rel two]\ncvttsd2si rax,xmm0\nneg eax',
    ]
    for value, expected in [(42.5, 42), (41.5, 42), (-42.5, -42), (-41.5, -42), (0.5, 0), (-0.5, 0)]:
        for fmt, op, reg, mov in [('d', 'cvtsd2si', 'rax', 'movq'), ('f', 'cvtss2si', 'eax', 'movd')]:
            bits = int.from_bytes(struct.pack('<' + fmt, value), 'little')
            cases.append(f'mov {reg},{bits}\n{mov} xmm2,{reg}\n{op} {reg},xmm2\nadd eax,{42-expected}')
    cases.extend(['cvtsd2si eax,[rel nan]\nshr eax,31\nadd eax,41',
                  'cvtsd2si rax,[rel huge]\nshr rax,63\nadd eax,41'])
    numeric = len(cases)
    for a, b in [('nan', 'two'), ('two', 'nan'), ('two', 'two'), ('negative_zero', 'two'), ('two', 'negative_zero')]:
        for cc in ('a', 'ae', 'b', 'be', 'e', 'ne', 'p', 'np', 'g', 'le', 'o', 's'):
            cases.append(f'movsd xmm0,[rel {a}]\nucomisd xmm0,[rel {b}]\nset{cc} al\nmovzx eax,al')
    for i, body in enumerate(cases):
        text = ('global main\nmain: ' + body + '\nret\nsection .rodata\ntwo: dq 0x4000000000000000\n'
                'negative_zero: dq 0x8000000000000000\nnan: dq 0x7ff8000000000012\nhuge: dq 0x43e0000000000000\n')
        source.write_text(text)
        subprocess.run(['nasm', '-f', 'elf64', source, '-o', obj], check=True, timeout=10)
        subprocess.run([env.get('CC', 'cc'), '-Wl,-z,noexecstack', obj, '-o', native], check=True, timeout=10)
        expected = subprocess.run([native.resolve()], timeout=5).returncode
        assert expected == 42 if i < numeric else expected in (0, 1), (text, expected)
        for mode in ('0', '4'):
            result = subprocess.run([writer, '1', image, mode], cwd=root, env=env, input=text.encode(),
                                    stdout=subprocess.PIPE, timeout=10, check=True)
            assert int(result.stdout) == expected, (text, mode, expected, result)
            subprocess.run(['spec/zx-spec/build/zx01-check', image], cwd=root, check=True,
                           stdout=subprocess.PIPE, timeout=10)
            subprocess.run(['build/ziran-run', image], cwd=root, check=True, timeout=10)
    print(len(cases), 'native SSE cases passed both graph layouts')
