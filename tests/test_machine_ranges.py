#!/usr/bin/env python3
"""Check indexes whose range follows from the size of the array they were used for."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdint.h>
#include <stdio.h>
#define ALONE __attribute__((noinline))
/* A counter that starts again: it is -1 only between two turns. */
ALONE uint64_t interpret(uint64_t most) {
  static const unsigned char code[] = {0, 1, 2, 3, 4, 1, 5, 2, 6, 3, 7};
  uint64_t a = 1, b = 7, c = 0, steps = 0;
  for (int at = 0;; at++) {
    steps++;
    switch (code[at]) {
    case 0: a += b; break;
    case 1: b ^= a >> 3; break;
    case 2: a = a * 31 + 7; break;
    case 3: c += a & 255; break;
    case 4: if (a & 1) c++; break;
    case 5: b += c; break;
    case 6: a -= b << 2; break;
    default:
      if (steps > most) return a ^ b ^ c;
      at = -1;
    }
  }
}
/* The array begins 5 elements in front of index 0. */
static int32_t around[11] = {3, 1, -4, 1, -5, 9, -2, 6, -5, 3, 5};
ALONE long walk(int at, int turns) {
  unsigned long sum = 0;
  const int32_t *middle = around + 5;
  while (turns--) {
    int step = middle[at];
    sum = sum * 3 + step + (long)at * 7;
    at += step > 0 ? -1 : 2;
    if (at > 5) at = -5;
    if (at < -5) at = 5;
  }
  return sum;
}
/* The index changes between its use and the next one. */
ALONE long changed(int at, int turns) {
  unsigned long sum = 0;
  while (turns--) {
    int old = around[at];
    at -= 6;
    sum += old * 5 + (long)at;
    at = at < 0 ? at + 9 : at;
  }
  return sum;
}
ALONE long local(int at, int turns) {
  int64_t cells[8] = {0};
  while (turns--) {
    cells[at] += turns;
    at = at * 5 + 3 - (at * 5 + 3) / 8 * 8;
  }
  unsigned long sum = 0;
  for (int i = 0; i < 8; i++) sum = sum * 31 + cells[i];
  return sum;
}
/* The test in front of the load decides, and other ways keep their negative index. */
ALONE long guarded(int at, int turns) {
  unsigned long sum = 0;
  while (turns--) {
    if (at >= 0 && at < 11) sum += around[at];
    sum = sum * 3 + (long)at;
    at = at > 14 ? -9 : at + 2;
  }
  return sum;
}
typedef struct { char tag[3]; int16_t values[6]; int32_t last; } Record;
static Record records[4];
ALONE long fields(int at, int turns) {
  unsigned long sum = 0;
  while (turns--) {
    records[at].values[at + 2] += (int16_t)turns;
    records[at].last -= turns;
    sum += records[at].last + records[at].values[2] + (long)at;
    at = at ? at - 1 : 3;
  }
  return sum;
}
/* Its initializer makes the object longer than its type. */
static struct { int n; int a[]; } longer = {3, {10, -20, 30, 40, 50, 60, 70}};
ALONE long flexible(int at, int turns) {
  unsigned long sum = 0;
  while (turns--) {
    sum = sum * 3 + longer.a[at];
    at += 5;
    sum += (long)(at - 7);
    at = at > 6 ? at - 7 : at;
  }
  return sum;
}
/* The counter is one further when the store happens. */
ALONE int spell(char *to, unsigned number) {
  char text[12];
  int length = 0, k = 0;
  do {
    text[length++] = (char)('a' + number % 26);
    number /= 26;
  } while (number);
  text[length] = 0;
  while (length) to[k++] = text[--length];
  to[k] = 0;
  return k;
}
static char spelled[12];
ALONE int digits(unsigned number) {
  int length = 0;
  do {
    spelled[length++] = (char)('a' + number % 26);
    number /= 26;
  } while (number);
  spelled[length] = 0;
  return length;
}
/* It may be negative after its last use, and it starts again. */
ALONE long down(int at, int turns) {
  unsigned long sum = 0;
  while (turns--) {
    sum = sum * 3 + around[at--];
    sum += (long)at;
    if (at < 0) at = 10;
    sum -= around[at];
    int old = at;
    at -= 9;
    around[old] ^= 1;
    sum += (long)at * 5;
    at = at < 0 ? at + 9 : at;
  }
  return sum;
}
/* This index never wraps, so the 1 belongs into the address. */
ALONE long scaled(const int *a) {
  long sum = 0;
  for (int i = 0; i < 100; i++) sum += a[i * 3 + 1] ^ i;
  return sum;
}
/* These may wrap, and what is added then has to stay an int. */
ALONE long wrapping(int at, int turns) {
  long sum = 0;
  for (int i = 0; i < turns; i++) {
    sum += (long)(int)((unsigned)(at & 65535) * 32768u + 7u);
    sum ^= (long)(int)((unsigned)(i & 1023) * 2097152u + 2147483000u);
    sum += (long)(((unsigned)(at & 255) << 24) + 3u);
  }
  return sum;
}
/* Another value comes in between. */
ALONE long replaced(int at, int turns, const int *next) {
  unsigned long sum = 0;
  while (turns--) {
    int old = at;
    at = old + 1;
    at = next[turns];
    sum = sum * 3 + around[old];
    sum += (long)at;
    at = at < 0 ? 0 : at;
  }
  return sum;
}
int main(void) {
  static const int next[8] = {-3, 5, -1, 10, 2, -100, 0, 7};
  for (unsigned n = 1, k = 0; k < 40; n = n * 7 + 3, k++) {
    char to[16];
    int length = spell(to, n);
    printf("%d %s ", length, to);
    length = digits(n);
    printf("%d %s ", length, spelled);
  }
  static int many[300];
  for (int k = 0; k < 300; k++) many[k] = k * 77 - 5000;
  printf("%ld ", scaled(many));
  for (int at = -70000; at < 70000; at += 997) printf("%ld ", wrapping(at, at & 2047));
  for (int at = 0; at < 11; at++) for (int n = 0; n < 40; n++) printf("%ld ", down(at, n));
  for (int at = 0; at < 11; at++) for (int n = 0; n < 9; n++) printf("%ld ", replaced(at, n, next));
  for (int at = 0; at < 7; at++) for (int n = 0; n < 30; n++) printf("%ld ", flexible(at, n));
  for (int n = 0; n < 300; n++) printf("%llu\n", (unsigned long long)interpret(n));
  for (int at = -5; at <= 5; at++) for (int n = 0; n < 50; n++) printf("%ld ", walk(at, n));
  for (int at = 0; at < 11; at++) for (int n = 0; n < 30; n++) printf("%ld ", changed(at, n));
  for (int at = 0; at < 8; at++) for (int n = 0; n < 50; n++) printf("%ld ", local(at, n));
  for (int at = -30; at < 16; at++) for (int n = 0; n < 40; n++) printf("%ld ", guarded(at, n));
  for (int at = 0; at < 4; at++) for (int n = 0; n < 40; n++) printf("%ld ", fields(at, n));
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-ranges-') as folder:
        root = Path(folder)
        (root / 'ranges.c').write_text(SOURCE)
        # The reference also stops at an index outside of its array.
        subprocess.run(['cc', '-O0', '-fsanitize=undefined,address', '-fno-sanitize-recover', 'ranges.c', '-o',
                        'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'])
        for mode in ('-pie', '-no-pie'):
            subprocess.run([compiler, 'cc', '-O2', mode, 'ranges.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {mode}')
            for name, extends in (('interpret', False), ('digits', False), ('walk', True), ('guarded', True)):
                code = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn',
                                                '--disassemble=' + name, 'got'], cwd=root, text=True)
                if f'<{name}>:' not in code or bool(re.search(r'movsxd +\w+,\w+$', code, re.M)) != extends:
                    raise AssertionError(code)
            code = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn',
                                            '--disassemble=scaled', 'got'], cwd=root, text=True)
            if not re.search(r'\[\w+\+\w+\*4\+0x4\]', code):
                raise AssertionError(code)
    print('PASS counters that start again, scaled, shifted, changed and guarded indexes')


if __name__ == '__main__':
    main()
