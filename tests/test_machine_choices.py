#!/usr/bin/env python3
"""Check switches with few places and choices between two structs against the host
compiler."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdio.h>
#include <limits.h>
typedef struct { long lo, hi; } R; typedef struct { float a, b, c; } F; typedef struct { char t[5]; } T;
#define A __attribute__((noinline))
A R both(R a, R b) { if (a.lo > a.hi || b.lo > b.hi) return a.lo > a.hi ? b : a; return (R){a.lo < b.lo ? a.lo : b.lo, a.hi > b.hi ? a.hi : b.hi}; }
A F pf(F a, F b, int n) { F v = n & 1 ? a : n & 2 ? b : (F){1, 2, 3}; v.a += 1; return v; }
A T pt(T *a, T *b, int n) { *a = n ? *b : *a; return n > 1 ? *a : *b; }
A float member(F *a, F *b, int n) { return (n ? *a : *b).b; }
A int k1(int x) { switch (x) { case 1: case 3: case 5: case 9: case 30: return 1; case 2: case 4: return 2; case 6: case 7: case 60: return 3; } return 0; }
A int k2(int x) { int r = 5; switch (x) { case -9: case -8: case -5: case 3: case 22: r = 7; break; case -7: case 0: r++; case 1: r *= 3; } return r; }
A int k3(unsigned char x) { switch (x) { case 'a': case 'e': case 'i': case 'o': case 'u': return 1; case 'x': case 'y': return 2; default: return x; } }
A int k4(long x) { switch (x) { case 10 ... 18: return 4; } return -1; }
A int k5(long x) { switch (x) { case 5000000001: case 5000000004: case 5000000006: case 5000000009: case 5000000022: return 4; case 5000000002: return 9; } return -1; }
A int k6(unsigned x) { switch (x) { case 0: case 1: case 2: case 3: return 1; case 4: case 5: case 6: case 7: return 2; } return 8; }
A int k7(unsigned x) { switch (x) { case 0xfffffff0u: case 0xfffffff3u: case 0xfffffffau: case 0xfffffffeu: case 0xffffffffu: return 1; case 0xfffffff1u: return 2; } return 8; }
A int k8(int x) { switch (x) { case INT_MIN: case INT_MIN + 1: case INT_MIN + 5: case INT_MIN + 7: case INT_MIN + 8: return 1; case INT_MIN + 60: return 3; } return 0; }
A int k9(int x) { switch (x) { case 0: case 31: case 7: case 9: case 11: return 1; case 63: case 62: return 2; case 32: return 3; } return 0; }
A int loop(const unsigned char *t, int n) { int s = 0; for (int i = 0; i < n; i++) switch (t[i] % 40) { case 1: case 4: case 7: case 12: s += t[i]; break; case 2: case 3: s ^= i; break; case 8: case 39: s -= 3; continue; default: s++; } return s; }
int main(void) {
  for (int i = -70; i < 300; i++) printf("%d %d %d %d %d %d %d %d %d %d\n", i, k1(i), k2(i), k3((unsigned char)i), k4(i), k5(5000000000 + i), k6(i), k7(i), k8((int)(0x80000000u + (unsigned)i)), k9(i));
  printf("%d %d %d %d\n", k1(INT_MIN), k1(INT_MAX), k4(LONG_MAX), k5(LONG_MIN + 1));
  unsigned char t[500]; for (int i = 0; i < 500; i++) t[i] = i * 37 + i / 7; printf("%d\n", loop(t, 500));
  for (int i = 0; i < 81; i++) { R a = {i % 3, i / 3 % 3}, b = {i / 9 % 3, i / 27}, r = both(a, b); F f = pf((F){i, 5, 6}, (F){7, i, 9}, i); T x = {"abc"}, y = {"wxy"}; T z = pt(&x, &y, i % 3); F q = {1, i, 3}; printf("%ld %ld %g %g %g %s %s %g\n", r.lo, r.hi, f.a, f.b, f.c, x.t, z.t, member(&f, &q, i % 2)); }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-choices-') as folder:
        root = Path(folder)
        (root / 'choices.c').write_text(SOURCE)
        subprocess.run(['cc', '-O0', '-w', 'choices.c', '-o', 'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'])
        for options in (['-O0'], ['-O1'], ['-O2'], ['-O3'], ['-O2', '-no-pie']):
            subprocess.run([compiler, 'cc', *options, 'choices.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {options}')
        for name, unwanted in (('k1', r'jmp .*\['), ('k3', r'jmp .*\['), ('both', r'PTR \[rsp')):
            text = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn',
                                            '--disassemble=' + name, 'got'], cwd=root, text=True)
            code = re.findall(r'^ +[0-9a-f]+:\t(.*)$', text, re.M)
            if not code or any(re.search(unwanted, op) for op in code):
                raise AssertionError((name, code))
    print('PASS switches with one to three places and choices between two structs')


if __name__ == '__main__':
    main()
