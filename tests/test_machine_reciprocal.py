#!/usr/bin/env python3
"""Check constant unsigned division against variable division in a host C caller."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

DIVISORS = [7, 14, 26, 28, 42, 56, 62, 70, 84, 112, 168, 224, 1234, 65534, 100000,
            0x40000000, 0x70000000, 0x80000002, 0xfffffff0, 0xfffffffe, 0xffffffff]
CALLER = '''
static int check(unsigned x, unsigned d, unsigned (*divide)(unsigned, unsigned *)) {
  unsigned r;
  unsigned q = divide(x, &r);
  return q != x / d || r != x % d;
}
static int exercise(unsigned d, unsigned (*divide)(unsigned, unsigned *)) {
  unsigned x = 17;
  for (unsigned i = 0; i < 65536; ++i) {
    x = x * 1664525u + 1013904223u;
    unsigned multiple = (x / d) * d;
    if (check(i, d, divide) || check(~i, d, divide) || check(x, d, divide) ||
        check(multiple - 1, d, divide) || check(multiple, d, divide) ||
        check(multiple + 1, d, divide)) return 1;
  }
  return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-reciprocal-') as folder:
        root = Path(folder)
        functions, calls = [], []
        for i, d in enumerate(DIVISORS):
            signature = f'unsigned by{d}(unsigned x, unsigned *r)'
            functions.append(f'{signature} {{ *r = x % {d}u; return x / {d}u; }}')
            calls.append(f'{signature}; if (exercise({d}u, by{d})) return {i + 1};')
        (root / 'divide.c').write_text('\n'.join(functions))
        (root / 'main.c').write_text(CALLER + 'int main(void) {\n' + '\n'.join(calls) + '\nreturn 0; }\n')
        subprocess.run([compiler, 'cc', '-O2', '-c', 'divide.c', '-o', 'divide.o'], cwd=root, check=True)
        subprocess.run(['cc', '-std=c99', '-O0', 'main.c', 'divide.o', '-o', 'check'], cwd=root, check=True)
        subprocess.run([root / 'check'], check=True)
        for d in (28, 42, 100000):
            code = subprocess.check_output(['objdump', '-d', '-Mintel', f'--disassemble=by{d}', 'divide.o'],
                                           cwd=root, text=True)
            if re.search(r'\b(mul|div|movabs)\b', code) or not re.search(r'\bimul\b', code):
                raise AssertionError(code)
    print(f'PASS quotient and remainder for {len(DIVISORS)} divisors')


if __name__ == '__main__':
    main()
