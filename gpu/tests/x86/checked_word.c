/* Keep the conversions in a dynamic function with calls. Check the truncated
 * value at each boundary, including the negative fraction that becomes zero. */
#include <stdio.h>

static void show(double x, double y) {
  printf("%d %u\n", (int)x, (unsigned)y);
}

static unsigned slot(double index, int change) {
  if (index >= 1.0 && index <= 4294967295.0 && (double)(unsigned)index == index) {
    if (change) {
      index = 4.0;
    }
    return (unsigned)index - 1;
  }
  return 99;
}

int main(void) {
  if (slot(1, 0) != 0 || slot(3.5, 0) != 99 || slot(4294967295.0, 0) != 4294967294u ||
      slot(0, 0) != 99 || slot(2, 1) != 3) {
    return 1;
  }
  show(-2147483648.75, -0.75);
  show(2147483647.75, 4294967295.75);
  show(-3.5, 2147483648.5);
  fflush(stdout);
  show(2147483648.0, 0.0);
  return 0;
}
