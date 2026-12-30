#!/usr/bin/env python3
"""Exercise numeric type reuse, literal widening and structural member checks."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
# 0 and 108 occupy the same slot in the 1024-entry numeric table. The old
# literal must remain intact after replacement, including across functions.
PROGRAM = '''
const first = 0;
const second = 108;
const third = 0;
const zero: 0 = first;
const other: 108 = second;
const repeat: 0 = third;
let widened = 108;
widened = 4;
function plus(n: number) { return n + 108; }
const result: number = plus(0);
const ok: { absent?: string, toString(): string } = 108;
const lengthOnly: { length: number } = "text";
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'checked.ts'
    for extra in ['', 'const bad: 108 = first;', 'const bad: 0 = second;',
                  'const bad: 108 = widened;', 'const bad: 108 = result;',
                  'const bad: { absent: string, toString(): string } = 108;',
                  'const bad: { toString(): number, absent?: string } = 108;']:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(extra)), (extra, result.stderr[:600])
        if extra:
            assert f'checked.ts:{len(PROGRAM.splitlines()) + 1}:' in result.stderr, result.stderr
print('PASS numeric cache collisions, widening and primitive members')
