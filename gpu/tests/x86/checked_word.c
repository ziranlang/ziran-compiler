/* Keep the conversions in a dynamic function with calls. Check the truncated
 * value at each boundary, including the negative fraction that becomes zero. */
#include <stdio.h>

static void show(double x, double y) {
  printf("%d %u\n", (int)x, (unsigned)y);
}

int main(void) {
  show(-2147483648.75, -0.75);
  show(2147483647.75, 4294967295.75);
  show(-3.5, 2147483648.5);
  fflush(stdout);
  show(2147483648.0, 0.0);
  return 0;
}
