/* Integers, floats, bit-fields and conversions. */
#include <errno.h>
#include <float.h>
#include <iso646.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum small { SMALL_A, SMALL_B = 7 };

enum negative { MINUS = -3, PLUS };

enum wide { WIDE = 0x123456789ll };

struct bits {
  unsigned a : 3;
  int b : 5;
  unsigned long long c : 40;
  bool d : 1;
  signed char e : 4;
  unsigned : 0;
  unsigned short f : 9;
  enum small g : 4;
  long long h : 61;
};

struct __attribute__((packed)) packed {
  char a;
  int b;
  double c;
  unsigned short d;
};

struct aligned {
  char a;
  _Alignas(32) char b;
  char c __attribute__((aligned(8)));
};

union both {
  float f;
  uint32_t u;
  unsigned char bytes[8];

  struct {
    unsigned short low, high;
  };
};

static void bit_fields(void) {
  struct bits s = {
      .a = 5, .b = -7, .c = 0xabcdef0123, .d = 4, .e = -8, .f = 511, .g = SMALL_B};
  s.h = -1234567890123;
  printf("%u %d %llu %d %d %u %d %lld\n", s.a, s.b, (unsigned long long)s.c, s.d, s.e,
         s.f, s.g, (long long)s.h);
  s.a += 6;
  s.b++;
  s.c ^= 0xffffffffff;
  s.e >>= 1;
  printf("%u %d %llu %d\n", s.a, s.b--, (unsigned long long)s.c, s.e);
  printf("%d %d %d\n", s.a - 7 < 0, (s.b = 100), (int)(s.c = -1ll) == -1);
  const volatile struct bits *v = &s;
  printf("%u %d %zu\n", v->a, v->b, sizeof *v);
}

static void integers(void) {
  volatile signed char c = -128;
  volatile unsigned char uc = 200;
  volatile short s = -32768;
  volatile unsigned short us = 65535;
  volatile int i = INT_MIN;
  volatile unsigned u = UINT_MAX;
  volatile long l = LONG_MIN;
  volatile unsigned long ul = ULONG_MAX;
  printf("%d %d %d %d\n", c - 1, uc + 100, s - 1, us + 1);
  printf("%d %d %d\n", (signed char)uc, (unsigned char)c, (short)us);
  printf("%d %d %d %d\n", -1 < 0u, c < u, l<u, (long)u> i);
  printf("%lu %ld %lu\n", (unsigned long)i, (long)u, (unsigned long)c);
  printf("%u %u %d\n", u >> 31, u * u, i >> 31);
  printf("%lu %ld\n", ul / 10, (l + 1) % 1000);
  c += 300;
  uc *= 3;
  s = (short)(s - 1);
  us++;
  printf("%d %d %d %d\n", c, uc, s, us);
  c = -128;
  c--;
  uc <<= 3;
  printf("%d %d %d\n", c, uc, uc >> 2);
  bool b = 0.25;
  b += 5;
  printf("%d %d %d %d\n", b, (bool)&b, !b, (bool)(char)256);
  printf("%zu %zu %zu %zu\n", sizeof(enum small), sizeof(enum negative),
         sizeof(enum wide), sizeof(long double));
  enum small e = SMALL_B;
  enum negative n = MINUS;
  enum wide w = WIDE;
  printf("%d %d %d %lld\n", e - 8 < 0, n < 0, PLUS, (long long)w);
  printf("%d %d\n", 'a', '\377');
  int x = 5;
  x = x++ + ++x;
  printf("%d\n", x > 5);
}

static void floats(void) {
  volatile float f = 16777217, small = 1e-3f;
  volatile double d = 0.1, big = 1e19, minus = -3.99;
  volatile unsigned long ul = 0xfffffffffffff801ul;
  volatile unsigned u = 4000000000u;
  printf("%.9g %.17g %.17g\n", f, d + small, (double)(f * small));
  printf("%d %u %lu %ld\n", (int)minus, (unsigned)4e9, (unsigned long)big, (long)minus);
  printf("%.17g %.9g %.17g %.9g\n", (double)ul, (float)ul, (double)u, (float)u);
  printf("%d %d %d\n", (signed char)-3.5f, (unsigned short)65535.9, (bool)0.1);
  volatile double zero = 0, nan = zero / zero, inf = 1 / zero;
  printf("%d %d %d %d %d %d\n", nan == nan, nan != nan,
         nan<1, !(nan >= 1), inf> DBL_MAX, -zero == zero);
  printf("%d %d\n", nan ? 1 : 2, zero || nan);
  f += d;
  u -= 0.5;
  printf("%.9g %u %.17g\n", f, u, d++ + --d);
}

static int root(double number) {
  errno = 0;
  double result = sqrt(number);
  printf("sqrt %g errno %d nan %d\n", isnan(result) ? 0 : result, errno, isnan(result));
  return errno;
}

static void mathematics(double zero) {
  double numbers[] = {zero, -zero, 1, DBL_MIN / 2, 1 / zero, zero / zero};
  float narrow[] = {0, FLT_MIN / 2, FLT_MAX};
  for (int i = 0; i < 6; i++) {
    int kind = fpclassify(numbers[i]);
    printf("kind %d %d %d %d %d normal %d\n", kind == FP_ZERO, kind == FP_SUBNORMAL,
           kind == FP_NORMAL, kind == FP_INFINITE, kind == FP_NAN,
           isnormal(numbers[i]));
  }
  printf("kind %d %d %d\n", fpclassify(narrow[0]) == FP_ZERO,
         fpclassify(narrow[1]) == FP_SUBNORMAL, isnormal(narrow[2]));
  int fine = root(2) or root(zero) or root(-zero);
  printf("%d %d\n", fine, root(-2) == EDOM);
  printf("%d %d %d\n", LDBL_DIG, LDBL_MANT_DIG, LDBL_MIN_10_EXP);
}

int main(void) {
  mathematics(0);
  bit_fields();
  integers();
  floats();
  struct packed p = {1, -2, 3.5, 4};
  struct packed list[2] = {p, {.c = 9}};
  printf("%zu %d %g %d %g\n", sizeof p, p.b, p.c, p.d, list[1].c);
  printf("%zu %zu %zu\n", sizeof(struct aligned), _Alignof(struct aligned),
         __builtin_offsetof(struct aligned, c));
  union both b = {.f = 1.5f};
  printf("%x %x %x %d\n", b.u, b.high, b.bytes[3], b.bytes[7]);
  b.u ^= 0x80000000;
  printf("%g\n", b.f);
  return 0;
}
