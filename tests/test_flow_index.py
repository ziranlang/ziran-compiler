#!/usr/bin/env python3
"""Check shared flow history across branches and changes of receiver and key."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / 'flow.ts'
    for count in (63, 64, 65, 256):
        pad = ''.join(f'let x{i}: number = {i};\n' for i in range(count))
        for change, valid in [('', True), ('a = [1];', False), ('k = 1;', False)]:
            src.write_text('function f(a: (string | number)[], k: number) {\n'
                           'if (typeof a[k] === "string") {\n' + pad + change +
                           '\nconst text: string = a[k];\n} }\n')
            result = subprocess.run([ROOT / 'build/ziran-compile', 'build', src,
                                     '-o', src.with_suffix('.zx')], capture_output=True,
                                    text=True, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
            assert result.returncode == int(not valid), (count, change, result.stderr[:500])
        src.write_text('function g(flag: boolean) { let x: string | number = 1;\n'
                       'if (flag) { x = "yes";\n' + pad +
                       'const text: string = x; } else { const num: number = x; } }')
        subprocess.run([ROOT / 'build/ziran-compile', 'build', src, '-o', src.with_suffix('.zx')],
                       check=True, env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
print('PASS flow index across branches, receiver writes and key writes')
