/* A float that no integer can hold. */
#include <stdio.h>

static unsigned whole(double x) {
  return (unsigned)x;
}

int main(void) {
  printf("%u %u\n", whole(-0.9), whole(4294967295.5));
  fflush(stdout);
  printf("%u\n", whole(-1.0));
  return 0;
}
