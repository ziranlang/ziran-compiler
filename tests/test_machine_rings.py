#!/usr/bin/env python3
"""Check loops that go around in small tables, whose rounds are written out.

    python3 src/compiler/tests/test_machine_rings.py --compiler PATH/ziran-compile

GCC -O0 is the reference. tools/random_rings.py makes any number of further programs.
"""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ALONE __attribute__((noinline))
static uint32_t rotate(uint32_t x, int n) { return x << n | x >> (32 - n); }

/* The eight entries stay in registers. */
ALONE uint32_t mix(uint32_t n) {
  uint32_t state[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  for (uint32_t i = 0; i < n; i++) {
    uint32_t a = state[i & 7], b = state[(i + 3) & 7];
    a += rotate(b, 7) ^ (b >> 3); state[i & 7] = rotate(a, 13) + (a & ~b) + i;
  }
  return state[0] ^ state[5] * 3 ^ state[7] * 5;
}
/* So do these, between pointers that cannot lead there. */
ALONE double delay(const double *x, double *y, int n) {
  double line[4] = {0}, sum = 0;
  for (int i = 0; i < n; i++) { line[i & 3] = x[i]; y[i] = 0.5 * line[(i - 1) & 3] + 0.25 * line[(i + 1) & 3]; sum += y[i]; }
  return sum + line[2];
}
/* Too many entries for the registers, but their places are known. The loop does not begin with 0. */
ALONE void words(uint32_t *h, uint32_t *w, int end) {
  uint32_t a = h[0], b = h[1], c = h[2];
  for (int i = 16; i < end; i++) {
    w[i & 15] = rotate(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
    uint32_t t = rotate(a, 5) + (b ^ c) + w[i & 15]; c = rotate(b, 30); b = a; a = t;
  }
  h[0] += a; h[1] += b; h[2] += c;
}
ALONE void mask(unsigned char *t, const unsigned char *key, long n) { for (long i = 0; i < n; i++) t[i] ^= key[i & 3]; }
/* The first turn is in the middle of a round, at a place that nobody knows before. */
ALONE long from(int i, int n) { static long t[4] = {1, 5, 9, 2}; for (; i < n; i++) t[i & 3] += t[(i + 1) & 3] ^ i; return t[0] + t[1] * 3 + t[2] * 5 + t[3] * 7; }
/* Next to the largest and the smallest numbers */
#define ENDS(NAME, T, FIRST, END) ALONE unsigned NAME(unsigned *a, int n) { T i = FIRST; for (; i < (END); ++i) { unsigned x = a[((unsigned)i - 1) & 7] + (unsigned)i; a[(unsigned)i & 7] ^= rotate(x, 9); } return (unsigned)i; }
ENDS(highest, unsigned, UINT_MAX - 64 + n % 16, UINT_MAX) ENDS(high, int, INT_MAX - 32, INT_MAX - n % 9) ENDS(lowest, int, INT_MIN, INT_MIN + n) ENDS(cross, int, -19, n) ENDS(few, int, INT_MAX - 7, INT_MAX) ENDS(none, unsigned, UINT_MAX - 2, n)
/* What one entry had goes into the next one, and what the last turn did is needed behind. */
ALONE long swap(int n) {
  long t[2] = {3, 4}, last = 0; int i = 0, old = 0;
  do { long x = t[i & 1]; t[i & 1] = t[(i + 1) & 1]; t[(i + 1) & 1] = x + (i & 1); old = i & 1; last = x; } while (++i < n);
  return t[0] * 100 + t[1] * 10 + last + old + i;
}

/* In these all accesses stay in memory: another one may touch the same entry, entries overlap,
 * they are volatile, or the index is anything. */
ALONE uint32_t twice(uint32_t *p, uint32_t *q, int n) { for (int i = 0; i < n; i++) p[i & 3] += q[(i + 1) & 3] * 3; return p[0] ^ q[2]; }
static void *volatile hidden;
ALONE uint32_t reached(int n) { uint32_t t[4] = {1, 2, 3, 4}; hidden = t; uint32_t *q = hidden; for (int i = 0; i < n; i++) { t[i & 3] += i; q[(i + 1) & 3] ^= t[(i + 2) & 3]; } return t[0] ^ t[1] * 3 ^ t[3]; }
ALONE uint64_t overlap(int n) {
  unsigned char t[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9}; uint64_t sum = 0;
  for (int i = 0; i < n; i++) { uint32_t x; memcpy(&x, t + (i & 3) * 2, 4); sum = sum * 31 + x; x += i; memcpy(t + ((i + 1) & 3) * 2, &x, 4); }
  return sum;
}
ALONE int ordered(int n) { volatile int t[2] = {1, 2}; for (int i = 0; i < n; i++) t[i & 1] += t[(i + 1) & 1]; return t[0]; }
ALONE uint32_t anywhere(int n) { uint32_t t[8] = {5, 3, 1, 7, 2, 6, 4, 0}; for (int i = 0; i < n; i++) t[i & 7] += t[t[(i + 1) & 7] & 7]; return t[0] ^ t[3]; }

int main(void) {
  for (int n = 0; n < 70; n += n < 40 ? 1 : 7) {
    double x[80], y[80] = {0}; uint32_t h[3] = {1, 2, 3}, w[16], p[8] = {1, 2, 3, 4, 5, 6, 7, 8}; unsigned char t[80] = {0};
    for (int k = 0; k < 80; k++) x[k] = k * 0.5 - 3;
    for (int k = 0; k < 16; k++) w[k] = k * 0x1234567;
    printf("%d %u %.17g ", n, mix(n), delay(x, y, n)); for (int k = 0; k < 80; k++) printf("%g,", y[k]);
    words(h, w, 16 + n); mask(t, (unsigned char *)w, n); printf(" %x %x %x ", h[0], h[1], h[2]); for (int k = 0; k < 16; k++) printf("%x,", w[k]); for (int k = 0; k < 80; k++) printf("%x,", t[k]);
    printf(" %ld ", from(0, n)); printf("%ld %ld ", from(n / 3, n), swap(n)); printf("%u ", twice(p, p + 4, n)); printf("%u ", twice(p, p, n)); printf("%u ", twice(p, p + 1, n)); printf("%u ", p[4]);
    printf("%u ", highest(w, n)); printf("%u ", high(w, n)); printf("%u ", lowest(w, n)); printf("%u ", cross(w, n)); printf("%u ", few(w, n)); printf("%u ", none(w, n)); for (int k = 0; k < 8; k++) printf("%x,", w[k]);
    printf("%u %lu %d %u\n", reached(n), (unsigned long)overlap(n), ordered(n), anywhere(n));
  }
}
'''
# Accesses to memory in the first loop of each function (the one in `mix` is the limit), and how
# many of its instructions still calculate an index with a mask.
LOOPS = {'mix': (1, 0), 'delay': (8, 0), 'words': (None, 0), 'mask': (12, 0), 'from': (0, 0), 'swap': (0, 0)}


def first_loop(root, name):
    """The instructions between where a function first jumps back to and that jump."""
    text = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn', f'--disassemble={name}', 'got'],
                                   cwd=root, text=True)
    code = [(int(at, 16), op) for at, op in re.findall(r'^ +([0-9a-f]+):\t(.*)$', text, re.M)]
    ends = [(int(m[1], 16), at) for at, op in code if (m := re.match(r'j\w+ +([0-9a-f]+)', op))]
    start, end = min((first, -last) for first, last in ends if first < last)
    return [op for at, op in code if start <= at <= -end]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-rings-') as folder:
        root = Path(folder)
        (root / 'rings.c').write_text(SOURCE)
        subprocess.run(['gcc', '-O0', '-w', 'rings.c', '-o', 'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'], timeout=10)
        for options in (['-O1'], ['-O2'], ['-O2', '-no-pie']):
            subprocess.run([compiler, 'cc', *options, 'rings.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {options}')
        for name, (accesses, masks) in LOOPS.items():
            loop = first_loop(root, name)
            in_memory = [op for op in loop if '[' in op and not op.startswith(('lea', 'nop')) and 'rip' not in op]
            masked = [op for op in loop if op.startswith('and ') and re.search(r',0x(3|7|f)$', op)]
            if accesses not in (None, len(in_memory)) or masks not in (None, len(masked)):
                raise AssertionError((name, len(in_memory), len(masked), loop))
    print('PASS loops that go around in small tables')


if __name__ == '__main__':
    main()
