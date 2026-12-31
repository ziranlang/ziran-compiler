#!/usr/bin/env python3
"""Check calculations that wait for the last use of an operand, short strings that are
compared in place in loops, room for jumps in front of loops, the places of the cases of
switches in loops, ways out of loops, and small functions with many numbers, against the host compiler."""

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
#define ROTATE(v, n) ((v) << (n) | (v) >> (32 - (n)))
#define ALONE __attribute__((noinline))
ALONE uint32_t mix(uint32_t a, uint32_t b) {
  a += b ^ 0x5bd1e995u;
  uint32_t turned = ROTATE(a, 13);
  return turned + (a & ~b);
}
ALONE uint64_t shifts(uint64_t a, uint64_t b) {
  a = a * 3 + b;
  uint64_t down = a >> 7, inverse = ~a, up = a << 9;
  uint64_t both = (b ^ 21) + a;
  return (down ^ up) * both - inverse;
}
/* The first value is needed again, in the next turn or behind the loop. */
ALONE uint32_t kept(uint32_t a, uint32_t b, int n) {
  uint32_t total = 0;
  for (int i = 0; i < n; i++) {
    uint32_t turned = ROTATE(a, 5), mixed = a ^ (b + 9);
    total += turned * mixed;
    b = a + turned;
    a = mixed | 1;
  }
  return total ^ a;
}
ALONE uint32_t twice(uint32_t a, uint32_t b) {
  uint32_t x = a * 7, y = ~x, z = y + b;
  uint32_t w = (b >> 3) & x;
  return z ^ w ^ y;
}
ALONE double bits(uint32_t turns) {
  uint32_t state[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  for (uint32_t i = 0; i < turns; i++) {
    uint32_t a = state[i & 7], b = state[(i + 3) & 7];
    a += ROTATE(b, 7) ^ (b >> 3);
    a = ROTATE(a, 13) + (a & ~b) + i;
    state[i & 7] = a;
  }
  return state[0] ^ state[5];
}

ALONE int find(const char *const *list, int n, const char *text) {
  for (int i = 0; i < n; i++) if (!strcmp(list[i], text)) return i;
  return -1;
}
ALONE int order(const char *const *list, int n, const char *text) {
  int sum = 0;
  for (int i = 0; i < n; i++) {
    int c = strcmp(list[i], text);
    sum = sum * 3 + (c > 0) - (c < 0);
  }
  return sum;
}
ALONE uint64_t steps(const unsigned char *code, uint64_t a) {
  uint64_t b = 5;
  for (;;) switch (*code++) {
    case 0: return a ^ b;
    case 1: a += b; break;
    case 2: b ^= a >> 3; break;
    case 3: a = a * 31 + 7; break;
    case 4: b += a & 255; break;
    case 5: a -= b << 2; break;
    case 6: if (a & 1) b++; break;
    default: a++; break;
  }
}
/* Mostly numbers and addresses, so it goes into both callers. */
static uint32_t seed = 88172645;
static uint32_t next(void) {
  seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
  return seed;
}
ALONE uint32_t draw(int n) { uint32_t sum = 0; while (n-- > 0) sum += next() % 1000; return sum; }
ALONE uint32_t toss(int n) { uint32_t sum = 0; while (n-- > 0) sum ^= next() >> 7; return sum; }
/* Every way out of these loops belongs behind them. */
ALONE int leave(const int *p, int n, int x) { for (int i = 0; ; i++) { if (i >= n) return -1; if (p[i] == x) return i * 3 + x; if (p[i] < 0) { if (x & 1) return p[i]; return n; } } }
ALONE int nest(const int *p, int n, int x) { int s = 0; for (int i = 0; i < n; i++) { for (int k = 0; k < i; k++) { s += p[k] * k; if (s > x) { printf("out %d\n", s); return s - k; } } if (s == 7) { for (int q = 0; q < 5; q++) s += q; return s; } s ^= p[i]; } return s; }
ALONE int back(int n) { int s = 0; top: s += n; if (n-- > 0) { if (s == 21) { s++; goto end; } if (s > 100) return s; goto top; } end: return s * 2; }
ALONE int stop(int n) { for (;;) { if (n > 50) { printf("%d\n", n); return n; } if (n == -1) abort(); switch (n % 5) { case 0: n += 3; break; case 1: return n; case 2: n *= 3; break; case 3: if (n & 1) return -n; n++; break; default: n += 2; } } }
ALONE int once(const char *a, const char *b) { return strcmp(a, b) == 0; }

static void leave_all(void) {
  int p[12]; for (int s = 0; s < 40; s++) { for (int i = 0; i < 12; i++) p[i] = (i * 7 + s * 5) % 23 - (i > 9); for (int x = 0; x < 25; x++) { printf("%d ", leave(p, 12, x)); printf("%d ", nest(p, 12, x * 9)); printf("%d ", back(x)); printf("%d\n", stop(s + x)); } }
}
int main(void) {
  leave_all();
  static const char *const list[] = {
    "", "a", "ab", "abc", "abcdefg", "abcdefgh", "abcdefghi", "abcdefgi", "abcdefghijk\xff",
    "abcdefghijk\x01", "\xff", "\x7f", "a\xff", "abcdefg\x80", "abcdefx", "abcdefghijklmnopqrstuvwxyz"};
  enum { N = sizeof list / sizeof *list };
  uint32_t a = 1, b = 7;
  uint64_t c = 3;
  for (int i = 0; i < 3000; i++) {
    a = a * 1664525 + 1013904223; b ^= a >> 5; c = c * 6364136223846793005u + b;
    printf("%u %llu %u %u\n", mix(a, b), (unsigned long long)shifts(c, a), kept(a, b, i % 9), twice(a, b));
  }
  for (uint32_t n = 0; n < 40; n++) printf("%g ", bits(n));
  for (int n = 0; n < 40; n++) {
    unsigned char code[41];
    for (int k = 0; k < n; k++) code[k] = 1 + (k * k + n) % 9;
    code[n] = 0;
    printf("%llu ", (unsigned long long)steps(code, n));
    printf("%u ", draw(n));
    printf("%u\n", toss(n));
  }
  for (int i = 0; i < N; i++) {
    char text[32];
    strcpy(text, list[i]);
    printf("%d %d %d\n", find(list, N, text), order(list, N, text), once(list[i], text));
    text[strlen(text)] = 'z'; text[strlen(list[i]) + 1] = 0;
    printf("%d %d\n", find(list, N, text), order(list, N, text));
  }
}
'''

# The last byte of each text is the last one of a page, and the next page has no access.
EDGE = r'''
#include <string.h>
#include <sys/mman.h>
__attribute__((noinline)) int count(char *a, char *b, int n) {
  int same = 0;
  for (int i = 0; i < n; i++) same += strcmp(a + i, b + i) == 0;
  return same;
}
int main(void) {
  char *two[2];
  for (int k = 0; k < 2; k++) {
    two[k] = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (two[k] == MAP_FAILED || mprotect(two[k] + 4096, 4096, PROT_NONE)) return 1;
    memset(two[k] + 4076, 'q', 19);
  }
  return count(two[0] + 4076, two[1] + 4076, 20) != 20;
}
'''


def code_of(root, name):
    text = subprocess.check_output(['objdump', '-d', '-Mintel', '--no-show-raw-insn', '--disassemble=' + name,
                                    'got'], cwd=root, text=True)
    lines = re.findall(r'^ +([0-9a-f]+):\t(.*)$', text, re.M)
    assert lines, text
    return [(int(at, 16), op) for at, op in lines]


def loop_of(code):
    """The instructions of the last loop, from where its last jump goes back to."""
    back = [(int(m[1], 16), at) for at, op in code if (m := re.match(r'j\w+ +([0-9a-f]+)', op)) and int(m[1], 16) < at]
    first, last = back[-1]
    return [op for at, op in code if first <= at <= last]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--compiler', type=Path, required=True)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix='machine-waits-') as folder:
        root = Path(folder)
        (root / 'waits.c').write_text(SOURCE)
        (root / 'edge.c').write_text(EDGE)
        subprocess.run(['cc', '-O0', '-w', 'waits.c', '-o', 'expected'], cwd=root, check=True)
        expected = subprocess.check_output([root / 'expected'])
        for mode in ('-pie', '-no-pie'):
            subprocess.run([compiler, 'cc', '-O2', mode, 'waits.c', '-o', 'got'], cwd=root, check=True)
            if subprocess.check_output([root / 'got'], timeout=10) != expected:
                raise AssertionError(f'wrong result with {mode}')
            subprocess.run([compiler, 'cc', '-O2', mode, 'edge.c', '-o', 'edge'], cwd=root, check=True)
            subprocess.run([root / 'edge'], check=True, timeout=10)
            loop = loop_of(code_of(root, 'bits'))
            # Two turns of 18 operations, the counter and its test, without a copy of A.
            if any(op.startswith('nop') for op in loop) or sum(op.startswith('mov ') for op in loop) > 10:
                raise AssertionError('\n'.join(loop))
            steps = code_of(root, 'steps')
            cases = []
            for k, (_, op) in enumerate(steps):
                if re.match(r'(notrack )?jmp +(QWORD|r\w+$)', op):
                    cases += [at for at, op in steps[k + 1:] if not re.match(r'nop|xchg +ax,ax', op)][:1]
            # The table may follow the code and look like jumps.
            if steps[0][0] % 64:
                raise AssertionError(hex(steps[0][0]))
            if len(cases) < 6 or any(at % 16 for at in cases[:6]):
                raise AssertionError([hex(at) for at in cases[:6]])
            if any(op.startswith('ret') for op in loop_of(code_of(root, 'leave'))):
                raise AssertionError('a way out is in the middle of a loop')
            for name in ('draw', 'toss'):
                if any(op.startswith('call') for _, op in code_of(root, name)):
                    raise AssertionError(f'{name} calls a small function')
            for name, limit in (('find', 1), ('once', 0)):
                compared = [op for _, op in code_of(root, name) if re.match(r'cmp .*0x8$', op)]
                if len(compared) != limit:
                    raise AssertionError((name, compared))
    print('PASS waiting calculations, strings of 0 to 26 bytes in and outside loops, jumps of loops, cases of switches, ways out of loops and small functions')


if __name__ == '__main__':
    main()
