#!/usr/bin/env python3
"""Check `ziran cc`, which makes Linux programs without another compiler or linker.

    python3 src/compiler/tests/test_c_program.py --compiler PATH/ziran-compile

Needs x86-64 Linux with glibc and a C compiler, whose objects it links as well.
"""

import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import unittest

COMPILER = None
MAIN = """
#include <math.h>
#include <pthread.h>
#include <stdio.h>
int twice(int);
static void *work(void *value) { *(int *)value = twice(*(int *)value); return NULL; }
int main(int argc, char **argv) {
  pthread_t thread;
  int value = 21;
  pthread_create(&thread, NULL, work, &value);
  pthread_join(thread, NULL);
  printf("%d %s %.1f\\n", value, argv[argc - 1], cos(argc - 2));
  return 3;
}
"""


class Programs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if COMPILER is None:
            raise unittest.SkipTest("run test_c_program.py with --compiler PATH/ziran-compile")

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        (self.folder / "main.c").write_text(MAIN)
        (self.folder / "twice.c").write_text("int twice(int x) { return 2 * x; }\n")
        for name in ("main", "twice"):
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-O1", "-fPIC", "-c", name + ".c"],
                           cwd=self.folder, check=True)

    def cc(self, *arguments, **settings):
        return subprocess.run([COMPILER, "cc", *arguments], cwd=self.folder, text=True,
                              capture_output=True, env=dict(os.environ, **settings))

    def program(self, name, *arguments, **settings):
        done = self.cc(*arguments, **settings)
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        ran = subprocess.run([self.folder / name, "word"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (3, "42 word 1.0\n"))
        return (self.folder / name).read_bytes()

    def refuse(self, reason, *arguments):
        done = self.cc(*arguments)
        self.assertEqual(done.returncode, 1)
        self.assertIn(reason, done.stderr)

    def test_local_callbacks(self):
        """A fixed reader can be inlined, but a reassigned one must still dispatch."""
        (self.folder / "callbacks.c").write_text("""
typedef int (*Reader)(const char *, int);
typedef struct { const char *bytes; Reader read; } Source;
static int byte(const char *p, int i) { return p[i]; }
static int next(const char *p, int i) { return p[i + 1]; }
int scan(Reader read, int change) {
  Source fixed = {"abc", byte}, dynamic = {"xyz", read};
  if (change) dynamic.read = next;
  return fixed.read(fixed.bytes, 1) + dynamic.read(dynamic.bytes, 0);
}
int main(int argc, char **argv) {
  return scan(byte, argc > 1) != 'b' + (argc > 1 ? 'y' : 'x') ||
         scan(next, 0) != 'b' + 'y';
}
""")
        done = self.cc("-O2", "callbacks.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        for args in ([], ["change"]):
            subprocess.run([self.folder / "a.out", *args], check=True)

    def test_bounded_switch_tables(self):
        """Exercise all byte values, holes, signed inputs and partially covered masks."""
        (self.folder / "dispatch.c").write_text("""
#include <stdio.h>
unsigned dispatch(const unsigned char *p, int count) {
  unsigned result = 1;
  while (count--) {
    switch (*p++) {
      case 0: result += 7; break;
      case 1: result *= 11; break;
      case 2: result ^= 13; break;
      case 4: result >>= 3; break;
      case 6: result -= 17; break;
      case 7: result |= 16; break;
      default: result += 19;
    }
  }
  return result;
}
unsigned shared_increment(const unsigned char *code) {
  unsigned total = 3;
  for (int i = 0;; ++i) {
    switch (code[i]) {
      case 0: total += 17; break;
      case 1: total *= 7; break;
      case 2: total >>= 3; break;
      case 4: total -= 11; break;
      case 5: total ^= 23; break;
      case 6: total |= 16; break;
      default:
        if (code[i] == 255) return total;
        total += code[i];
    }
  }
}
#define PICK(name, value) int name(int x) { switch (value) { \\
  case 0: return 11; case 1: return 4; case 3: return 7; \\
  case 5: return 13; case 7: return 23; default: return 29; } }
PICK(masked, x & 7)
PICK(partial, x & 15)
PICK(signed_byte, (signed char)x)
PICK(offset, (x & 7) - 1)
int main(void) {
  unsigned char code[256];
  for (int i = 0; i < 256; ++i) {
    code[i] = i;
    printf("%u %d %d %d %d\\n", dispatch(code, i+1), masked(i), partial(i),
           signed_byte(i), offset(i));
  }
  printf("%u\\n", shared_increment(code));
}
""")
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-O0", "dispatch.c", "-o", "ref"],
                       cwd=self.folder, check=True)
        expected = subprocess.check_output([self.folder / "ref"])
        for option in ("-pie", "-no-pie"):
            done = self.cc("-O2", option, "dispatch.c")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual(subprocess.check_output([self.folder / "a.out"]), expected)
            assembly = subprocess.check_output(
                ["objdump", "-Mintel", "--no-show-raw-insn", "--disassemble=shared_increment",
                 self.folder / "a.out"], text=True)
            # PIC dispatch loads a table address relative to the instruction pointer.
            # A fixed executable indexes an array of absolute code addresses directly.
            if option == "-pie":
                pattern, width = r"lea\s+\w+,\[rip[^\]]*\]\s*#\s*([0-9a-f]+)", 4
            else:
                pattern, width = r"jmp\s+QWORD PTR \[\w+\*8\+0x([0-9a-f]+)\]", 8
            tables = {int(address, 16) for address in re.findall(pattern, assembly)}
            self.assertEqual(len(tables), 1, assembly[:1200])
            self.assertEqual(tables.pop() % width, 0)

    def test_loop_byte_copies(self):
        """Unaligned repeated words, scalar tails and a changing byte in the next loop."""
        (self.folder / "fill.c").write_text("""
#include <string.h>
void fill(unsigned char *p, int n, int r, int g, int b, int a) {
  unsigned char bytes[4] = {r, g, b, a};
  for (int i = 0; i < n; ++i) memcpy(p + 4*i, bytes, 4);
  for (int i = 0; i < n; ++i) {
    bytes[1] = i;
    memcpy(p + 4*(n+i), bytes, 4);
  }
}
int main(void) {
  unsigned char buf[8*67 + 2];
  for (int n = 0; n <= 67; ++n) {
    memset(buf, 71, sizeof buf);
    fill(buf + 1, n, -2, 0x123, 0x384, 0x1fe);
    if (buf[0] != 71 || buf[8*n+1] != 71) return 1;
    for (int i = 0; i < 2*n; ++i) {
      unsigned char *p = buf + 1 + 4*i;
      if (p[0] != 254 || p[1] != (i < n ? 35 : i-n) || p[2] != 132 || p[3] != 254) return 2;
    }
  }
  return 0;
}
""")
        done = self.cc("-O2", "fill.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        subprocess.run([self.folder / "a.out"], check=True)

    def test_real_texts(self):
        """The text of a real number gives the double and the float next to it."""
        self.like_the_host("real_texts.c")

    def test_function_results(self):
        """A function that returns another one sees its own parameters and lengths."""
        self.like_the_host("function_results.c")
        (self.folder / "row.c").write_text("""
#include <stdio.h>
static int (*last(int n, int m, int a[n][m]))[] { return (int (*)[])a[n - 1]; }
int main(void) { int a[2][3] = {{1, 2, 3}, {4, 5, 6}}; printf("%d", (*last(2, 3, a))[2]); return 0; }
""")
        done = self.cc("-O2", "row.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        self.assertEqual(subprocess.check_output([self.folder / "a.out"]), b"6")

    def test_rows_of_any_length(self):
        """Arrays whose rows have a length that only the running program knows, as in double a[n][m]."""
        self.like_the_host("linux/lengths.c")
        (self.folder / "member.c").write_text("int f(int n) { struct { int a[n]; } x; return sizeof x; }\n")
        self.refuse("array of variable length", "-c", "member.c")
        (self.folder / "file.c").write_text("int n; int a[n];\n")
        self.refuse("not a constant expression", "-c", "file.c")

    def like_the_host(self, name):
        """A test of the C frontend prints what it prints with the host's compiler."""
        source = Path(__file__).resolve().parents[1] / "frontends/c99/tests" / name
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-O1", source, "-o", "wanted"],
                       cwd=self.folder, check=True)
        wanted = subprocess.run([self.folder / "wanted"], capture_output=True, text=True, check=True).stdout
        for level in ("-O0", "-O2"):
            done = self.cc(level, str(source))
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout), (0, wanted), level)

    def test_repeated_products(self):
        """Each of many products is calculated once, also with others that look like it between its two uses."""
        factors = range(100003, 100603, 2)
        (self.folder / "same.c").write_text(
            "long same(long *p, long x) {\nlong s = 0;\n"
            + "".join(f"p[{at}] = x * {factor};\n" for at, factor in enumerate(factors))
            + "".join(f"s ^= x * {factor};\n" for factor in factors) + "return s;\n}\n"
            + "int printf(const char *, ...);\nint main(void) { long p[300]; printf(\"%ld\", same(p, 7)); return 0; }\n")
        done = self.cc("-O2", "same.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        wanted = 0
        for factor in factors:
            wanted ^= 7 * factor
        self.assertEqual(int(subprocess.check_output([self.folder / "a.out"])), wanted)
        code = subprocess.check_output(["objdump", "-Mintel", "-d", "--disassemble=same", self.folder / "a.out"], text=True)
        self.assertEqual(code.count("imul"), len(factors))

    def test_changed_operand(self):
        """A root is not used again after its variable got another number."""
        (self.folder / "root.c").write_text(r"""
#include <math.h>
#include <stdio.h>
__attribute__((noinline)) static double f16(double a, double b, int i, unsigned u) {
  double x = 1, y = 1, z = 0, t = 0;
  if (0 > z) z = (double)u;
  t = t * 0.5 + sqrt((sqrt(z) * (0.0 + (double)(float)(((double)i) * ((double)i)))));
  z = 0.01;
  t = t * 0.5 + sqrt(z);
  return t;
}
int main(void) { volatile double o = 1; printf("%.15g", f16(o,o,1,4)); }
""")
        for level in ("-O0", "-O1", "-O2"):
            done = self.cc(level, "root.c", "-lm")
            self.assertEqual((done.returncode, done.stderr), (0, ""), level)
            self.assertEqual(subprocess.check_output([self.folder / "a.out"]), b"0.1", level)

    def test_nested_loops(self):
        """Turns of an outer loop side by side give the bytes that they give one after another."""
        (self.folder / "nests.c").write_text(r"""
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
enum { SIDE = 23, SIZE = 3000 };
/* Volatile memory keeps every access in its place, so these are the wanted results. */
#define NESTS(S, T) \
__attribute__((noinline)) void rows##S(T *c, T *a, T *b, int n, int m, int w) { \
  for (int i = 0; i < 2; i++) for (int k = 0; k < n; k++) for (int j = 0; j < m; j++) c[i * w + j] += a[i * w + k] * b[k * w + j]; } \
__attribute__((noinline)) void sums##S(T *c, T *a, T *b, int n, int m, int w) { \
  for (int i = 0; i < n; i++) { double s = 0; for (int k = 0; k < m; k++) s += a[i * w + k] * b[k * w + i]; c[i] = s; } } \
__attribute__((noinline)) double after##S(T *c, T *a, T *b, int n, int m, int w) { \
  double s = 1, f = 0; int k = 0, j = 0; \
  for (k = 0; k < n; k++) { s = 0; f = a[k]; for (j = 0; j < m; j++) s += f * b[k * w + j]; c[k] = s; } \
  return s + f * k + j; } \
__attribute__((noinline)) void memory##S(T (*c)[SIDE], T (*a)[SIDE], T (*b)[SIDE], int n) { \
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { c[i][j] = 0; for (int k = 0; k < n; k++) c[i][j] += a[i][k] * b[k][j]; } } \
/* The head of a turn reads what that of the one before wrote. */ \
__attribute__((noinline)) void chain##S(T *c, T *b, int n, int m) { \
  static T last[SIDE + 1]; \
  for (int k = 0; k <= SIDE; k++) last[k] = 1; \
  for (int k = 0; k < n; k++) { last[k + 1] = b[k]; double f = last[k]; for (int j = 0; j < m; j++) c[j] += f * b[j]; } } \
/* The inner loop of a turn reads what that of the one before wrote, further on. */ \
__attribute__((noinline)) void grid##S(T (*c)[SIDE], int n, int m) { \
  for (int i = 1; i < n; i++) for (int j = 1; j < m; j++) c[i][0] += c[i - 1][j - 1] * 0.5 + c[i][j]; } \
/* It reads one element further, which the turn before has not written yet. */ \
__attribute__((noinline)) void line##S(T *c, T *a, int n, int m) { \
  for (int k = 0; k < n; k++) for (int j = 0; j < m; j++) c[j] = c[j] * 0.5 + c[j + 1] * a[k]; }
NESTS(_new, double)
NESTS(_old, volatile double)
/* What a turn has just written goes into its own sum. */
#define READS(S, T, V) \
__attribute__((noinline)) void S(V *a, V *b, V *c, int n, int m, int p, int w) { \
  T last = 1; \
  for (long k = 0; k < (long)n; k++) { \
    T s0 = 0, f0 = a[p], f1 = f0; \
    for (int j = 2; j < (int)m; j++) { a[j] -= f1 * c[2 * j + k]; s0 += a[j]; } \
    b[p * w + k] += s0; last = a[p]; } \
  b[299] += last; }
#define READ(name, T) READS(name##_new, T, T) READS(name##_old, T, volatile T) \
static int name(void) { \
  static T x[3][300], y[3][300]; \
  int fine = 1; \
  for (int n = 0; n < 12; n++) for (int m = 0; m < 30; m++) { \
    for (int i = 0; i < 900; i++) x[0][i] = y[0][i] = (T)(i * 7919 % 201 - 100) / 4; \
    name##_new(x[0], x[1], x[2], n, m, 1, 24); \
    name##_old(y[0], y[1], y[2], n, m, 1, 24); \
    if (memcmp(x, y, sizeof x)) { printf("%s %d %d\n", #name, n, m); fine = 0; } } \
  return fine; }
READ(back_double, double)
READ(back_float, float)
READ(back_int, int)
READ(back_long, long)
/* Two sums next to each other, which may be in the middle of a row that they read. */
typedef union { struct { double re, im; }; unsigned part[4]; } Pair;
#define PAIRS(S, T) \
__attribute__((noinline)) void pairs##S(T *y, T *a, T *x, int n, int m) { \
  for (int i = 0; i < n; i++) for (int k = 0; k < m; k++) { \
    y[i].re += a[i * m + k].re * x[k].re - a[i * m + k].im * x[k].im; \
    y[i].im += a[i * m + k].re * x[k].im + a[i * m + k].im * x[k].re; } } \
/* What changes one half of a sum. */ \
__attribute__((noinline)) void halves##S(T *y, T *x, int n, int m) { \
  for (int i = 0; i < n; i++) for (int k = 0; k < m; k++) { \
    y[i].im += x[k].re; y[i].part[3] ^= k; } }
PAIRS(_new, Pair)
PAIRS(_old, volatile Pair)
static int pairs(void) {
  static Pair x[400], y[400];
  static const int places[][3] = {{0, 40, 160}, {0, 1, 160}, {40, 30, 160}, {60, 0, 61}, {0, 100, 2}, {101, 100, 160}};
  int fine = 1;
  for (int p = 0; p < 6; p++) for (int n = 0; n < 10; n++) for (int m = 0; m < 22; m += m < 3 ? 1 : 6) for (int k = 0; k < 2; k++) {
    const int *at = places[p];
    for (int i = 0; i < 800; i++) (&x->re)[i] = (&y->re)[i] = (i * 7919 % 201 - 100) / 7.0;
    if (k) halves_new(x + at[0], x + at[2], n, m), halves_old(y + at[0], y + at[2], n, m);
    else pairs_new(x + at[0], x + at[1], x + at[2], n, m), pairs_old(y + at[0], y + at[1], y + at[2], n, m);
    if (memcmp(x, y, sizeof x)) { printf("pairs %d %d %d %d\n", p, n, m, k); fine = 0; } }
  return fine;
}
/* An int that wraps goes 16 GiB back. */
#define WRAPS(S, T) \
__attribute__((noinline)) void inner##S(T *c, T *b, T *f, int n, int m, int from) { \
  for (int k = 0; k < n; k++) for (int j = 0; j < m; j++) c[j] += f[k] * b[from + j]; } \
__attribute__((noinline)) void outer##S(T *c, T *b, T *f, int n, int m, int from, int w) { \
  for (int k = 0; k < n; k++) for (int j = 0; j < m; j++) c[j] += f[k] * b[from + k * w + j]; } \
/* These go into vectors. */ \
__attribute__((noinline)) void flat##S(T *c, T *b, T *f, int n, int m, int from, int w) { \
  int more = f[0]; for (int j = 0; j < m; j++) c[j] += b[from + n * w + j] ^ more; } \
__attribute__((noinline)) void late##S(T *c, T *b, T *f, int n, int m, int from, int w) { \
  int more = f[1]; for (long j = n; j < m; j++) c[j] = b[(unsigned)from + (unsigned)j - w] - more; } \
__attribute__((noinline)) void both##S(T *c, T *b, T *f, int n, int m, int from, int w) { \
  int more = f[2]; for (unsigned j = n; j < (unsigned)m; j++) c[(int)(j + w) - w] += b[(int)(from + j)] - more; }
WRAPS(_new, int)
WRAPS(_old, volatile int)
static double first[SIZE], second[SIZE];
static double value(int i) {
  static const double sizes[] = {1, 1e-3, 4096, 1e7, 1e-9, 0.1, 3, 1e12};
  return (i * 7919 % 201 - 100) * sizes[i * 31 % 8] / 64;
}
static void fill(void) { for (int i = 0; i < SIZE; i++) first[i] = second[i] = value(i); }
static int same(const char *name, int n, int m, int place) {
  if (!memcmp(first, second, sizeof first)) return 1;
  printf("%s %d %d %d\n", name, n, m, place);
  return 0;
}
static void fill_ints(int *p, int *end) { for (; p < end; p++) *p = (int)((unsigned)(p - end) * 2654435761u >> 20); }
static unsigned hash(const int *p, const int *end) { unsigned h = 0; for (; p < end; p++) h = h * 31 + (unsigned)*p; return h; }
static int wraps(void) {
  size_t half = (size_t)4 << 31, more = 1 << 16;
  char *all = mmap(NULL, 2 * half + 2 * more, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  int fine = 1;
  if (all == MAP_FAILED) return 1; /* This computer does not have the addresses. */
  int *low = (int *)(all + more), *b = (int *)(all + more + half), *high = (int *)(all + more + 2 * half);
  static void (*const nests[][2])(int *, int *, int *, int, int, int, int) = {
    {(void *)outer_new, (void *)outer_old}, {(void *)flat_new, (void *)flat_old},
    {(void *)late_new, (void *)late_old}, {(void *)both_new, (void *)both_old}};
  for (int k = 0; k < 5; k++) for (int shift = -3; shift < 60; shift++) {
    unsigned got[2];
    for (int old = 0; old < 2; old++) {
      int *c = low - shift, f[8] = {3, -1, 7, 2, 5, -9, 4, 1};
      fill_ints(low - 100, low + 200);
      fill_ints(high - 200, high);
      if (k < 4) nests[k][old](c, b, f, 7, 40, 2147483647 - (k == 1 ? 168 : 0) - (k ? shift : 70), 24);
      else if (old) inner_old(c, b, f, 7, 40, 2147483647 - 10);
      else inner_new(c, b, f, 7, 40, 2147483647 - 10);
      got[old] = hash(low - 100, low + 200);
    }
    if (got[0] != got[1]) { printf("wrap %d %d\n", k, shift); fine = 0; }
  }
  munmap(all, 2 * half + 2 * more);
  return fine;
}
int main(void) {
  static const int places[][3] = {{0, 1000, 2000}, {0, 0, 2000}, {0, 1000, 0}, {1, 0, 2000}, {1000, 2000, 999},
                                  {1000, 2000, 1000 - SIDE}, {1000, 2000, 1000 + SIDE}, {1000, 1017, 1300}, {500, 500, 500}};
  int fine = wraps() & pairs() & back_double() & back_float() & back_int() & back_long();
  for (int p = 0; p < 9; p++) for (int n = 0; n < SIDE; n++) for (int m = 0; m < SIDE; m++) {
    double *x[3], *y[3];
    for (int i = 0; i < 3; i++) { x[i] = first + places[p][i]; y[i] = second + places[p][i]; }
#define TRY(name, ...) fill(); __VA_ARGS__; fine &= same(name, n, m, p)
    TRY("rows", rows_new(x[0], x[1], x[2], n, m, SIDE), rows_old(y[0], y[1], y[2], n, m, SIDE));
    TRY("sums", sums_new(x[0], x[1], x[2], n, m, SIDE), sums_old(y[0], y[1], y[2], n, m, SIDE));
    double r[2];
    TRY("after", r[0] = after_new(x[0], x[1], x[2], n, m, SIDE), r[1] = after_old(y[0], y[1], y[2], n, m, SIDE));
    fine &= !memcmp(r, r + 1, sizeof *r);
    TRY("chain", chain_new(x[0], x[1], n, m), chain_old(y[0], y[1], n, m));
    TRY("grid", grid_new((void *)x[0], n, m), grid_old((void *)y[0], n, m));
    TRY("line", line_new(x[0], x[1], n, m), line_old(y[0], y[1], n, m));
    if (m) continue;
    TRY("memory", memory_new((void *)x[0], (void *)x[1], (void *)x[2], n), memory_old((void *)y[0], (void *)y[1], (void *)y[2], n));
  }
  return !fine;
}
""")
        for level in ("-O0", "-O2"):
            done = self.cc(level, "-fwrapv", "nests.c")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
            self.assertEqual((ran.returncode, ran.stdout[:500]), (0, ""), level)

    def test_sums_in_memory(self):
        """Four sums side by side stay in registers without copies, also those of an array that is in memory."""
        (self.folder / "sums.c").write_text(r"""
#include <stdio.h>
enum { N = 30 };
static double a[N][N], b[N][N], c[N][N], d[N][N];
__attribute__((noinline)) void memory(void) {
  for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) for (int k = 0; k < N; k++) c[i][j] += a[i][k] * b[k][j]; }
__attribute__((noinline)) void local(void) {
  for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) {
    double s = d[i][j]; for (int k = 0; k < N; k++) s += a[i][k] * b[k][j]; d[i][j] = s; } }
int main(void) {
  for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) { a[i][j] = i % 7 - j / 3.0; b[i][j] = j % 5 + i / 7.0; c[i][j] = d[i][j] = i - j; }
  memory(); local();
  for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) {
    volatile double s = i - j;
    for (int k = 0; k < N; k++) s += a[i][k] * b[k][j];
    if (c[i][j] != s || d[i][j] != s) return printf("%d %d %a %a %a\n", i, j, c[i][j], d[i][j], s), 1; }
  return 0; }
""")
        done = self.cc("-O2", "sums.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (0, ""))
        for name in ("memory", "local"):
            code = subprocess.check_output(["objdump", "-Mintel", "-d", f"--disassemble={name}", self.folder / "a.out"], text=True)
            inner = re.search(r"mulsd.*?\bj[a-z]+ ", code, re.DOTALL).group()
            self.assertEqual((inner.count("mulsd"), inner.count("addsd")), (4, 4), inner)
            self.assertNotRegex(inner, r"movsd +QWORD PTR")
            self.assertLessEqual(inner.count("movaps"), 3, inner)

    def test_rows_of_flat_arrays(self):
        """An inner loop calculates no int indexes for the rows of outer turns side by side, which are lanes if they can be."""
        (self.folder / "flat.c").write_text(r"""
#include <stdio.h>
#define LOOPS(S, T, E) \
__attribute__((noinline)) void columns##S(T *c, T *a, T *b, int n) { \
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { \
    E s = 0; for (int k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j]; c[i * n + j] = s; } } \
__attribute__((noinline)) void filter##S(T *y, T *x, T *h, int n, int m) { \
  for (int i = 0; i < n; i++) { E s = i; for (int k = 0; k < m; k++) s += x[i + k] * h[k]; y[i] = s; } } \
__attribute__((noinline)) void product##S(T *y, T *a, T *x, int n, int m) { \
  for (int i = 0; i < n; i++) { E s = 0; for (int k = 0; k < m; k++) s += a[i * m + k] * x[k]; y[i] = s; } } \
__attribute__((noinline)) void back##S(T *y, T *a, T *x, int n, int m) { \
  for (int i = 0; i < n; i++) { E s = 0; for (int k = 1; m > k; k++) s += a[(m - k) * n + i] * x[m - k]; y[i] = s; } } \
/* Two sums, factors of each outer turn and of all of them, and a value of the last inner turn */ \
__attribute__((noinline)) E mixed##S(T *y, T *a, T *x, int n, int m, E f) { \
  E last = 0; \
  for (int i = 0; i < n; i++) { \
    E s = x[i], t = 1, g = a[3 * i], v = 0; \
    for (int k = 0; k < m; k++) { v = a[k * n + i] - f; s = s * f + v * g; t -= 0.25f * v / x[i + 80]; } \
    y[i] += s; y[i + 50] = t; last = v; } \
  return last; } \
__attribute__((noinline)) void memory##S(T *y, T *a, T *x, int n, int m) { \
  for (int i = 0; i < n; i++) for (int k = 0; k < m; k++) y[i] = y[i] * 0.5f + a[k * n + i] * x[k]; } \
__attribute__((noinline)) void lines##S(T (*c)[40], T (*a)[40], T (*b)[40], int n) { \
  for (int i = 0; i < 2; i++) for (int j = 0; j < n; j++) { \
    E s = 0; for (int k = 0; k < 19; k++) s += a[i][k] * b[k][j]; c[i][j] = s; } }
#define TEST(T) LOOPS(_new_##T, T, T) LOOPS(_old_##T, volatile T, T) \
static int test_##T(void) { \
  static T a[2000], x[200], y[2][2000]; \
  for (int i = 0; i < 2000; i++) a[i] = (i * 7919 % 201 - 100) / 7.0; \
  for (int i = 0; i < 200; i++) x[i] = i / 3.0 - 20; \
  for (int n = 0; n < 35; n++) for (int m = 0; m < 23; m += 3) { \
    columns_new_##T(y[0], a, a + 700, n % 23); columns_old_##T(y[1], a, a + 700, n % 23); \
    filter_new_##T(y[0] + 600, a, x, n, m); filter_old_##T(y[1] + 600, a, x, n, m); \
    product_new_##T(y[0] + 700, a, x, n, m); product_old_##T(y[1] + 700, a, x, n, m); \
    back_new_##T(y[0] + 800, a, x, n, m); back_old_##T(y[1] + 800, a, x, n, m); \
    memory_new_##T(y[0] + 900, a, x, n, m); memory_old_##T(y[1] + 900, a, x, n, m); \
    lines_new_##T((void *)(y[0] + 1200), (void *)a, (void *)(a + 80), n); \
    lines_old_##T((void *)(y[1] + 1200), (void *)a, (void *)(a + 80), n); \
    y[0][1100] = mixed_new_##T(y[0] + 1000, a, x, n, m, 0.75f); y[1][1100] = mixed_old_##T(y[1] + 1000, a, x, n, m, 0.75f); \
    for (int i = 0; i < 2000; i++) if (y[0][i] != y[1][i]) return printf("%s %d %d %d\n", #T, n, m, i), 1; } \
  return 0; }
TEST(double)
TEST(float)
int main(void) { return test_double() | test_float(); }
""")
        done = self.cc("-O2", "-fwrapv", "flat.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (0, ""))
        for name, packed in (("columns", 1), ("filter", 1), ("product", 0), ("memory", 1), ("mixed", 1), ("lines", 1)):
            for kind, letter in (("double", "d"), ("float", "s")):
                code = subprocess.check_output(["objdump", "-Mintel", "-d", f"--disassemble={name}_new_{kind}", self.folder / "a.out"], text=True)
                inner = re.search(rf"mul[sp]{letter}.*?\bj[a-z]+ ", code, re.DOTALL).group()
                self.assertNotRegex(inner, r"movsx|imul|shl", inner)
                self.assertEqual(f"mulp{letter}" in inner, bool(packed), name)

    def test_two_rows_at_once(self):
        """Three loops do two turns of the first one at once unless one turn writes what the other one touches."""
        (self.folder / "rows.c").write_text(r"""
#include <limits.h>
#include <stdio.h>
#include <string.h>
#define LOOPS(S, T, E) \
__attribute__((noinline)) void plain##S(T *c, T *a, T *b, int n, int m, int l, int w) { \
  for (int i = 0; i < n; i++) for (int k = 0; k < m; k++) { \
    E f = a[i * w + k]; for (int j = 0; j < l; j++) c[i * w + j] += f * b[k * w + j]; } } \
/* A row is new, and the turns use what they give, or one gives it to the next one. */ \
__attribute__((noinline)) void clears##S(T *c, T *a, T *b, int n, int m, int l, int w, int next) { \
  for (int i = 0; i < n; i++) { \
    for (int j = 0; j < l; j++) c[i * w + j] = i; \
    for (int k = 0; k < m; k++) for (int j = 0; j < l; j++) c[i * w + j] += a[i * w + k] * b[k * w + j]; \
    a[i * w + next] = c[i * w + 3]; } } \
/* The test of the loop is also a number. */ \
__attribute__((noinline)) void tells##S(T *c, T *a, T *b, int n, int m, int l, int w) { \
  for (int i = 0; i < n; i++) { \
    for (int k = 0; k < m; k++) for (int j = 0; j < l; j++) c[i * w + j] += a[i * w + k] * b[k * w + j]; \
    c[i * w + 1] = i + 1 < n; } } \
/* One variable for two numbers, rows from the last one on, and something that is needed later */ \
__attribute__((noinline)) E again##S(T *c, T *a, T *b, int n, int m, int l, long w) { \
  E x, f = 0; int j, k = 0; \
  for (int i = 0; i < n; i++) for (k = 1; k < 10; k++) { \
    f = a[(n - i) * w + k]; \
    for (j = 0; j < 17; j++) { x = b[k * w + j]; c[(n - i) * w + j] += f * x; x = b[k * w + j + 1]; c[(n - i) * w + j] -= x; } } \
  return f + k; } \
/* What a turn of k gives to the next one is the same for all rows. */ \
__attribute__((noinline)) void gives##S(T *c, T *a, T *b, int n, int m, int l, int w) { \
  for (int i = 0; i < n; i++) { E last = 1; for (int k = 0; k < m; k++) { \
    E f = a[i * w + k] * last; last = b[k * w + 1]; \
    for (int j = 0; j < l; j++) c[i * w + j] += f * b[k * w + j]; } } } \
/* k * 2 * INT_MIN is always 0, so all turns of k read the same row. */ \
__attribute__((noinline)) void wraps##S(T *c, T *a, T *b, int n, int m, int l, int w, int none) { \
  for (int i = 0; i < n; i++) for (int k = 0; k < m; k++) { \
    E f = a[i * w + k]; for (int j = 0; j < l; j++) c[i * w + j] += f * b[k * 2 * none + j]; } } \
static void all##S(double *at, int o, int p, int q, int n, int m, int l, int w, int which) { \
  if (which == 0) plain##S(at + o, at + p, at + q, n, m, l, w); \
  if (which == 1) clears##S(at + o, at + p, at + q, n, m, l, w, n % 2 ? 1 : w); \
  if (which == 2) at[1999] = again##S(at + o, at + p, at + q, n, m, l, w); \
  if (which == 3) wraps##S(at + o, at + p, at + q, n, m, l, w, INT_MIN); \
  if (which == 4) gives##S(at + o, at + p, at + q, n, m, l, w); \
  if (which == 5) tells##S(at + o, at + p, at + q, n, m, l, w); }
LOOPS(_new, double, double)
LOOPS(_old, volatile double, double)
int main(void) {
  static double old[2000], new[2000], fill[2000];
  static const int places[] = {300, 301, 317, 320, 340, 600, 1000, 1400}, widths[] = {20, 17, 16};
  enum { PLACES = sizeof places / sizeof *places };
  for (int i = 0; i < 2000; i++) fill[i] = (i * 7919 % 201 - 100) * (i % 5 ? 1 : 4096) / 7e4;
  for (int way = 0; way < PLACES * PLACES * PLACES; way++) for (int turns = 0; turns < 6; turns++) for (int which = 0; which < 6; which++) {
    int o = places[way % PLACES], p = places[way / PLACES % PLACES], q = places[way / PLACES / PLACES];
    int w = widths[(way + turns) % 3], l = 14 + (way + turns * 3 + which) % 6, m = 7 + (way * 5 + turns + which) % 6;
    memcpy(old, fill, sizeof old); memcpy(new, fill, sizeof new);
    all_new(new, o, p, q, turns, m, l, w, which); all_old(old, o, p, q, turns, m, l, w, which);
    for (int i = 0; i < 2000; i++) if (new[i] != old[i] && (new[i] == new[i] || old[i] == old[i]))
      return printf("%d: %d %d %d, %d %d %d %d: %d\n", which, o, p, q, turns, m, l, w, i), 1; }
  return 0; }
""")
        done = self.cc("-O2", "-fwrapv", "rows.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (0, ""))
        for name, factors in (("plain", 16), ("clears", 16), ("gives", 4)):
            code = subprocess.check_output(["objdump", "-Mintel", "-d", f"--disassemble={name}_new", self.folder / "a.out"], text=True)
            loops = [part for part in re.split(r"\bj[a-z]+ .*", code) if part.count("mulpd") == factors]
            self.assertTrue(loops, name)  # four turns of k if they can, for two rows and two vectors of each

    def test_many_factors(self):
        """The turns that vectors leave over calculate with the same factors, which need no place on the stack."""
        (self.folder / "factors.c").write_text(r"""
#include <stdio.h>
#include <string.h>
#define FACTORS(S, T, V) \
static V S##_c[50], S##_d[50], S##_b[200]; \
__attribute__((noinline)) void S(const T *f, int n) { \
  V *c = S##_c, *d = S##_d, *b = S##_b; \
  T p = f[0], q = f[1], r = f[2], s = f[3], t = f[4], u = f[5], v = f[6], w = f[7]; \
  for (int j = 0; j < n; j++) { \
    T x = b[j], g = c[j] + p * x, h = d[j] + q * x; \
    x = b[j + 50]; g += r * x; h += s * x; \
    x = b[j + 100]; g += t * x; h += u * x; \
    x = b[j + 150]; c[j] = g + v * x; d[j] = h + w * x; } }
#define TRY(T) FACTORS(T##_new, T, T) FACTORS(T##_old, T, volatile T) \
static int try_##T(void) { \
  int fine = 1; \
  for (int i = 0; i < 200; i++) T##_new_b[i] = T##_old_b[i] = (T)(i * 7919 % 201 - 100) / 7; \
  for (int n = 0; n < 50; n++) { \
    T f[8]; \
    for (int i = 0; i < 8; i++) f[i] = (T)(n - 3 * i) / 3; \
    T##_new(f, n); T##_old(f, n); \
    if (memcmp(T##_new_c, (T *)T##_old_c, sizeof T##_new_c) || memcmp(T##_new_d, (T *)T##_old_d, sizeof T##_new_d)) { \
      printf("%s %d\n", #T, n); fine = 0; } } \
  return fine; }
TRY(double) TRY(float)
int main(void) { return !(try_double() & try_float()); }
""")
        done = self.cc("-O2", "factors.c")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        ran = subprocess.run([self.folder / "a.out"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (0, ""))
        for name in ("double_new", "float_new"):
            code = subprocess.check_output(["objdump", "-Mintel", "-d", f"--disassemble={name}", self.folder / "a.out"], text=True)
            self.assertIn("mulp", code)
            self.assertEqual([line for line in code.splitlines() if "xmm" in line and "[rsp" in line], [])

    def test_float_limits(self):
        """Limits, signs and copied structs give the bits that an unoptimized build gives."""
        (self.folder / "limits.c").write_text(r"""
#include <math.h>
#include <stdio.h>
#include <string.h>
#define TESTS(t, S, U) \
static inline t c0##S(t x) { return x < 0 ? 0 : (x > 1 ? 1 : x); } \
static inline t c1##S(t x) { return x > 1 ? 1 : (x < 0 ? 0 : x); } \
static inline t c2##S(t x) { return x > 0 ? (x < 1 ? x : 1) : 0; } \
static inline t c3##S(t x) { return x < 1 ? (x > 0 ? x : 0) : 1; } \
static inline t c4##S(t x) { return 0 > x ? 0 : (1 < x ? 1 : x); } \
static inline t c5##S(t x) { return !(x >= 0) ? 0 : (x > 1 ? 1 : x); } \
typedef struct { t x, y, z, w; } V##S; \
static V##S turn##S(V##S v) { V##S r = {v.y, v.x, -v.z, v.w}; return r; } \
static void show##S(t r) { U u = 1; if (r == r) memcpy(&u, &r, sizeof u); printf(" %llx", (unsigned long long)u); } \
CLAMPS(t, S, c0) CLAMPS(t, S, c1) CLAMPS(t, S, c2) CLAMPS(t, S, c3) CLAMPS(t, S, c4) CLAMPS(t, S, c5) \
__attribute__((noinline)) void bounds##S(t x, t m, t *p) { \
  t a = x, b = x, c = x, d = x, e = x, f = x; \
  if (a > m) a = m; if (m > b) b = m; if (!(c > m)) c = m; if (!(d < m)) d = m; if (e > 0) e = 0; if (f < 1) f = 1; \
  V##S v = turn##S(turn##S((V##S){a, b, c, d})); \
  if (x > m) *p = m; /* an arm that only writes memory */ \
  show##S(v.x); show##S(v.y); show##S(v.z); show##S(v.w); show##S(e); show##S(f); \
  show##S(-x); show##S((t)fabs(x) - m); }
#define CLAMPS(t, S, F) __attribute__((noinline)) void F##t(t x, t m) { \
  t c = F##S(x - m); \
  printf(" %d%d%d%d%d%d%d%d", c <= 0, c > 0, c < 0, c >= 1, c < (t)0.3, (t)0.3 >= c, !(0 < c), c == 1); \
  if (c <= 0) { show##S(x); return; } \
  show##S(c * 2); }
TESTS(float, f, unsigned)
TESTS(double, d, unsigned long long)
int main(void) {
  double v[] = {0, -0.0, 1, -1, 2.5, -2.5, 0.3, 1e30, -1e30, 1e-40, INFINITY, -INFINITY, NAN};
  for (int i = 0; i < 13; i++) for (int j = 0; j < 13; j++) {
    float x = v[i], m = v[j], p = 5;
    double q = 5;
    boundsf(x, m, &p); boundsd(v[i], v[j], &q);
    c0float(x, m); c1float(x, m); c2float(x, m); c3float(x, m); c4float(x, m); c5float(x, m);
    c0double(v[i], v[j]); c1double(v[i], v[j]); c2double(v[i], v[j]);
    c3double(v[i], v[j]); c4double(v[i], v[j]); c5double(v[i], v[j]);
    showf(p); showd(q); puts("");
  }
}
""")
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-w", "-O0", "limits.c", "-lm", "-o", "plain"],
                       cwd=self.folder, check=True)
        done = self.cc("-O2", "limits.c", "-lm", "-o", "limits")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        plain, limits = (subprocess.run([self.folder / name], capture_output=True, text=True, check=True).stdout
                         for name in ("plain", "limits"))
        self.assertEqual(limits.splitlines(), plain.splitlines())

    def test_reuses_wide_masks(self):
        """The mask stays available for the next word even when the first result changes."""
        (self.folder / "mask.c").write_text("""
#include <stdint.h>
#define MASK UINT64_C(0x8080808080808080)
uint64_t combine(uint64_t a, uint64_t b, uint64_t c) {
  a &= MASK;
  b &= MASK;
  c &= MASK;
  return a + (b >> 1) + (c >> 2);
}
""")
        done = self.cc("-O2", "-c", "mask.c", "-o", "mask.o")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        self.assertEqual((self.folder / "mask.o").read_bytes().count(b"\x80" * 8), 1)
        (self.folder / "use.c").write_text("""
#include <stdint.h>
uint64_t combine(uint64_t, uint64_t, uint64_t);
int main(void) {
  return combine(UINT64_MAX, 0xff00, 0xabcde) != UINT64_C(0x808080808080e0a0);
}
""")
        done = self.cc("-O2", "use.c", "mask.o", "-o", "check")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        subprocess.run([self.folder / "check"], check=True)

    def test_divides_by_constants(self):
        """The multiplications that stand for divisions, at the numbers where a quotient changes."""
        divisors = [3, 5, 6, 7, 10, 13, 14, 17, 26, 28, 60, 100, 127, 641, 1000, 3600, 65535, 65537, 100000,
                    1000000007, 2147483647]
        functions = "".join(f"""
__attribute__((noinline)) void by{d}(uint32_t x, uint32_t y) {{
  int32_t a = (int32_t)x, b = (int32_t)y;
  bad += x / {d} != x / divisor || x % {d} != x % divisor || a / {d} != a / (int32_t)divisor;
  bad += a % {d} != a % (int32_t)divisor || a / -{d} != a / -(int32_t)divisor || b / {d} != b / (int32_t)divisor;
}}""" for d in divisors)
        calls = "".join(f"""
  divisor = {d};
  for (uint32_t k = 0; k < 400; k++) {{
    uint32_t q = k < 100 ? k : k < 200 ? UINT32_MAX / {d} - (k - 100) : k < 300 ? 2147483648u / {d} + 50 - (k - 200)
                                       : k * 2654435761u / {d};
    by{d}(q * {d}, 0 - q * {d});
    by{d}(q * {d} - 1, 1 - q * {d});
    by{d}(q * {d} + {d - 1}, 2147483648u);
  }}""" for d in divisors)
        (self.folder / "divide.c").write_text(f"""
#include <stdint.h>
volatile uint32_t divisor;
int bad;{functions}
int main(void) {{{calls}
  return bad != 0;
}}
""")
        done = self.cc("-O2", "divide.c", "-o", "divide")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        subprocess.run([self.folder / "divide"], check=True)

    def test_moves_choices_and_loads(self):
        """What a loop chooses, adds and loads the same way in every turn, also with calls and stores in it."""
        (self.folder / "choices.c").write_text(r"""
#include <math.h>
#include <stdio.h>
typedef struct { float w, h, c[4]; } Box;
static float shift = 0.5f;
__attribute__((noinline)) static void change(Box *b, int i) { if (i % 5 == 3) b->c[i % 4] += shift; }
__attribute__((noinline)) static float paint(unsigned char *p, Box *b, int n, int swap, float y, float bw) {
  float sum = 0;
  for (int i = 0; i < n; i++) {
    int r = swap ? 2 : 0, l = swap ? 0 : 2;
    float x = i - y, m = b->w < b->h ? b->w : b->h, inset = bw + 0.5f, half = y - bw;
    float tl = b->c[0], tr = b->c[1], br = b->c[2], bl = b->c[3];
    if (fabsf(x) <= half - inset && i & 1) { p[4 * i + 1] = 7; continue; }
    float q = x < 0 ? (y < 0 ? tl : bl) : (y < 0 ? tr : br);
    if (q > m) q = m;
    p[4 * i + r] = i;
    p[4 * i + l] = 3 * i;
    sum += q * (half - inset) + fabsf(y) - m;
    if (i % 7 == 6) change(b, i);
  }
  return sum;
}
/* The load may not go behind the store in front of the branch. */
__attribute__((noinline)) static int late(int *p, int *q, int c) { int a = *p, b = *q; *q = 9; return c ? a : b * 2; }
/* The operand changes on the way to the branch. */
__attribute__((noinline)) static float turned(float a, float b, int c) {
  float s = a * b;
  a += 1;
  if (c) return a + s;
  return a;
}
int main(void) {
  for (int swap = 0; swap < 2; swap++) {
    for (int k = -4; k < 5; k++) {
      unsigned char p[160] = {0};
      Box b = {k * 1.5f + (k == 4 ? NAN : 0), 2.5f, {1, 2, 3, k}};
      printf("%d %d %.6f", swap, k, paint(p, &b, 40, swap, k * 0.75f, 0.25f * k));
      for (int i = 0; i < 160; i++) printf(" %d", p[i]);
      printf(" %.6f\n", b.c[0] + b.c[1] * 3 + b.c[2] * 5);
    }
  }
  int a = 4, b = 5;
  int first = late(&a, &a, 1);
  int second = late(&b, &b, 0);
  printf("%d %d %d\n", first, second, late(&a, &b, 0));
  printf("%.3f %.3f\n", turned(2, 3, 1), turned(2, 3, 0));
}
""")
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-w", "-O0", "choices.c", "-lm", "-o", "plain"],
                       cwd=self.folder, check=True)
        done = self.cc("-O2", "choices.c", "-lm", "-o", "choices")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        plain, choices = (subprocess.run([self.folder / name], capture_output=True, text=True, check=True).stdout
                          for name in ("plain", "choices"))
        self.assertEqual(choices.splitlines(), plain.splitlines())
        self.assertEqual(len(plain.splitlines()), 20)

    def test_compiles_c(self):
        """Without a PATH, no other compiler, assembler or linker can help."""
        for level in ("-O0", "-O2"):
            alone = self.program("a.out", level, "-j1", "main.c", "twice.c", "-lm", PATH="")
            self.assertEqual(alone, self.program("a.out", level, "-j", "2", "main.c", "twice.c", "-lm",
                                                 PATH=""))
            self.program("mixed", level, "main.c", "twice.o", "-lm", "-o", "mixed", PATH="")
            self.program("moves", level, "-pie", "main.c", "twice.c", "-lm", "-o", "moves", PATH="")

    def test_parallel_link_order(self):
        """The busiest unit is last and a system object separates the C inputs."""
        (self.folder / "tiny.c").write_text("int small(void) { return 1; }\n")
        (self.folder / "data.c").write_text("int data = 7;\n")
        inputs = ("data.c", "twice.o", "tiny.c", "main.c", "-lm")
        serial = self.program("a.out", "-j1", *inputs)
        self.assertEqual(serial, self.program("a.out", "-j2", *inputs))
        sources = ("data.c", "tiny.c", "main.c")
        objects = [self.folder / Path(name).with_suffix(".o") for name in sources]
        for jobs in ("-j1", "-j2"):
            done = self.cc("-c", jobs, *sources)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            contents = [path.read_bytes() for path in objects]
            if jobs == "-j1":
                expected = contents
                for path in objects:
                    path.unlink()
            else:
                self.assertEqual(expected, contents)

    def test_worker_slots(self):
        """Use a private pool so other builds cannot change which slots are free."""
        (self.folder / "workers.c").write_text("""
#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#define zx_error(...) abort()
#include "c_workers.h"
int main(void) {
  int first[2], next[2], extra[2];
  assert(worker_capacity() == 1);
  assert(lease_workers("pool", first, 2, 5) == 2);
  assert(lease_workers("pool", next, 2, 5) == 2);
  assert(lease_workers("pool", extra, 2, 4) == 0);
  close(first[1]);
  assert(lease_workers("pool", extra, 2, 4) == 1);
  return 0;
}
""")
        driver = Path(__file__).resolve().parents[1] / "driver"
        done = self.cc("-I", driver, "workers.c", "-o", "workers")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        subprocess.run([self.folder / "workers"], cwd=self.folder, check=True,
                       env=dict(os.environ, ZIRAN_BUILD_JOBS="1"))
        done = self.cc("-j2", "main.c", "twice.c", "-lm", ZIRAN_BUILD_JOBS="0")
        self.assertEqual(done.returncode, 1)
        self.assertIn("ZIRAN_BUILD_JOBS must be a positive integer", done.stderr)

    def test_knows_the_standard(self):
        (self.folder / "standard.c").write_text("""
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
#ifdef __STRICT_ANSI__
  printf("strict ");
#endif
  printf("%ld", __STDC_VERSION__);
  return 0;
}
""")
        for standard, version in (("99", 199901), ("11", 201112), ("17", 201710)):
            for kind, words in (("c", "strict "), ("gnu", "")):
                done = self.cc(f"-std={kind}{standard}", "standard.c", "-o", "standard")
                self.assertEqual((done.returncode, done.stderr), (0, ""))
                self.assertEqual(subprocess.check_output([self.folder / "standard"], text=True),
                                 f"{words}{version}")

    def test_knows_whether_it_optimizes(self):
        (self.folder / "level.c").write_text("""
#ifdef __OPTIMIZE__
int main(void) { return 1; }
#else
int main(void) { return 0; }
#endif
""")
        for levels, expected in (([], 0), (["-O0"], 0), (["-O2", "-O0"], 0), (["-O1"], 1), (["-Os"], 1)):
            done = self.cc(*levels, "level.c", "-o", "level")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual(subprocess.run([self.folder / "level"]).returncode, expected, levels)

    def test_compares_strings(self):
        """The first bytes get compared without a call, and strcmp counts them as unsigned."""
        (self.folder / "strings.c").write_text("""
#include <string.h>
static int expected(const char *a, const char *b) {
  for (; *a && *a == *b; a++, b++) {}
  return (unsigned char)*a - (unsigned char)*b;
}
static int sign(int x) { return (x > 0) - (x < 0); }
/* The result is tested for 0 and its sign counts too. */
__attribute__((noinline)) static int both_ways(const char *a, const char *b) {
  int order = strcmp(a, b);
  if (!order) return 5;
  return order < 0 ? 1 : 2;
}
/* It lives on into the next turns, also when there is no call in them. */
__attribute__((noinline)) static int last_difference(const char **texts, const char *text) {
  int differs = 0, found = 0;
  for (int i = 0; i < 10; i++) {
    if (differs) found += i;
    if (i % 3 != 1) differs = strcmp(texts[i], text);
  }
  return differs != 0 ? found : -found;
}
int main(void) {
  static const char *texts[] = {"", "a", "ab", "b", "abc", "\\x7f", "\\x80", "\\xff", "\\xff\\x80", "a\\xff"};
  int (*volatile call)(const char *, const char *) = strcmp;
  int wrong = 0, equal = 0;
  for (int i = 0; i < 10; i++) {
    for (int k = 0; k < 10; k++) {
      wrong += sign(strcmp(texts[i], texts[k])) != sign(expected(texts[i], texts[k]));
      wrong += sign(call(texts[i], texts[k])) != sign(expected(texts[i], texts[k]));
      equal += !strcmp(texts[i], texts[k]);
      if (strcmp(texts[i], "ab") == 0 && i != 2) wrong++;
      int order = expected(texts[i], texts[k]);
      wrong += both_ways(texts[i], texts[k]) != (!order ? 5 : order < 0 ? 1 : 2);
    }
    int found = 0, differs = 0;
    for (int k = 0; k < 10; k++) {
      if (differs) found += k;
      if (k % 3 != 1) differs = expected(texts[k], texts[i]) != 0;
    }
    wrong += last_difference(texts, texts[i]) != (differs ? found : -found);
  }
  return wrong ? 1 : equal == 10 ? 0 : 2;
}
""")
        for level in ("-O0", "-O1", "-O2"):
            done = self.cc(level, "strings.c", "-o", "strings", PATH="")
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertEqual(subprocess.run([self.folder / "strings"]).returncode, 0, level)

    def test_writes_objects(self):
        for name in ("main.o", "twice.o"):
            (self.folder / name).unlink()
        done = self.cc("-c", "-O2", "main.c", "twice.c", PATH="")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        self.program("own", "main.o", "twice.o", "-lm", "-o", "own", PATH="")
        done = self.cc("-c", "twice.c", "-o", "other.o")
        self.assertEqual((done.returncode, done.stderr), (0, ""))
        cc = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run([*cc, "main.o", "other.o", "-lm", "-o", "theirs"], cwd=self.folder, check=True)
        ran = subprocess.run([self.folder / "theirs", "word"], capture_output=True, text=True)
        self.assertEqual((ran.returncode, ran.stdout), (3, "42 word 1.0\n"))

    def test_names_the_place_of_an_error(self):
        (self.folder / "wrong.c").write_text("int main(void) {\n  return missing;\n}\n")
        self.refuse("wrong.c:2:", "wrong.c")
        self.refuse("cannot read", "nothing.c")

    def test_links_objects(self):
        objects = ("main.o", "twice.o")
        fixed = self.program("a.out", *objects, "-lm", "-lpthread", "-ldl")
        self.assertEqual(fixed, self.program("again", *objects, "-lm", "-o", "again"))
        self.assertEqual(fixed, self.program("lines", "-std=gnu11", "-O2", "-Wall", "-j", "2", "-g",
                                             "-I", "here", "-DNAME=1", "-olines", *objects, "-lm"))
        self.assertNotEqual(fixed, self.program("moves", "-pie", *objects, "-lm", "-o", "moves"))
        self.assertLess(len(self.program("bare", "-s", *objects, "-lm", "-o", "bare")), len(fixed))

    def test_finds_libraries(self):
        libraries = self.folder / "own"
        libraries.mkdir()
        cc = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run([*cc, "-shared", "twice.o", "-o", "own/libtwice.so"], cwd=self.folder, check=True)
        self.refuse("cannot find libtwice.so", "main.o", "-lm", "-ltwice")
        for options, settings in ((("-Lown",), {}), (("-L", "own"), {}), ((), {"LIBRARY_PATH": "own"})):
            done = self.cc("main.o", "-lm", "-ltwice", *options, "-o", "shared", **settings)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            ran = subprocess.run([self.folder / "shared"], capture_output=True, text=True,
                                 env=dict(os.environ, LD_LIBRARY_PATH=str(libraries)))
            self.assertEqual(ran.returncode, 3)
            self.assertTrue(ran.stdout.startswith("42 "))

    def test_refuses_what_it_cannot_do(self):
        self.refuse("twice is not defined, and no library has it", "main.o", "-lm")
        self.refuse("main is defined in", "main.o", "main.o", "twice.o", "-lm")
        self.refuse("does not know the option -static", "-static", "main.o")
        self.refuse("Ziran compiles C99, C11 and C17", "-std=c89", "main.o")
        self.refuse("-o needs a value", "main.o", "-o")
        self.refuse("-j 0", "main.o", "-j", "0")
        self.refuse("cannot read nothing.o", "nothing.o")
        self.refuse("takes C files after -c", "-c", "main.o")
        self.refuse("takes C files and objects", "main.cpp")
        self.refuse("-c with -o takes one C file", "-c", "main.c", "twice.c", "-o", "both.o")
        self.refuse("usage: ziran cc", "-O2")
        self.assertFalse((self.folder / "a.out").exists())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    options, rest = parser.parse_known_args()
    COMPILER = str(options.compiler.resolve(strict=True))
    unittest.main(argv=[parser.prog, *rest])
