#!/usr/bin/env python3
"""Check ordered pairs of scalar loop iterations against the host compiler."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <limits.h>
#include <stdio.h>
#define LOOP(NAME, T, FIRST, END, QUAL) \
__attribute__((noinline)) unsigned NAME(QUAL unsigned *a, int n) { \
  T i = FIRST; \
  for (; i < (END); ++i) { \
    unsigned x = a[((unsigned)i - 1) & 15] + (unsigned)i; \
    a[(unsigned)i & 15] ^= (x << 9) | (x >> 23); \
  } \
  return (unsigned)i; \
}
LOOP(even, unsigned, 3, 99, )
LOOP(odd, unsigned, 3, 100, )
LOOP(negative, int, -57, -13, )
LOOP(cross, int, -19, 19, )
LOOP(limit, unsigned, UINT_MAX - 64, UINT_MAX, )
LOOP(high, int, INT_MAX - 32, INT_MAX, )
LOOP(small, int, 3, 5, )
LOOP(dynamic, int, -3, n, )
LOOP(start, int, n, 64, )
LOOP(ordered, int, 0, 96, volatile)
int main(void) {
  unsigned a[16] = {1, 3, 7, 17};
  for (int n = -8; n < 70; ++n) {
#define CHECK(NAME) printf("%u ", NAME(a, n));
    CHECK(even) CHECK(odd) CHECK(negative) CHECK(cross) CHECK(limit)
    CHECK(high) CHECK(small) CHECK(dynamic) CHECK(start) CHECK(ordered)
    for (int k = 0; k < 16; ++k) printf("%u ", a[k]);
    puts("");
  }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-turns-') as folder:
        root = Path(folder)
        (root / 'loops.c').write_text(SOURCE)
        subprocess.run(['cc', '-O0', 'loops.c', '-o', 'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'])
        for mode in ('-pie', '-no-pie'):
            subprocess.run([compiler, 'cc', '-O2', mode, 'loops.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong loop result with {mode}')
            for name, turns in [('even', 2), ('odd', 1), ('small', 1), ('ordered', 1)]:
                code = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn',
                                                '--disassemble=' + name, 'got'], cwd=root, text=True)
                if len(re.findall(r'\brol[l]?\s', code)) != turns:
                    raise AssertionError(code)
    print('PASS ordered scalar loops, signed and unsigned limits, variable bounds and volatile accesses')


if __name__ == '__main__':
    main()
