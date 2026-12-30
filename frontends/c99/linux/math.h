/* The C library's math.h, with constants and tests that need no call. Without this,
 * NAN would be a calculation at run time and have the wrong sign. */
#include_next <math.h>

#ifndef __ziran_math
#define __ziran_math
#undef HUGE_VAL
#undef HUGE_VALF
#undef INFINITY
#undef NAN
#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")

#undef isnan
#undef isinf
#undef isfinite
#undef signbit
#define isnan(number) __builtin_isnan(number)
#define isinf(number) __builtin_isinf(number)
#define isfinite(number) __builtin_isfinite(number)
#define signbit(number) __builtin_signbit(number)

/* The C library's own choose by size and name a function for long double. */
#undef fpclassify
#undef isnormal
#define fpclassify(number)                                                             \
  (sizeof(number) == sizeof(float) ? __fpclassifyf(number) : __fpclassify(number))
#define isnormal(number) (fpclassify(number) == FP_NORMAL)
#endif
