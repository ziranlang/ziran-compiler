/* Reading far behind all memory. */
#include <stdio.h>

static int read(const int *p) {
  return p[0];
}

int main(void) {
  int x = 5;
  printf("%d\n", read(&x));
  fflush(stdout);
  printf("%d\n", read((const int *)0xfffffff0u));
  return 0;
}
