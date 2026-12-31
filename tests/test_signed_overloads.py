#!/usr/bin/env python3
"""Negative numeric arguments must select a compatible overload before checking."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SOURCE = '''
interface Formatter {
  append(text: string, start: number, end: number): string;
  append(value: number, width: number, pad?: number): number;
  tag(value: 42): string;
  tag(value: -42): number;
}
export function check(f: Formatter) {
  const tag: number = f.tag(-42);
  const positive: string = f.tag(42);
  const converted: number = f.append(-42 | 0, 4, 95);
  const difference: number = f.append(0 - 42, 4, 95);
  const joined: string = f.append("a" + "b", 0, 1);
  const short: number = f.append(-42, 4);
  const padded: number = f.append(-2147483648, 0, 95);
  const wide: number = f.append(-12345678901, 18, 95);
}
'''
with tempfile.TemporaryDirectory() as work:
    src = Path(work) / 'overloads.ts'
    for argument, error in [('-42', None), ('-43', 'TS2769')]:
        src.write_text(SOURCE.replace('f.tag(-42)', f'f.tag({argument})'))
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', src],
                                capture_output=True, text=True,
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)))
        assert result.returncode == int(bool(error)), result.stderr[:500]
        if error:
            assert error in result.stderr, result.stderr[:500]
print('PASS signed literal overload selection and rejection')
