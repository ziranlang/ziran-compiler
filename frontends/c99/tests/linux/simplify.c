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
  return 0;
}
