/* The number of a relocation must not pass for that of a register. A random program
 * found this: V1 stays in rax for the division while V3 is calculated with a global
 * variable. */
#include <stdio.h>

static const long in[] = {0,  1,   -1,  2,     5,     7,          10,          100,
                          -7, 127, 255, 32768, 65535, 0xffffffff, 0x100000000, 256};
#define INPUTS (sizeof in / sizeof *in)

static struct {
  int a[4];
  long d;
} small = {{1, -2, 300, 40000}, 7};

static long m[8];
long shared;
void *place = &small;
static long total;

unsigned short steps(long v0, unsigned char v1, unsigned char v2, unsigned v3) {
  if (v0 < v3) {
    if (m[4] && v2 >= v1) {
      return v1 != 0;
    }
    for (long i = 0; i < 8; i++) {
      m[v0 & 7] = m[v3 & 7] << (((unsigned char *)m)[v3 & 31] & 31);
      v3 ^= m[i & 7];
    }
  } else {
    v0 |= small.a[v3 & 3];
    v3 -= m[0];
  }
  shared = m[v1 & 7] >> (small.d & 31);
  v3++;
  return v1 / ((v1 & 15) + 1);
}

int main(void) {
  for (unsigned long k = 0; k < 2 * INPUTS; k++) {
    total = total * 31 + steps(in[3 * k % INPUTS], in[(10 * k + 1) % INPUTS],
                               in[(17 * k + 2) % INPUTS], in[(24 * k + 3) % INPUTS]);
  }
  printf("%lx %lx\n", total, shared);
  return 0;
}
