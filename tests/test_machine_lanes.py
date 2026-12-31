#!/usr/bin/env python3
"""Check several turns at once of loops around one that runs until its floats say so.

    python3 src/compiler/tests/test_machine_lanes.py --compiler PATH/ziran-compile

GCC -O0 is the reference. tools/random_lanes.py makes any number of further programs.
"""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <math.h>
#include <stdio.h>
#define ALONE __attribute__((noinline))

/* Four turns at once: two vectors for each float */
ALONE long area(int size) {
  long total = 0;
  for (int row = 0; row < size; row++) for (int column = 0; column < size; column++) {
    double r0 = column * 2.0 / size - 1.5, i0 = row * 2.0 / size - 1, r = 0, i = 0; int n = 0;
    while (n < 60 && r * r + i * i < 4) { double old = r; r = r * r - i * i + r0; i = 2 * old * i + i0; n++; }
    total += n;
  }
  return total;
}
/* The number of turns is not known, so the inner loop may not run at all, and a byte of each
 * turn goes to memory. */
ALONE void julia(double r0, double i0, int width, int most, unsigned char *to) {
  for (int x = 0; x < width; x++) {
    double r = x * 0.05 - 1.5, i = x * 0.013 - 0.3; int n;
    for (n = 0; n < most && !(r * r + i * i > 4); n++) { double t = r * r - i * i + r0; i = 2 * r * i + i0; r = t; }
    to[x] = (unsigned char)n;
  }
}
/* No limit: what is NaN ends at once. */
ALONE double roots(const double *a, int n) {
  double sum = 0;
  for (int k = 0; k < n; k++) { double x = a[k], y = x; while (fabs(y * y - x) > 1e-12 * x) y = 0.5 * (y + x / y); sum = sum * 0.5 + y; }
  return sum;
}
/* Too many floats for four turns */
ALONE double many(int n) {
  double sum = 0;
  for (int k = 0; k < n; k++) {
    double a = k * 0.1, b = 1, c = 0.5, d = a - 1, e = 0.25, f = -a, g = 3; int m = 0;
    do { a = a * 0.9 + b * 0.1; b = b * 0.5 + c * a; c = d * 0.3 - c; d = e * a + 0.1; e = f * 0.2 + d; f = g * b - f * 0.7; g = g * 0.8 + a; } while (a + b * b < 6 && ++m < 30);
    sum += a + b * 3 + c * 5 + d * 7 + e * 9 + f * 11 + g + m;
  }
  return sum;
}
/* The signs of floats, and a counter that goes on in the inner loop */
ALONE double signs(int n) {
  double sum = 0; unsigned last = 0;
  for (unsigned k = 1; k < (unsigned)n; k++) { double x = k, y = -x; int w = 1; while (fabs(x) + fabs(y) > 0.25) { x = -x * 0.5; y = y * 0.625 - x * 0.125; w += 3; } sum = sum * 0.5 + x - y + w; last = k; }
  return sum + last;
}

/* These stay: one turn needs the float of the one before, stores what the next one loads, asks
 * for something in each turn, or waits for whole numbers. */
ALONE double handed(int n) { double x = 0.5, sum = 0; for (int k = 0; k < n; k++) { int m = 0; while (m < 9 && x * x < 4) { x = x * x * 0.75 + 0.5 - k * 0.01; m++; } if (x > 1) x = x * 0.25; sum += x + m; } return sum; }
ALONE void stored(double *p, int n) { for (int k = 1; k < n; k++) { double x = p[k - 1], y = x; while (fabs(y * y - x) > 1e-9) y = 0.5 * (y + x / y); p[k] = y + p[k]; } }
static double asked(double x) { static int calls; return ++calls % 7 ? x : x * 0.5; }
static double (*volatile ask)(double) = asked;
ALONE double calls(int n) { double sum = 0; for (int k = 0; k < n; k++) { double x = k, y = 1; while (x * x + y * y > 0.5) { x = ask(x * 0.75); y = y * 0.5 + x * 0.125; } sum += x + y; } return sum; }
ALONE long whole(int n) { long sum = 0; for (int k = 1; k < n; k++) { long x = k; while (x != 1) { x = x & 1 ? 3 * x + 1 : x / 2; sum++; } } return sum; }

int main(void) {
  for (int n = 0; n < 40; n += n < 12 ? 1 : 9) {
    double p[64]; unsigned char bytes[64] = {0};
    for (int k = 0; k < 64; k++) p[k] = k * 0.37 + 0.1;
    p[3] = NAN; p[10] = INFINITY; p[17] = 0;
    printf("%d %ld ", n, area(n)); printf("%.17g %.17g %.17g ", roots(p, n < 10 ? n : 10), roots(p + 11, n < 6 ? n : 6), many(n)); printf("%.17g %.17g ", signs(n), handed(n));
    for (int most = 0; most < 90; most += 1 + most * 2) { julia(-0.8, 0.156, n, most, bytes); for (int k = 0; k <= n; k++) printf("%d,", bytes[k]); }
    p[3] = 2; p[10] = 5; stored(p, n); for (int k = 0; k < 40; k++) printf(" %.17g", p[k]);
    printf(" %.17g %ld\n", calls(n), whole(n));
  }
}
'''
# How many comparisons of two floats at once each function has
COMPARISONS = {'area': 2, 'julia': 2, 'roots': 2, 'many': 1, 'signs': 2, 'handed': 0, 'stored': 0, 'calls': 0, 'whole': 0}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-lanes-') as folder:
        root = Path(folder)
        (root / 'lanes.c').write_text(SOURCE)
        subprocess.run(['gcc', '-O0', '-ffp-contract=off', '-w', 'lanes.c', '-o', 'expected', '-lm'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'], timeout=10)
        for level in ('-O1', '-O2'):
            subprocess.run([compiler, 'cc', level, 'lanes.c', '-o', 'got', '-lm'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {level}')
        for name, wanted in COMPARISONS.items():
            text = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', f'--disassemble={name}', 'got'],
                                           cwd=root, text=True)
            count = len(re.findall(r'\tcmp\w+pd ', text))
            if count != wanted:
                raise AssertionError(f'{name}: {count} comparisons of two floats at once, not {wanted}\n{text}')
    print('PASS several turns at once of loops that wait for their floats')


if __name__ == '__main__':
    main()
