/* A float that no integer can hold. */
#include <stdio.h>

static long long whole(double x) {
  return (long long)x;
}

int main(void) {
  printf("%lld %lld\n", whole(-1.9), whole(-9223372036854775808.0));
  fflush(stdout);
  printf("%lld\n", whole(9223372036854775808.0));
  return 0;
}
