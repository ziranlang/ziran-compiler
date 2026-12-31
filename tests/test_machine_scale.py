#!/usr/bin/env python3
"""Compare scaled index arithmetic and struct accesses with the host C compiler."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdio.h>
typedef struct { double x, y, z; } Point;
__attribute__((noinline)) double sum(const Point *points, unsigned n) {
  double s = 0;
  for (unsigned i = 0; i < n; i++) s += points[i].y;
  return s;
}
__attribute__((noinline)) long negative(const Point *p, int i) {
  return (long)p[i].x;
}
__attribute__((noinline)) unsigned long reuse(unsigned a) {
  unsigned long n = (unsigned)(a + 9);
  return (n * 37) ^ (n >> 1);
}
__attribute__((noinline)) unsigned long incoming(unsigned a) {
  return (unsigned long)a * 37;
}
__attribute__((noinline)) int append(char *a, int i, int n) {
  for (int k = 0; k < n; k++) a[i++] = k + 2;
  return i;
}
__attribute__((noinline)) int both(char *a, int i, int n) {
  int total = 0;
  for (int k = 0; k < n; k++) { int old = i++; a[old] = k; total += old; }
  return total;
}
int main(void) {
  char a[96] = {0};
  for (int i = -32; i < 32; i++) {
    printf("%d ", append(a + 32, i, 32));
    for (int j = 0; j < 96; j++) printf("%d", a[j]);
    printf(" %d\n", both(a + 32, i, 32));
  }

  Point p[37];
  for (int i = 0; i < 37; i++) { p[i].x = i - 9; p[i].y = 1.0 / (i + 1); }
  for (int i = 0; i <= 37; i++) {
    unsigned a = 0xffffffffu - i * 123456789u;
    printf("%a %ld %lu %lu\n", sum(p, i), negative(p + 36, -(i % 37)), reuse(a), incoming(a));
  }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-scale-') as folder:
        root = Path(folder)
        (root / 'scale.c').write_text(SOURCE)
        for command, name in ((['cc', '-O0'], 'host'), ([compiler, 'cc', '-O2'], 'ziran')):
            subprocess.run([*command, 'scale.c', '-o', name], cwd=root, check=True)
        assert subprocess.check_output([root / 'host']) == subprocess.check_output([root / 'ziran'])
        code = subprocess.check_output(['objdump', '-d', '-Mintel', '--disassemble=sum', 'ziran'],
                                       cwd=root, text=True)
        if not re.search(r'\bimul\s+(\w+),(?!\1,)\w+,0x18\b', code):
            raise AssertionError(code)
        code = subprocess.check_output(['objdump', '-d', '-Mintel', '--disassemble=append', 'ziran'],
                                       cwd=root, text=True)
        # Widen the incoming signed index directly before incrementing it.
        if not re.search(r'\bmovsxd\s+\w+,esi\b', code):
            raise AssertionError(code)
    print('PASS post-incremented and scaled indices, signed offsets and reused conversions')


if __name__ == '__main__':
    main()
