/* What the machine code simplifies: words made of bytes, tests with a known outcome. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ALONE __attribute__((noinline))

ALONE uint32_t word(const unsigned char *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

ALONE uint32_t backwards(const unsigned char *p) {
  return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

ALONE uint16_t half(const unsigned char *p, size_t at) {
  return (uint16_t)(p[at] | p[at + 1] << 8);
}

ALONE uint64_t whole(const unsigned char *p) {
  return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 |
         (uint64_t)p[3] << 24 | (uint64_t)p[4] << 32 | (uint64_t)p[5] << 40 |
         (uint64_t)p[6] << 48 | (uint64_t)p[7] << 56;
}

ALONE uint64_t wide(const unsigned char *p) {
  return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 |
         (uint64_t)p[3] << 24;
}

ALONE int64_t with_sign(const unsigned char *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | (int)((unsigned)p[3] << 24);
}

ALONE uint64_t two_halves(const uint32_t *p) {
  return p[0] | (uint64_t)p[1] << 32;
}

ALONE uint64_t lost_bits(const uint32_t *p) {
  return p[0] | (uint64_t)(p[1] << 16) << 16;
}

ALONE uint32_t written_between(unsigned char *p, unsigned char *q) {
  uint32_t first = p[0] | p[1] << 8;
  q[1]++;
  return first | p[2] << 16 | (uint32_t)p[3] << 24 | (uint32_t)p[1] << 8;
}

ALONE uint32_t big_end(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

ALONE uint32_t three(const unsigned char *p) {
  return p[0] | p[1] << 8 | p[2] << 16;
}

ALONE uint32_t one_twice(const unsigned char *p) {
  return p[0] | p[1] << 8 | p[1] << 16 | (uint32_t)p[3] << 24;
}

/* The inner loop needs its first number again in each turn of the outer one. */
ALONE int turns(void) {
  int all = 0;
  for (int i = 6; i; i--) {
    for (int k = 2; k; k--) {
      all++;
    }
  }
  return all;
}

/* The first turn knows how the test at the end comes out, the next ones count on. */
ALONE int turns_left(int stop, int *all) {
  int left = 9;
  do {
    *all += left;
    if (stop) {
      break;
    }
  } while (--left);
  return left;
}

/* Without folding, one operand is a short number and the other is not. */
ALONE long small_minus_large(void) {
  long small = 8, large = 84635006482445704;
  return small - large;
}

/* So many values that the address of the thread's data can get any register. */
static __thread long counts[4] = {1, 2, 3, 4};

ALONE long count_in_thread(long a, long b, long c, long d, long e, long f) {
  long g = a * b, h = c * d, i = e * f, all = 0;
  for (int k = 0; k < 6; k++) {
    counts[k & 3] += a + g;
    all += counts[k & 3] * (b + h) - (c + i);
    a ^= d, b += e, c -= f, d += g, e ^= h, f += i;
  }
  return all + a + b + c + d + e + f + g + h + i;
}

/* What was calculated from a variable does not change with it. */
ALONE long narrow_before(unsigned long x) {
  unsigned long y = x + 127;
  unsigned long z = y >> 11;
  y = 0;
  return (long)((z & 3) + y);
}

ALONE long add_before(long x, long n) {
  if (x > 5) {
    n = 1;
  }
  long y = x + n;
  n = 5;
  return (y + 2) * n;
}

/* Numbers with the highest bit set, with a sign and without. */
static int high_bit(int x) {
  if ((int)(x & 0x80ffffff) != (int)0x8000fffe) {
    printf("another number\n");
  }
  return x;
}

/* Numbers that are read from constants, which are known then. */
static const signed char small[] = {-1, 2, -128, 127};
static const unsigned short middle[] = {0xfffe, 3};
static const short negative[] = {-2, 3};
static const unsigned large[] = {0x80000001u, 4};
static const long long whole_words[] = {-5, 0x123456789abcdef0};
static const double fractions[] = {0.5, -0.0};
static const volatile int changes = 6;

static const struct {
  const char *name;
  int number;
} named[] = {{"one", 1}, {"two", 2}};

__attribute__((weak)) const int replaceable = 8;

static void constants(void) {
  const char *text = "a\xff";
  unsigned long long halves;
  memcpy(&halves, large, sizeof halves);
  printf("%d %d %d %d\n", small[0], small[2], (unsigned char)small[0],
         small[3] + small[1]);
  printf("%d %d %d %u %lld\n", middle[0], middle[1], negative[0], large[0] + large[1],
         (long long)large[0]);
  printf("%lld %llx %llx %x\n", whole_words[0], (unsigned long long)whole_words[1],
         halves, ((const unsigned char *)whole_words)[9]);
  printf("%g %g %d %s %d %d\n", fractions[0], fractions[1], changes, named[1].name,
         named[1].number, replaceable);
  printf("%d %d %d\n", text[0], text[1], text[2]);
}

/* A variable that gets a number nobody reads on one of two ways */
ALONE int written_in_vain(int x, int y) {
  int result = x * y;
  if (x > y) {
    result = 7;
    if (y > 3) {
      result = x - y;
    } else {
      return x;
    }
  }
  for (int i = 0; i < 3; i++) {
    int last = result;
    result = 9;
    y += last;
    result = y ^ i;
  }
  return result;
}

int main(void) {
  unsigned char bytes[] = {0x81, 0x92, 0xa3, 0xb4, 0xc5, 0xd6, 0xe7, 0xf8, 0x19, 0x2a};
  uint32_t words[3];
  for (int i = 0; i < 3; i++) {
    const unsigned char *p = bytes + i;
    if (i < 2) {
      printf("%x %x %x %llx %llx %llx\n", word(p), backwards(p), half(bytes, (size_t)i),
             (unsigned long long)whole(p), (unsigned long long)wide(p),
             (unsigned long long)with_sign(p));
    }
    printf("%x %x %x\n", big_end(p), three(p), one_twice(p));
    printf("%x\n", written_between(bytes + i, bytes + i));
    memcpy(words, bytes, 8);
    printf("%llx %llx\n", (unsigned long long)two_halves(words),
           (unsigned long long)lost_bits(words));
  }
  int all = turns(), left = turns_left(0, &all);
  printf("%d %d\n", left, all);
  left = turns_left(1, &all);
  printf("%d %d\n", left, all);
  printf("%ld %ld\n", narrow_before(123456789), add_before(10, 3));
  printf("%d\n", high_bit(0x8000fffe));
  constants();
  printf("%d %d %d\n", written_in_vain(9, 5), written_in_vain(9, 2),
         written_in_vain(2, 9));
  printf("%ld\n", small_minus_large());
  printf("%ld\n", count_in_thread(1, 2, 3, 4, 5, 6));
  return 0;
}
