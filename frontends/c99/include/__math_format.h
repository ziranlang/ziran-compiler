#ifndef ZIRAN_C99_MATH_FORMAT_H
#define ZIRAN_C99_MATH_FORMAT_H
/* Both printf families need these operations. Keep their definitions shared
 * with math.h without bringing in the rest of the math library. */
#include <float.h>

double fabs(double);
double floor(double);

static inline int isnan(double x) {
  return x != x;
}

static inline int isfinite(double x) {
  return fabs(x) <= DBL_MAX;
}

static inline int signbit(double x) {
  return x < 0 || (x == 0 && 1.0 / x < 0);
}

static inline double frexp(double x, int *exponent) {
  int e = 0;
  if (x != 0 && isfinite(x)) {
    while (fabs(x) >= 0x1p32) {
      x *= 0x1p-32;
      e += 32;
    }
    while (fabs(x) < 0x1p-32) {
      x *= 0x1p32;
      e -= 32;
    }
    while (fabs(x) >= 1.0) {
      x *= 0.5;
      e++;
    }
    while (fabs(x) < 0.5) {
      x *= 2.0;
      e--;
    }
  }
  *exponent = e;
  return x;
}

#endif
