#include <stdio.h>

static unsigned long long rest(unsigned long long x, unsigned long long y) {
  return x % y;
}

int main(void) {
  printf("%llu\n", rest(0xffffffffffffffffULL, 10));
  printf("%llu\n", rest(1, 0));
  return 0;
}
