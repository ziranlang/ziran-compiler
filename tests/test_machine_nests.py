#!/usr/bin/env python3
"""Check small loops in loops that are written out, stores that others replace, and two roots at once.

    python3 src/compiler/tests/test_machine_nests.py --compiler PATH/ziran-compile

GCC -O0 is the reference. tools/random_turns.py makes any number of further programs.
"""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#define ALONE __attribute__((noinline))
typedef struct { double x, y, z, vx, vy, vz, mass; } Body;

/* Every pair once, the inner loop begins where the outer one is */
ALONE void step(Body *p) {
  for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++) {
    Body *a = p + i, *b = p + j;
    double dx = a->x - b->x, dy = a->y - b->y, dz = a->z - b->z;
    double square = dx * dx + dy * dy + dz * dz + 0.01, scale = 0.001 / (square * sqrt(square));
    a->vx -= dx * b->mass * scale; a->vy -= dy * b->mass * scale; a->vz -= dz * b->mass * scale;
    b->vx += dx * a->mass * scale; b->vy += dy * a->mass * scale; b->vz += dz * a->mass * scale;
  }
}
/* What one turn leaves is read by the next one, and by the next time around the loops. */
ALONE double carries(double *p, int n) {
  double s = 0.125, t = 3, u = 0;
  while (n-- > 0) for (int i = 1; i < 4; i++) for (int j = 0; j < 5; j += 2) {
    double old = s; s = t; t = old; u = u * 0.5 + p[i + j] * s;
  }
  return s + 3 * t + 5 * u;
}
/* The counters are needed behind the loops, and which way to go depends on them. */
ALONE long counts(long *p) {
  int i, j = 0, last = -1; long k = 1;
  for (i = 0; i < 4; i++) { if (i == 2) continue; for (j = 7; j-- > i;) { if (j == 5) { last = i; break; } k = k * 3 + p[j]; } }
  return k * 1000 + last * 100 + i * 10 + j;
}
/* No turn at all */
ALONE long none(long *p) {
  long k = 5;
  for (int i = 3; i < 3; i++) for (int j = 0; j < 4; j++) k += p[j]++;
  return k;
}
/* These stay loops: too many turns, an unknown end, volatile numbers and a call. */
ALONE long many(long *p) { long k = 0; for (int i = 0; i < 90; i++) for (int j = 0; j < 90; j++) k = k * 3 + p[(i ^ j) & 7]; return k; }
ALONE long open(long *p, int n) { long k = 0; for (int i = 0; i < 3; i++) for (int j = i; j < n; j++) k = k * 3 + p[j & 7]; return k; }
ALONE long ordered(volatile long *p) { long k = 0; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) k += p[j]++; return k; }
/* setjmp comes back with what the registers had. */
static jmp_buf back;
ALONE int again(int *p) {
  volatile int seen = 0;
  if (setjmp(back)) seen = seen + 1;
  for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) p[i] += j + 1;
  if (seen < 2) longjmp(back, 1);
  return p[0] * 10 + p[1];
}

/* Only the last store stays, unless something may read what the first one writes. */
ALONE void replaced(long *p, long a) { p[1] = a; p[2] = a + 1; p[1] = a * 7; }
ALONE long read_between(long *p, long *q, long a) { p[1] = a; long k = *q; p[1] = a * 7; return k; }
ALONE void partly(long *p, int a) { *p = 0x1122334455667788; memcpy((char *)p + 2, &a, 4); }
ALONE void covered(long *p, int a) { memcpy((char *)p + 2, &a, 4); *p = 0x1122334455667788; }
ALONE void beyond(long *p, long a) { memcpy((char *)p + 4, &a, 8); *p = a; }
ALONE void kept(volatile long *p, long a) { *p = a; *p = a * 7; }
static long hidden;
ALONE long look(void) { return hidden; }
ALONE long called(long a) { hidden = a; long k = look(); hidden = a * 7; return k; }

/* Two roots, divisions and sums at once; places that may be the same keep their order. */
ALONE void roots(double *restrict to, const double *a) { double x = a[0], y = a[1]; to[0] = sqrt(x * x + 1.0); to[1] = sqrt(y * y + 1.0); }
ALONE void quotients(double *to, const double *a) { double x = a[0] / a[2], y = a[1] / a[3]; to[0] = x; to[1] = y; }
ALONE void touching(double *to, double *a) { to[0] = a[0] / a[2]; to[1] = a[1] / a[3]; }
ALONE double both(double *a) { double x = a[0] / 3, y = a[1] / 3; a[0] = y; a[1] = x; return x - y; }

