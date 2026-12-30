/* Every operation of numbers on values at the edges. Made to be read by the test alone:
 * the output is one hash for each operation. */
#include <math.h>
#include <stdio.h>
#include <string.h>
static double zero;
static unsigned long long hash;
static void add(unsigned long long x) { hash = (hash ^ x) * 1099511628211ULL; hash ^= hash >> 29; }
static void add_double(double x) {
  unsigned long long b;
  memcpy(&b, &x, 8);
  add(x != x ? 1 : b);
}
static void done(const char *name) {
  printf("%s %llx\n", name, hash);
  hash = 0;
}
static int i32_values[17];
static int i32_add(int x, int y) { return x + y; }
static int i32_sub(int x, int y) { return x - y; }
static int i32_mul(int x, int y) { return x * y; }
static int i32_and(int x, int y) { return x & y; }
static int i32_or(int x, int y) { return x | y; }
static int i32_xor(int x, int y) { return x ^ y; }
static int i32_shl(int x, int y) { return x << (y & 31); }
static int i32_shr(int x, int y) { return x >> (y & 31); }
static int i32_less(int x, int y) { return x < y; }
static int i32_most(int x, int y) { return x <= y; }
static int i32_equal(int x, int y) { return x == y; }
static int i32_other(int x, int y) { return x != y; }
static int i32_pick(int x, int y) { return x < y ? x : y; }
static int i32_minus(int x, int y) { return -x; }
static int i32_not(int x, int y) { return !x; }
static int i32_sum7(int x, int y) { return x + 7; }
static int i32_from7(int x, int y) { return 7 - x; }
static int i32_times7(int x, int y) { return x * 7; }
static int i32_timesbig(int x, int y) { return x * 100000; }
static int i32_and15(int x, int y) { return x & 15; }
static int i32_shift3(int x, int y) { return x >> 3; }
static int i32_above0(int x, int y) { return x > 0; }
static int i32_div(int x, int y) { return y != 0 && !(y == -1 && x < -1000000) ? x / y : 0; }
static int i32_rem(int x, int y) { return y != 0 && !(y == -1 && x < -1000000) ? x % y : 0; }
static int i32_by1(int x, int y) { return x / 1 + x % 1 * 3 + y; }
static int i32_by3(int x, int y) { return x / 3 + x % 3 * 3 + y; }
static int i32_by8(int x, int y) { return x / 8 + x % 8 * 3 + y; }
static int i32_by10(int x, int y) { return x / 10 + x % 10 * 3 + y; }
static int i32_by64(int x, int y) { return x / 64 + x % 64 * 3 + y; }
static void i32_run(void) {
  int i, j;
  i32_values[0] = (int)0;
  i32_values[1] = (int)1;
  i32_values[2] = (int)-1;
  i32_values[3] = (int)2;
  i32_values[4] = (int)-2;
  i32_values[5] = (int)7;
  i32_values[6] = (int)127;
  i32_values[7] = (int)-128;
  i32_values[8] = (int)255;
  i32_values[9] = (int)256;
  i32_values[10] = (int)32767;
  i32_values[11] = (int)-32768;
  i32_values[12] = (int)65535;
  i32_values[13] = (int)65536;
  i32_values[14] = (int)0x7fffffff;
  i32_values[15] = (int)(-0x7fffffff - 1);
  i32_values[16] = (int)0x12345678;
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_add(i32_values[i], i32_values[j]));
  done("i32 add");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_sub(i32_values[i], i32_values[j]));
  done("i32 sub");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_mul(i32_values[i], i32_values[j]));
  done("i32 mul");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_and(i32_values[i], i32_values[j]));
  done("i32 and");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_or(i32_values[i], i32_values[j]));
  done("i32 or");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_xor(i32_values[i], i32_values[j]));
  done("i32 xor");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_shl(i32_values[i], i32_values[j]));
  done("i32 shl");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_shr(i32_values[i], i32_values[j]));
  done("i32 shr");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_less(i32_values[i], i32_values[j]));
  done("i32 less");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_most(i32_values[i], i32_values[j]));
  done("i32 most");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_equal(i32_values[i], i32_values[j]));
  done("i32 equal");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_other(i32_values[i], i32_values[j]));
  done("i32 other");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_pick(i32_values[i], i32_values[j]));
  done("i32 pick");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_minus(i32_values[i], i32_values[j]));
  done("i32 minus");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_not(i32_values[i], i32_values[j]));
  done("i32 not");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_sum7(i32_values[i], i32_values[j]));
  done("i32 sum7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_from7(i32_values[i], i32_values[j]));
  done("i32 from7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_times7(i32_values[i], i32_values[j]));
  done("i32 times7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_timesbig(i32_values[i], i32_values[j]));
  done("i32 timesbig");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_and15(i32_values[i], i32_values[j]));
  done("i32 and15");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_shift3(i32_values[i], i32_values[j]));
  done("i32 shift3");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_above0(i32_values[i], i32_values[j]));
  done("i32 above0");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_div(i32_values[i], i32_values[j]));
  done("i32 div");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_rem(i32_values[i], i32_values[j]));
  done("i32 rem");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_by1(i32_values[i], i32_values[j]));
  done("i32 by1");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_by3(i32_values[i], i32_values[j]));
  done("i32 by3");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_by8(i32_values[i], i32_values[j]));
  done("i32 by8");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_by10(i32_values[i], i32_values[j]));
  done("i32 by10");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)i32_by64(i32_values[i], i32_values[j]));
  done("i32 by64");
  { unsigned char room[64]; signed char *s = (signed char *)room; short *h = (short *)room; unsigned short *w = (unsigned short *)room; int *q = (int *)room;
    for (i = 0; i < 17; i++) { q[1] = i32_values[i]; add((unsigned long long)q[1]); room[3] = (unsigned char)i32_values[i]; add(room[3]); s[5] = (signed char)i32_values[i]; add((unsigned long long)(int)s[5]); h[4] = (short)i32_values[i]; add((unsigned long long)(int)h[4]); w[7] = (unsigned short)i32_values[i]; add(w[7]); }
  }
  done("i32 memory");
}
static unsigned u32_values[17];
static unsigned u32_add(unsigned x, unsigned y) { return x + y; }
static unsigned u32_sub(unsigned x, unsigned y) { return x - y; }
static unsigned u32_mul(unsigned x, unsigned y) { return x * y; }
static unsigned u32_and(unsigned x, unsigned y) { return x & y; }
static unsigned u32_or(unsigned x, unsigned y) { return x | y; }
static unsigned u32_xor(unsigned x, unsigned y) { return x ^ y; }
static unsigned u32_shl(unsigned x, unsigned y) { return x << (y & 31); }
static unsigned u32_shr(unsigned x, unsigned y) { return x >> (y & 31); }
static int u32_less(unsigned x, unsigned y) { return x < y; }
static int u32_most(unsigned x, unsigned y) { return x <= y; }
static int u32_equal(unsigned x, unsigned y) { return x == y; }
static int u32_other(unsigned x, unsigned y) { return x != y; }
static unsigned u32_pick(unsigned x, unsigned y) { return x < y ? x : y; }
static unsigned u32_minus(unsigned x, unsigned y) { return -x; }
static int u32_not(unsigned x, unsigned y) { return !x; }
static unsigned u32_sum7(unsigned x, unsigned y) { return x + 7; }
static unsigned u32_from7(unsigned x, unsigned y) { return 7 - x; }
static unsigned u32_times7(unsigned x, unsigned y) { return x * 7; }
static unsigned u32_timesbig(unsigned x, unsigned y) { return x * 100000; }
static unsigned u32_and15(unsigned x, unsigned y) { return x & 15; }
static unsigned u32_shift3(unsigned x, unsigned y) { return x >> 3; }
static int u32_above0(unsigned x, unsigned y) { return x > 0; }
static unsigned u32_div(unsigned x, unsigned y) { return y != 0 ? x / y : 0; }
static unsigned u32_rem(unsigned x, unsigned y) { return y != 0 ? x % y : 0; }
static unsigned u32_by1(unsigned x, unsigned y) { return x / 1 + x % 1 * 3 + y; }
static unsigned u32_by3(unsigned x, unsigned y) { return x / 3 + x % 3 * 3 + y; }
static unsigned u32_by8(unsigned x, unsigned y) { return x / 8 + x % 8 * 3 + y; }
static unsigned u32_by10(unsigned x, unsigned y) { return x / 10 + x % 10 * 3 + y; }
static unsigned u32_by64(unsigned x, unsigned y) { return x / 64 + x % 64 * 3 + y; }
static void u32_run(void) {
  int i, j;
  u32_values[0] = (unsigned)0;
  u32_values[1] = (unsigned)1;
  u32_values[2] = (unsigned)-1;
  u32_values[3] = (unsigned)2;
  u32_values[4] = (unsigned)-2;
  u32_values[5] = (unsigned)7;
  u32_values[6] = (unsigned)127;
  u32_values[7] = (unsigned)-128;
  u32_values[8] = (unsigned)255;
  u32_values[9] = (unsigned)256;
  u32_values[10] = (unsigned)32767;
  u32_values[11] = (unsigned)-32768;
  u32_values[12] = (unsigned)65535;
  u32_values[13] = (unsigned)65536;
  u32_values[14] = (unsigned)0x7fffffff;
  u32_values[15] = (unsigned)(-0x7fffffff - 1);
  u32_values[16] = (unsigned)0x12345678;
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_add(u32_values[i], u32_values[j]));
  done("u32 add");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_sub(u32_values[i], u32_values[j]));
  done("u32 sub");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_mul(u32_values[i], u32_values[j]));
  done("u32 mul");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_and(u32_values[i], u32_values[j]));
  done("u32 and");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_or(u32_values[i], u32_values[j]));
  done("u32 or");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_xor(u32_values[i], u32_values[j]));
  done("u32 xor");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_shl(u32_values[i], u32_values[j]));
  done("u32 shl");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_shr(u32_values[i], u32_values[j]));
  done("u32 shr");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_less(u32_values[i], u32_values[j]));
  done("u32 less");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_most(u32_values[i], u32_values[j]));
  done("u32 most");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_equal(u32_values[i], u32_values[j]));
  done("u32 equal");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_other(u32_values[i], u32_values[j]));
  done("u32 other");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_pick(u32_values[i], u32_values[j]));
  done("u32 pick");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_minus(u32_values[i], u32_values[j]));
  done("u32 minus");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_not(u32_values[i], u32_values[j]));
  done("u32 not");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_sum7(u32_values[i], u32_values[j]));
  done("u32 sum7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_from7(u32_values[i], u32_values[j]));
  done("u32 from7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_times7(u32_values[i], u32_values[j]));
  done("u32 times7");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_timesbig(u32_values[i], u32_values[j]));
  done("u32 timesbig");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_and15(u32_values[i], u32_values[j]));
  done("u32 and15");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_shift3(u32_values[i], u32_values[j]));
  done("u32 shift3");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_above0(u32_values[i], u32_values[j]));
  done("u32 above0");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_div(u32_values[i], u32_values[j]));
  done("u32 div");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_rem(u32_values[i], u32_values[j]));
  done("u32 rem");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_by1(u32_values[i], u32_values[j]));
  done("u32 by1");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_by3(u32_values[i], u32_values[j]));
  done("u32 by3");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_by8(u32_values[i], u32_values[j]));
  done("u32 by8");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_by10(u32_values[i], u32_values[j]));
  done("u32 by10");
  for (i = 0; i < 17; i++) for (j = 0; j < 17; j++) add((unsigned long long)u32_by64(u32_values[i], u32_values[j]));
  done("u32 by64");
  { unsigned char room[64]; signed char *s = (signed char *)room; short *h = (short *)room; unsigned short *w = (unsigned short *)room; unsigned *q = (unsigned *)room;
    for (i = 0; i < 17; i++) { q[1] = u32_values[i]; add((unsigned long long)q[1]); room[3] = (unsigned char)u32_values[i]; add(room[3]); s[5] = (signed char)u32_values[i]; add((unsigned long long)(unsigned)s[5]); h[4] = (short)u32_values[i]; add((unsigned long long)(unsigned)h[4]); w[7] = (unsigned short)u32_values[i]; add(w[7]); }
  }
  done("u32 memory");
}
static long long i64_values[23];
static long long i64_add(long long x, long long y) { return x + y; }
static long long i64_sub(long long x, long long y) { return x - y; }
static long long i64_mul(long long x, long long y) { return x * y; }
static long long i64_and(long long x, long long y) { return x & y; }
static long long i64_or(long long x, long long y) { return x | y; }
static long long i64_xor(long long x, long long y) { return x ^ y; }
static long long i64_shl(long long x, long long y) { return x << (y & 63); }
static long long i64_shr(long long x, long long y) { return x >> (y & 63); }
static int i64_less(long long x, long long y) { return x < y; }
static int i64_most(long long x, long long y) { return x <= y; }
static int i64_equal(long long x, long long y) { return x == y; }
static int i64_other(long long x, long long y) { return x != y; }
static long long i64_pick(long long x, long long y) { return x < y ? x : y; }
static long long i64_minus(long long x, long long y) { return -x; }
static int i64_not(long long x, long long y) { return !x; }
static long long i64_sum7(long long x, long long y) { return x + 7; }
static long long i64_from7(long long x, long long y) { return 7 - x; }
static long long i64_times7(long long x, long long y) { return x * 7; }
static long long i64_timesbig(long long x, long long y) { return x * 100000; }
static long long i64_and15(long long x, long long y) { return x & 15; }
static long long i64_shift3(long long x, long long y) { return x >> 3; }
static int i64_above0(long long x, long long y) { return x > 0; }
static long long i64_div(long long x, long long y) { return y != 0 && !(y == -1 && x < -1000000) ? x / y : 0; }
static long long i64_rem(long long x, long long y) { return y != 0 && !(y == -1 && x < -1000000) ? x % y : 0; }
static long long i64_by1(long long x, long long y) { return x / 1 + x % 1 * 3 + y; }
static long long i64_by3(long long x, long long y) { return x / 3 + x % 3 * 3 + y; }
static long long i64_by8(long long x, long long y) { return x / 8 + x % 8 * 3 + y; }
static long long i64_by10(long long x, long long y) { return x / 10 + x % 10 * 3 + y; }
static long long i64_by64(long long x, long long y) { return x / 64 + x % 64 * 3 + y; }
static void i64_run(void) {
  int i, j;
  i64_values[0] = (long long)0;
  i64_values[1] = (long long)1;
  i64_values[2] = (long long)-1;
  i64_values[3] = (long long)2;
  i64_values[4] = (long long)-2;
  i64_values[5] = (long long)7;
  i64_values[6] = (long long)127;
  i64_values[7] = (long long)-128;
  i64_values[8] = (long long)255;
  i64_values[9] = (long long)256;
  i64_values[10] = (long long)32767;
  i64_values[11] = (long long)-32768;
  i64_values[12] = (long long)65535;
  i64_values[13] = (long long)65536;
  i64_values[14] = (long long)0x7fffffff;
  i64_values[15] = (long long)(-0x7fffffff - 1);
  i64_values[16] = (long long)0x12345678;
  i64_values[17] = (long long)0x80000000LL;
  i64_values[18] = (long long)0xffffffffLL;
  i64_values[19] = (long long)0x100000000LL;
  i64_values[20] = (long long)0x7fffffffffffffffLL;
  i64_values[21] = (long long)(-0x7fffffffffffffffLL - 1);
  i64_values[22] = (long long)0x123456789abcdef0LL;
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_add(i64_values[i], i64_values[j]));
  done("i64 add");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_sub(i64_values[i], i64_values[j]));
  done("i64 sub");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_mul(i64_values[i], i64_values[j]));
  done("i64 mul");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_and(i64_values[i], i64_values[j]));
  done("i64 and");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_or(i64_values[i], i64_values[j]));
  done("i64 or");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_xor(i64_values[i], i64_values[j]));
  done("i64 xor");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_shl(i64_values[i], i64_values[j]));
  done("i64 shl");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_shr(i64_values[i], i64_values[j]));
  done("i64 shr");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_less(i64_values[i], i64_values[j]));
  done("i64 less");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_most(i64_values[i], i64_values[j]));
  done("i64 most");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_equal(i64_values[i], i64_values[j]));
  done("i64 equal");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_other(i64_values[i], i64_values[j]));
  done("i64 other");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_pick(i64_values[i], i64_values[j]));
  done("i64 pick");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_minus(i64_values[i], i64_values[j]));
  done("i64 minus");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_not(i64_values[i], i64_values[j]));
  done("i64 not");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_sum7(i64_values[i], i64_values[j]));
  done("i64 sum7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_from7(i64_values[i], i64_values[j]));
  done("i64 from7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_times7(i64_values[i], i64_values[j]));
  done("i64 times7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_timesbig(i64_values[i], i64_values[j]));
  done("i64 timesbig");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_and15(i64_values[i], i64_values[j]));
  done("i64 and15");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_shift3(i64_values[i], i64_values[j]));
  done("i64 shift3");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_above0(i64_values[i], i64_values[j]));
  done("i64 above0");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_div(i64_values[i], i64_values[j]));
  done("i64 div");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_rem(i64_values[i], i64_values[j]));
  done("i64 rem");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_by1(i64_values[i], i64_values[j]));
  done("i64 by1");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_by3(i64_values[i], i64_values[j]));
  done("i64 by3");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_by8(i64_values[i], i64_values[j]));
  done("i64 by8");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_by10(i64_values[i], i64_values[j]));
  done("i64 by10");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)i64_by64(i64_values[i], i64_values[j]));
  done("i64 by64");
  { unsigned char room[64]; signed char *s = (signed char *)room; short *h = (short *)room; unsigned short *w = (unsigned short *)room; long long *q = (long long *)room;
    for (i = 0; i < 23; i++) { q[1] = i64_values[i]; add((unsigned long long)q[1]); room[3] = (unsigned char)i64_values[i]; add(room[3]); s[5] = (signed char)i64_values[i]; add((unsigned long long)(long long)s[5]); h[4] = (short)i64_values[i]; add((unsigned long long)(long long)h[4]); w[7] = (unsigned short)i64_values[i]; add(w[7]); }
  }
  done("i64 memory");
}
static unsigned long long u64_values[23];
static unsigned long long u64_add(unsigned long long x, unsigned long long y) { return x + y; }
static unsigned long long u64_sub(unsigned long long x, unsigned long long y) { return x - y; }
static unsigned long long u64_mul(unsigned long long x, unsigned long long y) { return x * y; }
static unsigned long long u64_and(unsigned long long x, unsigned long long y) { return x & y; }
static unsigned long long u64_or(unsigned long long x, unsigned long long y) { return x | y; }
static unsigned long long u64_xor(unsigned long long x, unsigned long long y) { return x ^ y; }
static unsigned long long u64_shl(unsigned long long x, unsigned long long y) { return x << (y & 63); }
static unsigned long long u64_shr(unsigned long long x, unsigned long long y) { return x >> (y & 63); }
static int u64_less(unsigned long long x, unsigned long long y) { return x < y; }
static int u64_most(unsigned long long x, unsigned long long y) { return x <= y; }
static int u64_equal(unsigned long long x, unsigned long long y) { return x == y; }
static int u64_other(unsigned long long x, unsigned long long y) { return x != y; }
static unsigned long long u64_pick(unsigned long long x, unsigned long long y) { return x < y ? x : y; }
static unsigned long long u64_minus(unsigned long long x, unsigned long long y) { return -x; }
static int u64_not(unsigned long long x, unsigned long long y) { return !x; }
static unsigned long long u64_sum7(unsigned long long x, unsigned long long y) { return x + 7; }
static unsigned long long u64_from7(unsigned long long x, unsigned long long y) { return 7 - x; }
static unsigned long long u64_times7(unsigned long long x, unsigned long long y) { return x * 7; }
static unsigned long long u64_timesbig(unsigned long long x, unsigned long long y) { return x * 100000; }
static unsigned long long u64_and15(unsigned long long x, unsigned long long y) { return x & 15; }
static unsigned long long u64_shift3(unsigned long long x, unsigned long long y) { return x >> 3; }
static int u64_above0(unsigned long long x, unsigned long long y) { return x > 0; }
static unsigned long long u64_div(unsigned long long x, unsigned long long y) { return y != 0 ? x / y : 0; }
static unsigned long long u64_rem(unsigned long long x, unsigned long long y) { return y != 0 ? x % y : 0; }
static unsigned long long u64_by1(unsigned long long x, unsigned long long y) { return x / 1 + x % 1 * 3 + y; }
static unsigned long long u64_by3(unsigned long long x, unsigned long long y) { return x / 3 + x % 3 * 3 + y; }
static unsigned long long u64_by8(unsigned long long x, unsigned long long y) { return x / 8 + x % 8 * 3 + y; }
static unsigned long long u64_by10(unsigned long long x, unsigned long long y) { return x / 10 + x % 10 * 3 + y; }
static unsigned long long u64_by64(unsigned long long x, unsigned long long y) { return x / 64 + x % 64 * 3 + y; }
static void u64_run(void) {
  int i, j;
  u64_values[0] = (unsigned long long)0;
  u64_values[1] = (unsigned long long)1;
  u64_values[2] = (unsigned long long)-1;
  u64_values[3] = (unsigned long long)2;
  u64_values[4] = (unsigned long long)-2;
  u64_values[5] = (unsigned long long)7;
  u64_values[6] = (unsigned long long)127;
  u64_values[7] = (unsigned long long)-128;
  u64_values[8] = (unsigned long long)255;
  u64_values[9] = (unsigned long long)256;
  u64_values[10] = (unsigned long long)32767;
  u64_values[11] = (unsigned long long)-32768;
  u64_values[12] = (unsigned long long)65535;
  u64_values[13] = (unsigned long long)65536;
  u64_values[14] = (unsigned long long)0x7fffffff;
  u64_values[15] = (unsigned long long)(-0x7fffffff - 1);
  u64_values[16] = (unsigned long long)0x12345678;
  u64_values[17] = (unsigned long long)0x80000000LL;
  u64_values[18] = (unsigned long long)0xffffffffLL;
  u64_values[19] = (unsigned long long)0x100000000LL;
  u64_values[20] = (unsigned long long)0x7fffffffffffffffLL;
  u64_values[21] = (unsigned long long)(-0x7fffffffffffffffLL - 1);
  u64_values[22] = (unsigned long long)0x123456789abcdef0LL;
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_add(u64_values[i], u64_values[j]));
  done("u64 add");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_sub(u64_values[i], u64_values[j]));
  done("u64 sub");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_mul(u64_values[i], u64_values[j]));
  done("u64 mul");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_and(u64_values[i], u64_values[j]));
  done("u64 and");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_or(u64_values[i], u64_values[j]));
  done("u64 or");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_xor(u64_values[i], u64_values[j]));
  done("u64 xor");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_shl(u64_values[i], u64_values[j]));
  done("u64 shl");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_shr(u64_values[i], u64_values[j]));
  done("u64 shr");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_less(u64_values[i], u64_values[j]));
  done("u64 less");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_most(u64_values[i], u64_values[j]));
  done("u64 most");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_equal(u64_values[i], u64_values[j]));
  done("u64 equal");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_other(u64_values[i], u64_values[j]));
  done("u64 other");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_pick(u64_values[i], u64_values[j]));
  done("u64 pick");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_minus(u64_values[i], u64_values[j]));
  done("u64 minus");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_not(u64_values[i], u64_values[j]));
  done("u64 not");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_sum7(u64_values[i], u64_values[j]));
  done("u64 sum7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_from7(u64_values[i], u64_values[j]));
  done("u64 from7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_times7(u64_values[i], u64_values[j]));
  done("u64 times7");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_timesbig(u64_values[i], u64_values[j]));
  done("u64 timesbig");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_and15(u64_values[i], u64_values[j]));
  done("u64 and15");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_shift3(u64_values[i], u64_values[j]));
  done("u64 shift3");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_above0(u64_values[i], u64_values[j]));
  done("u64 above0");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_div(u64_values[i], u64_values[j]));
  done("u64 div");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_rem(u64_values[i], u64_values[j]));
  done("u64 rem");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_by1(u64_values[i], u64_values[j]));
  done("u64 by1");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_by3(u64_values[i], u64_values[j]));
  done("u64 by3");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_by8(u64_values[i], u64_values[j]));
  done("u64 by8");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_by10(u64_values[i], u64_values[j]));
  done("u64 by10");
  for (i = 0; i < 23; i++) for (j = 0; j < 23; j++) add((unsigned long long)u64_by64(u64_values[i], u64_values[j]));
  done("u64 by64");
  { unsigned char room[64]; signed char *s = (signed char *)room; short *h = (short *)room; unsigned short *w = (unsigned short *)room; unsigned long long *q = (unsigned long long *)room;
    for (i = 0; i < 23; i++) { q[1] = u64_values[i]; add((unsigned long long)q[1]); room[3] = (unsigned char)u64_values[i]; add(room[3]); s[5] = (signed char)u64_values[i]; add((unsigned long long)(unsigned long long)s[5]); h[4] = (short)u64_values[i]; add((unsigned long long)(unsigned long long)h[4]); w[7] = (unsigned short)u64_values[i]; add(w[7]); }
  }
  done("u64 memory");
}
static double f64_values[25];
static double f64_add(double x, double y) { return x + y; }
static double f64_sub(double x, double y) { return x - y; }
static double f64_mul(double x, double y) { return x * y; }
static double f64_div(double x, double y) { return x / y; }
static int f64_less(double x, double y) { return x < y; }
static int f64_most(double x, double y) { return x <= y; }
static int f64_more(double x, double y) { return x > y; }
static int f64_least(double x, double y) { return x >= y; }
static int f64_equal(double x, double y) { return x == y; }
static int f64_other(double x, double y) { return x != y; }
static int f64_notless(double x, double y) { return !(x < y); }
static double f64_pick(double x, double y) { return x < y ? x : y; }
static double f64_same(double x, double y) { return x == y ? x : y; }
static double f64_minus(double x, double y) { return -x; }
static double f64_half(double x, double y) { return x * 0.5f; }
static double f64_from1(double x, double y) { return 1 - x; }
static double f64_floor(double x, double y) { return floor(x); }
static double f64_ceil(double x, double y) { return ceil(x); }
static double f64_trunc(double x, double y) { return trunc(x); }
static double f64_sqrt(double x, double y) { return sqrt(x); }
static double f64_fmod(double x, double y) { return fmod(x, y); }
static int f64_branch(double x, double y) { int r = 0; if (x < y) r += 1; if (x <= y) r += 2; if (x > y) r += 4; if (x >= y) r += 8; if (x == y) r += 16; if (x != y) r += 32; if (!(x < y)) r += 64; while (x == y && r < 200) r += 100; return r; }
static int f64_to_i32(double x) { return x > (double)-2147483000.0 && x < (double)2147483000.0 ? (int)x : 77; }
static unsigned f64_to_u32(double x) { return x > (double)-0.9 && x < (double)4294967000.0 ? (unsigned)x : 77; }
static long long f64_to_i64(double x) { return x > (double)-9.2e18 && x < (double)9.2e18 ? (long long)x : 77; }
static unsigned long long f64_to_u64(double x) { return x > (double)-0.9 && x < (double)1.84e19 ? (unsigned long long)x : 77; }
static double f64_from_i32(int x) { return (double)x; }
static double f64_from_u32(unsigned x) { return (double)x; }
static double f64_from_i64(long long x) { return (double)x; }
static double f64_from_u64(unsigned long long x) { return (double)x; }
static void f64_run(void) {
  int i, j;
  f64_values[0] = (double)(0.0);
  f64_values[1] = (double)(-0.0);
  f64_values[2] = (double)(1.0);
  f64_values[3] = (double)(-1.0);
  f64_values[4] = (double)(0.5);
  f64_values[5] = (double)(-0.5);
  f64_values[6] = (double)(1.5);
  f64_values[7] = (double)(2.5);
  f64_values[8] = (double)(-2.5);
  f64_values[9] = (double)(1e10);
  f64_values[10] = (double)(-1e10);
  f64_values[11] = (double)(4294967295.0);
  f64_values[12] = (double)(4294967296.0);
  f64_values[13] = (double)(2147483648.0);
  f64_values[14] = (double)(-2147483649.0);
  f64_values[15] = (double)(1e300);
  f64_values[16] = (double)(-1e300);
  f64_values[17] = (double)(1e-300);
  f64_values[18] = (double)(0.0 / zero);
  f64_values[19] = (double)(1.0 / zero);
  f64_values[20] = (double)(-1.0 / zero);
  f64_values[21] = (double)(9007199254740993.0);
  f64_values[22] = (double)(16777217.0);
  f64_values[23] = (double)(9.3e18);
  f64_values[24] = (double)(1.8e19);
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_add(f64_values[i], f64_values[j]));
  done("f64 add");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_sub(f64_values[i], f64_values[j]));
  done("f64 sub");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_mul(f64_values[i], f64_values[j]));
  done("f64 mul");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_div(f64_values[i], f64_values[j]));
  done("f64 div");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_less(f64_values[i], f64_values[j]));
  done("f64 less");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_most(f64_values[i], f64_values[j]));
  done("f64 most");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_more(f64_values[i], f64_values[j]));
  done("f64 more");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_least(f64_values[i], f64_values[j]));
  done("f64 least");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_equal(f64_values[i], f64_values[j]));
  done("f64 equal");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_other(f64_values[i], f64_values[j]));
  done("f64 other");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_notless(f64_values[i], f64_values[j]));
  done("f64 notless");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_pick(f64_values[i], f64_values[j]));
  done("f64 pick");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_same(f64_values[i], f64_values[j]));
  done("f64 same");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_minus(f64_values[i], f64_values[j]));
  done("f64 minus");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_half(f64_values[i], f64_values[j]));
  done("f64 half");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_from1(f64_values[i], f64_values[j]));
  done("f64 from1");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_floor(f64_values[i], f64_values[j]));
  done("f64 floor");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_ceil(f64_values[i], f64_values[j]));
  done("f64 ceil");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_trunc(f64_values[i], f64_values[j]));
  done("f64 trunc");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_sqrt(f64_values[i], f64_values[j]));
  done("f64 sqrt");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_fmod(f64_values[i], f64_values[j]));
  done("f64 fmod");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f64_branch(f64_values[i], f64_values[j]));
  done("f64 branch");
  for (i = 0; i < 25; i++) { add((unsigned long long)f64_to_i32(f64_values[i])); add(f64_to_u32(f64_values[i])); add((unsigned long long)f64_to_i64(f64_values[i])); add(f64_to_u64(f64_values[i])); add_double((float)f64_values[i]); }
  done("f64 to integers");
  for (i = 0; i < 23; i++) { add_double(f64_from_i64(i64_values[i])); add_double(f64_from_u64(u64_values[i])); }
  for (i = 0; i < 17; i++) { add_double(f64_from_i32(i32_values[i])); add_double(f64_from_u32(u32_values[i])); }
  done("f64 from integers");
}
static float f32_values[25];
static float f32_add(float x, float y) { return x + y; }
static float f32_sub(float x, float y) { return x - y; }
static float f32_mul(float x, float y) { return x * y; }
static float f32_div(float x, float y) { return x / y; }
static int f32_less(float x, float y) { return x < y; }
static int f32_most(float x, float y) { return x <= y; }
static int f32_more(float x, float y) { return x > y; }
static int f32_least(float x, float y) { return x >= y; }
static int f32_equal(float x, float y) { return x == y; }
static int f32_other(float x, float y) { return x != y; }
static int f32_notless(float x, float y) { return !(x < y); }
static float f32_pick(float x, float y) { return x < y ? x : y; }
static float f32_same(float x, float y) { return x == y ? x : y; }
static float f32_minus(float x, float y) { return -x; }
static float f32_half(float x, float y) { return x * 0.5f; }
static float f32_from1(float x, float y) { return 1 - x; }
static float f32_floor(float x, float y) { return floorf(x); }
static float f32_ceil(float x, float y) { return ceilf(x); }
static float f32_trunc(float x, float y) { return truncf(x); }
static float f32_sqrt(float x, float y) { return sqrtf(x); }
static float f32_fmod(float x, float y) { return fmodf(x, y); }
static int f32_branch(float x, float y) { int r = 0; if (x < y) r += 1; if (x <= y) r += 2; if (x > y) r += 4; if (x >= y) r += 8; if (x == y) r += 16; if (x != y) r += 32; if (!(x < y)) r += 64; while (x == y && r < 200) r += 100; return r; }
static int f32_to_i32(float x) { return x > (float)-2147483000.0 && x < (float)2147483000.0 ? (int)x : 77; }
static unsigned f32_to_u32(float x) { return x > (float)-0.9 && x < (float)4294967000.0 ? (unsigned)x : 77; }
static long long f32_to_i64(float x) { return x > (float)-9.2e18 && x < (float)9.2e18 ? (long long)x : 77; }
static unsigned long long f32_to_u64(float x) { return x > (float)-0.9 && x < (float)1.84e19 ? (unsigned long long)x : 77; }
static float f32_from_i32(int x) { return (float)x; }
static float f32_from_u32(unsigned x) { return (float)x; }
static float f32_from_i64(long long x) { return (float)x; }
static float f32_from_u64(unsigned long long x) { return (float)x; }
static void f32_run(void) {
  int i, j;
  f32_values[0] = (float)(0.0);
  f32_values[1] = (float)(-0.0);
  f32_values[2] = (float)(1.0);
  f32_values[3] = (float)(-1.0);
  f32_values[4] = (float)(0.5);
  f32_values[5] = (float)(-0.5);
  f32_values[6] = (float)(1.5);
  f32_values[7] = (float)(2.5);
  f32_values[8] = (float)(-2.5);
  f32_values[9] = (float)(1e10);
  f32_values[10] = (float)(-1e10);
  f32_values[11] = (float)(4294967295.0);
  f32_values[12] = (float)(4294967296.0);
  f32_values[13] = (float)(2147483648.0);
  f32_values[14] = (float)(-2147483649.0);
  f32_values[15] = (float)(1e300);
  f32_values[16] = (float)(-1e300);
  f32_values[17] = (float)(1e-300);
  f32_values[18] = (float)(0.0 / zero);
  f32_values[19] = (float)(1.0 / zero);
  f32_values[20] = (float)(-1.0 / zero);
  f32_values[21] = (float)(9007199254740993.0);
  f32_values[22] = (float)(16777217.0);
  f32_values[23] = (float)(9.3e18);
  f32_values[24] = (float)(1.8e19);
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_add(f32_values[i], f32_values[j]));
  done("f32 add");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_sub(f32_values[i], f32_values[j]));
  done("f32 sub");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_mul(f32_values[i], f32_values[j]));
  done("f32 mul");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_div(f32_values[i], f32_values[j]));
  done("f32 div");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_less(f32_values[i], f32_values[j]));
  done("f32 less");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_most(f32_values[i], f32_values[j]));
  done("f32 most");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_more(f32_values[i], f32_values[j]));
  done("f32 more");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_least(f32_values[i], f32_values[j]));
  done("f32 least");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_equal(f32_values[i], f32_values[j]));
  done("f32 equal");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_other(f32_values[i], f32_values[j]));
  done("f32 other");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_notless(f32_values[i], f32_values[j]));
  done("f32 notless");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_pick(f32_values[i], f32_values[j]));
  done("f32 pick");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_same(f32_values[i], f32_values[j]));
  done("f32 same");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_minus(f32_values[i], f32_values[j]));
  done("f32 minus");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_half(f32_values[i], f32_values[j]));
  done("f32 half");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_from1(f32_values[i], f32_values[j]));
  done("f32 from1");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_floor(f32_values[i], f32_values[j]));
  done("f32 floor");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_ceil(f32_values[i], f32_values[j]));
  done("f32 ceil");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_trunc(f32_values[i], f32_values[j]));
  done("f32 trunc");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_sqrt(f32_values[i], f32_values[j]));
  done("f32 sqrt");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_fmod(f32_values[i], f32_values[j]));
  done("f32 fmod");
  for (i = 0; i < 25; i++) for (j = 0; j < 25; j++) add_double((double)f32_branch(f32_values[i], f32_values[j]));
  done("f32 branch");
  for (i = 0; i < 25; i++) { add((unsigned long long)f32_to_i32(f32_values[i])); add(f32_to_u32(f32_values[i])); add((unsigned long long)f32_to_i64(f32_values[i])); add(f32_to_u64(f32_values[i])); add_double((float)f32_values[i]); }
  done("f32 to integers");
  for (i = 0; i < 23; i++) { add_double(f32_from_i64(i64_values[i])); add_double(f32_from_u64(u64_values[i])); }
  for (i = 0; i < 17; i++) { add_double(f32_from_i32(i32_values[i])); add_double(f32_from_u32(u32_values[i])); }
  done("f32 from integers");
}
int main(void) {
  i32_run();
  u32_run();
  i64_run();
  u64_run();
  f64_run();
  f32_run();
  return 41;
}
