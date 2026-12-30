/* A division by zero stops the program at its line. */
#include <stdio.h>

static int divide(int x, int y) {
  return x / y;
}

int main(void) {
  printf("%d\n", divide(-7, 2));
  printf("%d\n", divide(-2147483647 - 1, -1));
  printf("%d\n", divide(1, 0));
  return 0;
}
