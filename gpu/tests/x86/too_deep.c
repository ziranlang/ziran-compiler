/* Calls that nest too deep are an error of the program, not a crash. */
#include <stdio.h>

static int down(int n) {
  return n == 0 ? 0 : down(n - 1) + 1;
}

static int forever(int n) {
  return forever(n + 1) + 1;
}

int main(void) {
  printf("%d\n", down(3000));
  fflush(stdout);
  printf("%d\n", forever(0));
  return 0;
}