static void show(const char *name, const double *p, int n) {
  printf("%s", name);
  for (int i = 0; i < n; i++) printf(" %a", p[i]);
  puts("");
}
int main(void) {
  Body p[5];
  for (int i = 0; i < 5; i++) p[i] = (Body){i * 3.1 + 1, i * 1.7 - 2, i * 0.9, 0.01 * i, 0.02, -0.01 * i, 1.0 / (i + 1)};
  for (int k = 0; k < 3; k++) step(p);
  show("step", &p[0].x, 35);
  double d[12]; long n[12]; int small[2] = {1, 2};
#define FILL for (int i = 0; i < 12; i++) { d[i] = i * 0.75 - 3.1; n[i] = i * 77 - 300; }
#define LONGS(NAME, VALUE) FILL printf(NAME " %ld", (long)(VALUE)); for (int i = 0; i < 12; i++) printf(" %ld", n[i]); puts("");
  FILL for (int k = 0; k < 4; k++) printf("carries %a\n", carries(d, k));
  LONGS("counts", counts(n)) LONGS("none", none(n)) LONGS("many", many(n)) LONGS("open", open(n, 6) + open(n, 0)) LONGS("ordered", ordered(n))
  printf("again %d\n", again(small));
  LONGS("replaced", (replaced(n, 9), 0))
  for (int k = 0; k < 3; k++) { LONGS("between", read_between(n, n + k, 9)) }
  LONGS("partly", (partly(n + 1, 0xabcdef), 0)) LONGS("covered", (covered(n + 1, 0xabcdef), 0))
  LONGS("beyond", (beyond(n + 1, 0x0102030405060708), 0)) LONGS("kept", (kept(n, 5), 0))
  printf("called %ld", called(6)); printf(" %ld\n", hidden);
  FILL roots(d + 4, d); show("roots", d, 12);
  for (int k = -3; k < 4; k++) { FILL quotients(d + 4 + k, d + 4); show("quotients", d, 12); FILL touching(d + 4 + k, d + 4); show("touching", d, 12); }
  FILL d[11] = both(d); show("both", d, 12);
  return 0;
}
'''

# What has to be in the code of a function, and how often. A jump back is a loop.
JUMP = r'\bj(?!mp)[a-z]+\s'
WANTED = [('step', r'\bsqrtpd\b', 5), ('step', r'\bdivpd\b', 5), ('step', r'\bsqrtsd\b', 0), ('step', JUMP, 0),
          ('counts', JUMP, 0), ('roots', r'\bsqrtpd\b', 1), ('quotients', r'\bdivpd\b', 1), ('touching', r'\bdivpd\b', 0),
          ('replaced', r'%\w+,0x8\(%rdi\)', 1), ('covered', r',[^,]*\(%rdi\)', 1), ('kept', r'%\w+,\(%rdi\)', 2),
          ('read_between', r'%\w+,0x8\(%rdi\)', 2), ('partly', r',[^,]*\(%rdi\)', 2)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-nests-') as folder:
        root = Path(folder)
        (root / 'nests.c').write_text(SOURCE)
        subprocess.run(['gcc', '-O0', '-w', '-ffp-contract=off', 'nests.c', '-o', 'expected', '-lm'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'], text=True)
        for level in ('-O0', '-O1', '-O2'):
            subprocess.run([compiler, 'cc', level, 'nests.c', '-lm', '-o', 'got'], cwd=root, check=True)
            got = subprocess.check_output([root / 'got'], timeout=10, text=True)
            for want, have in zip(expected.splitlines(), got.splitlines(), strict=True):
                if want != have:
                    raise AssertionError(f'{level}:\n{want}\n{have}')
        wrong = []
        for name, pattern, count in WANTED:
            code = subprocess.check_output(['objdump', '-d', '--no-show-raw-insn', '--disassemble=' + name, 'got'],
                                           cwd=root, text=True)
            if f'<{name}>:' not in code or len(re.findall(pattern, code)) != count:
                wrong.append(f'{name}: {len(re.findall(pattern, code))} times {pattern}, not {count}\n{code}')
            # A long block without calls has more values than registers, so they take turns: 99 accesses, not 148.
            if name == 'step' and code.count('(%rsp)') > 120:
                wrong.append(f'step: {code.count("(%rsp)")} accesses to the frame')
        if wrong:
            raise AssertionError('\n'.join(wrong))
    print('PASS loops in loops, replaced stores and two roots at once')


if __name__ == '__main__':
    main()
