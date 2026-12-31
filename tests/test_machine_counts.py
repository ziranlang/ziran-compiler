#!/usr/bin/env python3
"""Check conditional integer counters against the host, including switch joins."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


SOURCE = r'''
#include <limits.h>
#include <stdio.h>
#define KEEP __attribute__((noinline))
KEEP unsigned long low(unsigned long x, unsigned long n) {
  if (x & 1) ++n;
  return n;
}
KEEP unsigned down(unsigned x, unsigned n) {
  if (x & 1) --n;
  return n;
}
KEEP unsigned above(int x, unsigned n) {
  if (x > -3) ++n;
  return n;
}
KEEP unsigned different(unsigned x, unsigned n, unsigned other) {
  if (x & 1) n = other + 1;
  if (x & 4) ++n;
  if (x & 2) n += 3;
  if (x) --n;
  return n;
}
KEEP unsigned dispatch(const unsigned char *p, int end, unsigned n, unsigned x) {
  for (int i = 0; i < end; ++i) {
    switch (p[i]) {
    case 0: x = x * 33 + i; break;
    case 1: if (x & 1) n++; break;
    case 2: x += n; break;
    case 3: n ^= x; break;
    default: n += 9;
    }
  }
  return n;
}
KEEP void side_effects(volatile unsigned *n, unsigned x) {
  if (x & 1) ++*n;
}
int main(void) {
  unsigned char code[79];
  for (int i = 0; i < 79; ++i) code[i] = (i ^ (i >> 3)) % 5;
  for (int i = -512; i <= 512; ++i) {
    unsigned x = (unsigned)i, n = x * 98765431u;
    volatile unsigned stored = n;
    side_effects(&stored, x);
    printf("%lu %lu %u %u %u %u %u %u\n", low(x, n), low(x, ULONG_MAX),
           down(x, 0), above(i, UINT_MAX), different(x, n, x),
           dispatch(code, x % 80, n, x), dispatch(code, 79, n, ~x), stored);
  }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-counts-') as folder:
        root = Path(folder)
        (root / 'counts.c').write_text(SOURCE)
        subprocess.run(['cc', '-O0', 'counts.c', '-o', 'host'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'host'])
        for mode in ('-pie', '-no-pie'):
            subprocess.run([compiler, 'cc', '-O2', mode, 'counts.c', '-o', 'counts'],
                           cwd=root, check=True)
            assert subprocess.check_output([root / 'counts']) == expected, mode
            for name in ('low', 'down', 'above'):
                body = subprocess.check_output(['objdump', '-d', '--disassemble=' + name,
                                                root / 'counts'], text=True)
                assert f'<{name}>:' in body, body
                assert not re.search(r'\bj(?!mp)[a-z]+\s', body), body
    print('Conditional counters matched the host on 1,025 inputs in PIE and fixed builds.')


if __name__ == '__main__':
    main()
