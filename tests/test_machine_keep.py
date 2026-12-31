#!/usr/bin/env python3
"""Check variables of the file that stay in a register while a loop runs, and loads that are
left out because every way to them loaded the same, against the host compiler."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

SOURCE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ALONE __attribute__((noinline))
static uint32_t seed = 7; static double total; static long calls; static int kind, *shared_at, shared, limit = 9; static float ratio = 1;
static uint32_t next(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
ALONE void fill(uint32_t *to, int n) { for (int i = 0; i < n; i++) to[i] = next(); }
ALONE int text(int n) { char t[8]; int s = 0; for (int i = 0; i < n; i++) { t[0] = (char)(next() % 5 + 'a'); t[1] = 0; char *p = malloc(4); strcpy(p, t); s += strcmp(p, "c") > 0; free(p); if (s > 20) return s; } return -s; }
static int state = 5;
ALONE int odd(const char *t) { int s = 0; for (int i = 0; t[i] && s < 90; i++) { state = state * 5 + t[i]; if (state % 7 == 3) continue; s += (int)strlen(t + i) + (state & 3); } return s; }
ALONE int seen(void) { calls++; return (int)calls; }
ALONE int through(int n) { int s = 0; for (int i = 0; i < n; i++) { calls += i; s ^= seen(); calls ^= 3; } return s; }
ALONE int sometimes(const uint32_t *p, int n) { for (int i = 0; i < n; i++) if (p[i] & 4) kind = (int)p[i] & 63; return kind; }
ALONE int nested(int n) { for (int i = 0; i < n; i++) { for (int k = 0; k < i; k++) { calls += k; if ((calls & 31) == 9) break; } calls++; if (calls > 5000) goto out; } calls *= 2; out: return (int)calls; }
ALONE double sums(const uint32_t *p, int n) { int i = 0; if (n > 0) do { total += p[i] % 9 * 0.5; ratio = ratio * 0.5f + (float)i; } while (++i < n); return total + ratio; }
ALONE int leaks(int n) { shared_at = &shared; for (int i = 0; i < n; i++) { shared += 2; *shared_at += i; } return shared; }
ALONE int bounded(int n) { int s = 0; while (s < limit) { s += n; if (s == 6) limit--; } return s * limit; }
ALONE int cases(int n) { for (;;) { switch (kind & 3) { case 0: kind += 5; break; case 1: kind += 2; if (n-- < 0) return kind; break; case 2: kind ^= 7; n--; break; default: kind++; if (n < 0) goto end; } } end: return -kind; }
/* loads again */
ALONE void quick(int32_t *v, long low, long high) { while (low < high) { int32_t m = v[low + (high - low) / 2]; long i = low, j = high; while (i <= j) { while (v[i] < m) i++; while (v[j] > m) j--; if (i > j) break; int32_t h = v[i]; v[i++] = v[j]; v[j--] = h; } if (j - low < high - i) { quick(v, low, j); low = i; } else { quick(v, i, high); high = j; } } }
ALONE int moves(int *v, int n) { int i = 0, s = 0; while (i < n) { if (v[i] > 40) s += v[i]; else i++; if (i >= n) break; if (s & 1) s ^= v[i]; if (v[i] == 13) v[i] = 50; s += v[i] * 3; i++; } return s; }
struct node { struct node *next; int a, b; float f; };
ALONE int chain(struct node *p, int x) { int s = 0; while (p) { if (p->a > x) { s += p->a; if (p->f > 2) p->b = s; } else { p->f = (float)x; } s ^= p->a + p->b; if (p->a == 5) p = p->next; if (!p) break; s += p->a; p = p->next; } return s; }
ALONE int bytes(unsigned char *t, int n) { int i = 0, s = 0; for (;;) { while (t[i] == ' ') i++; if (t[i] >= '0' && t[i] <= '9') { s = s * 10 + t[i] - '0'; i++; } else if (t[i] == '-') { t[i + 1] = '7'; i++; s += t[i]; } else if (!t[i] || i > n) return s; else i++; } }
int main(void) {
  uint32_t p[300];
  for (int r = 0; r < 60; r++) {
    fill(p, r * 5); printf("%u ", next()); printf("%d ", text(r)); printf("%d ", through(r)); printf("%d ", odd("another word" + r % 13)); state %= 1000; printf("%d ", sometimes(p, r)); printf("%d ", nested(r)); printf("%g ", sums(p, r)); printf("%d ", leaks(r)); printf("%d ", bounded(r % 4 + 1)); limit = 9; printf("%d %ld ", cases(r), calls); calls %= 77;
    quick((int32_t *)p, 0, r * 5 - 1); for (int i = 0; i < r * 5; i += 7) printf("%d ", (int32_t)p[i]);
    int v[40]; for (int i = 0; i < 40; i++) v[i] = (i * r) % 40; printf("%d ", moves(v, 40)); for (int i = 0; i < 40; i++) printf("%d ", v[i]);
    struct node n[12]; for (int i = 0; i < 12; i++) n[i] = (struct node){i < 11 ? n + i + 1 : 0, (i * r) % 11, i, (float)(i % 5)}; printf("%d ", chain(n, r % 9)); for (int i = 0; i < 12; i++) printf("%d %g ", n[i].b, n[i].f);
    char t[64]; sprintf(t, " %d  -%d a%d- %d", r, r * 7, r, 99 - r); printf("%d %s\n", bytes((unsigned char *)t, 50), t);
  }
}
'''


def loops_of(root, name):
    """The instructions between each jump back in a function and where it goes to."""
    text = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn', '--disassemble=' + name,
                                    'got'], cwd=root, text=True)
    code = [(int(at, 16), op) for at, op in re.findall(r'^ +([0-9a-f]+):\t(.*)$', text, re.M)]
    assert code, text
    ends = [(int(m[1], 16), at) for at, op in code if (m := re.match(r'j\w+ +([0-9a-f]+)', op))]
    return [[op for at, op in code if first <= at <= last] for first, last in ends if first < last]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-keep-') as folder:
        root = Path(folder)
        (root / 'keep.c').write_text(SOURCE)
        subprocess.run(['cc', '-O0', '-w', 'keep.c', '-o', 'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'])
        for mode in ('-pie', '-no-pie'):
            subprocess.run([compiler, 'cc', '-O2', mode, 'keep.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {mode}')
            for name, inside, kept in (('fill', 'shl', True), ('text', 'malloc', True), ('odd', 'strlen', True),
                                       ('through', 'seen', False), ('leaks', 'add', False)):
                loops = [loop for loop in loops_of(root, name) if any(inside in op for op in loop)]
                free = [loop for loop in loops
                        if not any('[rip' in op and not op.startswith('lea') for op in loop)]
                if not loops or bool(free) != kept:
                    raise AssertionError((name, loops))
            loads = [op for op in max(loops_of(root, 'quick'), key=len) if re.search(r', *DWORD PTR', op)]
            if len(loads) > 3:
                raise AssertionError(loads)
    print('PASS variables of the file in loops with and without calls, and repeated loads')


if __name__ == '__main__':
    main()
