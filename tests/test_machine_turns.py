#!/usr/bin/env python3
"""Check paired and fully expanded scalar loops against the host compiler."""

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
LOOP(few, int, -3, 2, )
LOOP(near, unsigned, UINT_MAX - 4, UINT_MAX, )
LOOP(near_signed, int, INT_MAX - 3, INT_MAX, )
LOOP(large, int, 0, 9, )
LOOP(dynamic, int, -3, n, )
LOOP(start, int, n, 64, )
LOOP(ordered, int, 0, 96, volatile)
LOOP(short_ordered, int, 0, 5, volatile)

typedef struct { double x, y, z; } Point;
__attribute__((noinline)) double advance(Point *a, const Point *b, double scale) {
  double total = 0;
  for (int i = 0; i < 5; ++i) {
    a[i].x += b[i].y * scale;
    a[i].y -= b[i].x * scale;
    total += a[i].x;
  }
  return total;
}
int main(void) {
  unsigned a[16] = {1, 3, 7, 17};
  for (int n = -8; n < 70; ++n) {
#define CHECK(NAME) printf("%u ", NAME(a, n));
    CHECK(even) CHECK(odd) CHECK(negative) CHECK(cross) CHECK(limit)
    CHECK(high) CHECK(small) CHECK(few) CHECK(near) CHECK(near_signed)
    CHECK(large) CHECK(dynamic) CHECK(start) CHECK(ordered) CHECK(short_ordered)
    for (int k = 0; k < 16; ++k) printf("%u ", a[k]);
    Point p[7];
    for (int i = 0; i < 7; i++) p[i] = (Point){i + n, i - n, 0};
    for (int delta = 0; delta < 3; delta++) {
      double sum = advance(p + 1, p + delta, 0.125);
      printf("%a ", sum);
      for (int i = 0; i < 7; i++) printf("%a %a ", p[i].x, p[i].y);
    }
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
            for name, turns in [('even', 2), ('odd', 1), ('small', 2), ('few', 5),
                                ('large', 1), ('ordered', 1), ('short_ordered', 1)]:
                code = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn',
                                                '--disassemble=' + name, 'got'], cwd=root, text=True)
                if len(re.findall(r'\brol[l]?\s', code)) != turns:
                    raise AssertionError(code)
            code = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn',
                                            '--disassemble=advance', 'got'], cwd=root, text=True)
            if '<advance>:' not in code or re.search(r'\bj(?!mp)[a-z]+\s', code):
                raise AssertionError(code)
    print('PASS scalar turns, overlapping records, signed and unsigned limits, variable bounds and volatile accesses')


if __name__ == '__main__':
    main()
