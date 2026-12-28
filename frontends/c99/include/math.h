/* Floating-point functions map to exact ZX builtin operations except where
 * docs/c99.md documents the deviation. */
#ifndef ZIRAN_C99_MATH_H
#define ZIRAN_C99_MATH_H
#include <float.h>
#include <errno.h>
#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling MATH_ERRNO
#include <fenv.h>
#include <limits.h>

#define M_E 2.7182818284590452354
#define M_LOG2E 1.4426950408889634074
#define M_LOG10E 0.43429448190325182765
#define M_LN2 0.69314718055994530942
#define M_LN10 2.30258509299404568402
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_1_PI 0.31830988618379067154
#define M_2_PI 0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2 1.41421356237309504880
#define M_SQRT1_2 0.70710678118654752440

double fabs(double);
double floor(double);
double ceil(double);
double __c_math_fmod(double, double);
double __c_math_sin(double);
double __c_math_cos(double);
double __c_math_tan(double);
double __c_math_asin(double);
double __c_math_acos(double);
double atan(double);
double atan2(double, double);
double __c_math_pow(double, double);
double __c_math_exp(double);
double __c_math_log(double);
double __c_math_log2(double);
double __c_math_log10(double);
double __c_math_sqrt(double);
double cbrt(double);
double __c_math_hypot(double, double);

/* Explicit rounding functions honor the portable environment. */
static inline double rint(double value) {
  if (value == 0.0) {
    return value;
  }
  int mode = fegetround();
  if (mode == FE_DOWNWARD || (mode == FE_TOWARDZERO && value > 0)) {
    return floor(value);
  }
  if (mode == FE_UPWARD || mode == FE_TOWARDZERO) {
    return ceil(value);
  }
  double lower = floor(value);
  double fraction = value - lower;
  double nearest =
      fraction > 0.5 || (fraction == 0.5 && __c_math_fmod(lower, 2.0) != 0.0)
          ? lower + 1.0
          : lower;
  return nearest == 0.0 && value < 0.0 ? -0.0 : nearest;
}

double __c_math_acosh(double);
double asinh(double);
double __c_math_atanh(double);
double __c_math_sinh(double);
double __c_math_cosh(double);
double tanh(double);
double __c_math_log1p(double);
double __c_math_expm1(double);
double trunc(double);
typedef float float_t;
typedef double double_t;
#define INFINITY (1.0f / 0.0f)
#define NAN (0.0f / 0.0f)
#define HUGE_VAL ((double)INFINITY)
#define HUGE_VALF INFINITY
#define HUGE_VALL HUGE_VAL
#ifdef _GNU_SOURCE
#define FP_INFINITE 1
#define FP_NAN 2
#define FP_NORMAL 4
#define FP_SUBNORMAL 8
#define FP_ZERO 16
#else
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#endif
#define FP_ILOGB0 INT_MIN
#define FP_ILOGBNAN INT_MAX

static inline int isnan(double x) {
  return x != x;
}

static inline int isinf(double x) {
  return fabs(x) > DBL_MAX;
}

static inline int isfinite(double x) {
  return fabs(x) <= DBL_MAX;
}

/* Report a domain error for a newly produced NaN, and a range error
 * for poles and finite arguments that overflow. Preserve incoming NaNs. */
static inline double __c_math_result(double x, double y, double result) {
  if (!isnan(x) && !isnan(y)) {
    if (isnan(result)) {
      errno = EDOM;
    } else if (isinf(result) && isfinite(x) && isfinite(y)) {
      errno = ERANGE;
    }
  }
  return result;
}

static inline double sin(double x) {
  return __c_math_result(x, 0, __c_math_sin(x));
}

static inline double cos(double x) {
  return __c_math_result(x, 0, __c_math_cos(x));
}

static inline double tan(double x) {
  return __c_math_result(x, 0, __c_math_tan(x));
}

static inline double asin(double x) {
  return __c_math_result(x, 0, __c_math_asin(x));
}

static inline double acos(double x) {
  return __c_math_result(x, 0, __c_math_acos(x));
}

static inline double exp(double x) {
  return __c_math_result(x, 0, __c_math_exp(x));
}

static inline double log(double x) {
  return __c_math_result(x, 0, __c_math_log(x));
}

static inline double log2(double x) {
  return __c_math_result(x, 0, __c_math_log2(x));
}

static inline double log10(double x) {
  return __c_math_result(x, 0, __c_math_log10(x));
}

static inline double sqrt(double x) {
  return __c_math_result(x, 0, __c_math_sqrt(x));
}

static inline double acosh(double x) {
  return __c_math_result(x, 0, __c_math_acosh(x));
}

static inline double atanh(double x) {
  return __c_math_result(x, 0, __c_math_atanh(x));
}

static inline double sinh(double x) {
  return __c_math_result(x, 0, __c_math_sinh(x));
}

static inline double cosh(double x) {
  return __c_math_result(x, 0, __c_math_cosh(x));
}

static inline double log1p(double x) {
  return __c_math_result(x, 0, __c_math_log1p(x));
}

static inline double expm1(double x) {
  return __c_math_result(x, 0, __c_math_expm1(x));
}

static inline double pow(double x, double y) {
  return __c_math_result(x, y, __c_math_pow(x, y));
}

static inline double hypot(double x, double y) {
  return __c_math_result(x, y, __c_math_hypot(x, y));
}

static inline double fmod(double x, double y) {
  return __c_math_result(x, y, __c_math_fmod(x, y));
}

static inline int signbit(double x) {
  return x < 0 || (x == 0 && 1.0 / x < 0);
}

static inline int __classify(double x, double min) {
  if (isnan(x)) {
    return FP_NAN;
  }
  if (isinf(x)) {
    return FP_INFINITE;
  }
  if (x == 0) {
    return FP_ZERO;
  }
  return fabs(x) < min ? FP_SUBNORMAL : FP_NORMAL;
}

#define fpclassify(x) __classify((x), sizeof(x) == sizeof(float) ? FLT_MIN : DBL_MIN)
#define isnormal(x) (fpclassify(x) == FP_NORMAL)

static inline int isunordered(double a, double b) {
  return isnan(a) || isnan(b);
}

static inline int isgreater(double a, double b) {
  return a > b;
}

static inline int isgreaterequal(double a, double b) {
  return a >= b;
}

static inline int isless(double a, double b) {
  return a < b;
}

static inline int islessequal(double a, double b) {
  return a <= b;
}

static inline int islessgreater(double a, double b) {
  return a < b || a > b;
}

static inline double copysign(double x, double y) {
  return signbit(y) ? -fabs(x) : fabs(x);
}

static inline double nan(const char *tag) {
  (void)tag;
  return NAN;
}

static inline double exp2(double x) {
  return pow(2.0, x);
}

static inline double nearbyint(double x) {
  return rint(x);
}

static inline long lrint(double x) {
  return (long)rint(x);
}

static inline long long llrint(double x) {
  return (long long)rint(x);
}

static inline double round(double x) {
  double magnitude = fabs(x), base = floor(magnitude);
  return copysign(magnitude - base >= 0.5 ? base + 1.0 : base, x);
}

static inline long lround(double x) {
  return (long)round(x);
}

static inline long long llround(double x) {
  return (long long)round(x);
}

static inline double fdim(double x, double y) {
  return isunordered(x, y) ? NAN : x > y ? x - y : 0.0;
}

static inline double fmax(double x, double y) {
  return isnan(y) || x > y || (x == y && !signbit(x)) ? x : y;
}

static inline double fmin(double x, double y) {
  return isnan(y) || x < y || (x == y && signbit(x)) ? x : y;
}

static inline double modf(double x, double *whole) {
  *whole = trunc(x);
  return copysign(isinf(x) ? 0.0 : x - *whole, x);
}

/* Reduce the exponent in exact powers of two to avoid intermediate overflow
 * when both the input and its final scaled value are representable. */
static inline double scalbn(double x, int n) {
  if (!isfinite(x) || x == 0) {
    return x;
  }
  if (n > 2098) {
    return copysign(INFINITY, x);
  }
  if (n < -2098) {
    return copysign(0.0, x);
  }
  while (n > 1023) {
    x *= 0x1p1023;
    n -= 1023;
  }
  while (n < -1022) {
    x *= 0x1p-969;
    n += 969;
  }

  /* Two to the power n is only an exponent. */
  union {
    unsigned long long bits;
    double value;
  } power = {(unsigned long long)(n + 1023) << 52};

  return x * power.value;
}

static inline double ldexp(double x, int n) {
  return scalbn(x, n);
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

static inline int ilogb(double x) {
  if (x == 0) {
    return FP_ILOGB0;
  }
  if (!isfinite(x)) {
    return isnan(x) ? FP_ILOGBNAN : INT_MAX;
  }
  int e;
  frexp(x, &e);
  return e - 1;
}

static inline double logb(double x) {
  if (x == 0) {
    return -INFINITY;
  }
  return isfinite(x) ? (double)ilogb(x) : fabs(x);
}

static inline double nextafter(double x, double y) {
  if (isunordered(x, y)) {
    return x + y;
  }
  if (x == y) {
    return y;
  }
  if (isinf(x)) {
    return copysign(DBL_MAX, x);
  }
  double step = DBL_MIN * DBL_EPSILON;
  if (fabs(x) > DBL_MIN) {
    int e;
    double fraction = frexp(fabs(x), &e);
    if (fraction == 0.5 && ((x > 0) == (x > y))) {
      e--;
    }
    step = scalbn(1.0, e - DBL_MANT_DIG);
  }
  return x < y ? x + step : x - step;
}

static inline double nexttoward(double x, long double y) {
  return nextafter(x, y);
}

/* Retain low quotient bits by reducing against eight divisors first. */
static inline double remquo(double x, double y, int *quo) {
  *quo = 0;
  if (!isfinite(x) || isnan(y) || y == 0) {
    return NAN;
  }
  if (isinf(y)) {
    return x;
  }
  double d = fabs(y), r = fabs(x);
  if (d <= DBL_MAX / 8) {
    r = fmod(r, 8 * d);
  }
  int q = 0;
  while (r >= d) {
    r -= d;
    q++;
  }
  if (r > d - r || (r == d - r && (q & 1))) {
    r -= d;
    q++;
  }
  *quo = signbit(x) == signbit(y) ? q : -q;
  return signbit(x) ? -r : r;
}

static inline double remainder(double x, double y) {
  int q;
  return remquo(x, y, &q);
}

/* Evaluate the lower incomplete gamma by its series near zero. For the
 * upper tail use the continued fraction so erfc does not lose small values
 * to subtraction. Both functions use shape 1/2. */
static inline double __erf_positive(double x, int complement) {
  if (isnan(x)) {
    return x;
  }
  if (x >= 28) {
    return complement ? 0 : 1;
  }
  double t = x * x, factor = x * exp(-t) / sqrt(M_PI);
  if (t < 1.5) {
    double term = 2, sum = term;
    for (int i = 1; i < 128; i++) {
      term *= t / (i + 0.5);
      sum += term;
      if (term <= DBL_EPSILON * sum) {
        break;
      }
    }
    return complement ? 1 - factor * sum : factor * sum;
  }
  double b = t + 0.5, c = 1 / DBL_MIN, d = 1 / b, h = d;
  for (int i = 1; i <= 256; i++) {
    double a = -i * (i - 0.5);
    b += 2;
    d = 1 / (b + a * d);
    c = b + a / c;
    h *= d * c;
    if (fabs(d * c - 1) <= DBL_EPSILON) {
      break;
    }
  }
  return complement ? factor * h : 1 - factor * h;
}

static inline double erf(double x) {
  return copysign(__erf_positive(fabs(x), 0), x);
}

static inline double erfc(double x) {
  double tail = __erf_positive(fabs(x), 1);
  return x < 0 ? 2 - tail : tail;
}

/* Shift to the asymptotic range before applying the Bernoulli corrections
 * to Stirling's series. Reflection supplies the negative half-line. */
static inline double __c_log_gamma(double x) {
  if (!isfinite(x)) {
    return fabs(x);
  }
  if (x && fabs(x) < 0x1p-54) {
    return -log(fabs(x));
  }
  if (x <= 0) {
    if (x == floor(x)) {
      return HUGE_VAL;
    }
    /* Reduce before multiplying by pi. A rounded multiple of pi would
     * otherwise obscure the distance from a nearby pole. */
    double distance = fabs(x - round(x));
    return log(M_PI) - log(sin(M_PI * distance)) - __c_log_gamma(1 - x);
  }
  if (x == 1 || x == 2) {
    return 0;
  }
  double scale = 0;
  while (x < 12) {
    scale -= log(x);
    x++;
  }
  double z = 1 / (x * x);
  double correction =
      1.0 / 12 -
      z * (1.0 / 360 -
           z * (1.0 / 1260 - z * (1.0 / 1680 - z * (1.0 / 1188 - z * 691 / 360360))));
  return scale + (x - 0.5) * log(x) - x + 0.5 * log(2 * M_PI) + correction / x;
}

#ifdef _GNU_SOURCE
int signgam;

static inline double lgamma_r(double x, int *sign) {
  *sign = 1;
  if ((x == 0 && signbit(x)) ||
      (x < 0 && isfinite(x) && x != floor(x) && fmod(floor(-x), 2) == 0)) {
    *sign = -1;
  }
  return __c_log_gamma(x);
}
#endif

static inline double lgamma(double x) {
#ifdef _GNU_SOURCE
  return lgamma_r(x, &signgam);
#else
  return __c_log_gamma(x);
#endif
}

static inline double tgamma(double x) {
  if (fabs(x) < 0x1p-54) {
    return 1 / x;
  }
  if (x < 0 && x == floor(x)) {
    return NAN;
  }
  if (x > 0 && x <= 171 && x == floor(x)) {
    double product = 1;
    while (x > 1) {
      product *= --x;
    }
    return product;
  }
  double value = exp(__c_log_gamma(x));
  return x < 0 && fmod(floor(-x), 2) == 0 ? -value : value;
}

/* Recover the low part of a finite addition. The subtraction from the
 * larger operand is exact and the two returned parts sum to a + b. */
static inline double __c_add_error(double a, double b, double sum) {
  return fabs(a) >= fabs(b) ? (a - sum) + b : (b - sum) + a;
}

/* Dekker's split retains the product residual. Work with normalized inputs
 * so overflow and gradual underflow occur only at the final scaling. */
static inline double fma(double x, double y, double z) {
  if (!isfinite(x) || !isfinite(y) || !x || !y) {
    return x * y + z;
  }
  if (!isfinite(z)) {
    return z;
  }
  if (!z) {
    return x * y;
  }
  int ex, ey, ez;
  double a = frexp(x, &ex), b = frexp(y, &ey), c = frexp(z, &ez);
  int scale = ex + ey;
  if (ez - scale > 55) {
    return z;
  }
  /* A product has at most 106 bits. A smaller addend can still break
   * a tie, so keep its direction even at extreme exponent differences. */
  c = scale - ez > 110 ? copysign(0x1p-112, c) : scalbn(c, ez - scale);
  double split = 134217729 * a;
  double ah = split - (split - a), al = a - ah;
  split = 134217729 * b;
  double bh = split - (split - b), bl = b - bh;
  double p = a * b, sum = p + c;
  double residual = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
  double rest = __c_add_error(p, c, sum);
  double low = rest + residual;
  double tail = __c_add_error(rest, residual, low);
  /* Round an inexact correction to odd so the next addition sees which
   * side of a halfway case the exact product lies on. */
  if (tail) {
    union {
      double value;
      unsigned long long bits;
    } correction = {low};

    if (!(correction.bits & 1)) {
      low = nextafter(low, copysign(INFINITY, tail));
    }
  }
  double total = sum + low;
  if (scale < DBL_MIN_EXP + 2 * DBL_MANT_DIG) {
    /* A subnormal result rounds to whole multiples of 2^-1074. If the
     * first rounding landed on a midpoint, resolve it before scaling. */
    double units = scalbn(fabs(total), scale + 1074);
    if (units - floor(units) == 0.5) {
      double lost = __c_add_error(sum, low, total);
      if (lost) {
        total = nextafter(total, copysign(INFINITY, lost));
      }
    }
  }
  return scalbn(total, scale);
}

static inline double scalbln(double x, long n) {
  return scalbn(x, n > 2098 ? 2099 : n < -2098 ? -2099 : (int)n);
}

/* A binary64 step would disappear on conversion back to binary32. */
static inline float nexttowardf(float x, long double y) {
  if (isunordered(x, y) || x == y) {
    return (float)(isunordered(x, y) ? x + y : y);
  }
  if (x == 0) {
    return (float)copysign(0x1p-149, y);
  }

  union {
    float value;
    unsigned bits;
  } v = {x};

  v.bits += ((x > 0) == (x < y)) ? 1U : -1U;
  return v.value;
}

static inline float nextafterf(float x, float y) {
  return nexttowardf(x, y);
}

static inline long double nextafterl(long double x, long double y) {
  return nextafter(x, y);
}

static inline long double nexttowardl(long double x, long double y) {
  return nexttoward(x, y);
}

static inline float modff(float x, float *whole) {
  double integer;
  double fraction = modf(x, &integer);
  *whole = (float)integer;
  return (float)fraction;
}

static inline long double modfl(long double x, long double *whole) {
  return modf(x, whole);
}

#include "../../../../../modules/math/ziran_bessel.h"

/* POSIX integer orders. Compute the magnitude without negating INT_MIN.
 * Bionic checks Y's pole and positive infinity before applying order parity. */
static inline double jn(int n, double x) {
  if (isnan(x)) {
    return x;
  }
  unsigned order = n < 0 ? 0u - (unsigned)n : (unsigned)n;
  double value = isinf(x) ? 0.0 : ziran_bessel(fabs(x), order, 'J');
  return (order & 1) && ((n < 0) != signbit(x)) ? -value : value;
}

static inline double yn(int n, double x) {
  if (isnan(x) || x < 0) {
    return NAN;
  }
  if (x == 0) {
    return -INFINITY;
  }
  if (isinf(x)) {
    return 0;
  }
  unsigned order = n < 0 ? 0u - (unsigned)n : (unsigned)n;
  double value = ziran_bessel(x, order, 'Y');
  return n < 0 && (order & 1) ? -value : value;
}

static inline double j0(double x) {
  return jn(0, x);
}

static inline double j1(double x) {
  return jn(1, x);
}

static inline double y0(double x) {
  return yn(0, x);
}

static inline double y1(double x) {
  return yn(1, x);
}

#ifdef _GNU_SOURCE

static inline float j0f(float x) {
  return (float)j0(x);
}

static inline float j1f(float x) {
  return (float)j1(x);
}

static inline float jnf(int n, float x) {
  return (float)jn(n, x);
}

static inline float y0f(float x) {
  return (float)y0(x);
}

static inline float y1f(float x) {
  return (float)y1(x);
}

static inline float ynf(int n, float x) {
  return (float)yn(n, x);
}
#endif

/* The portable long double ABI is binary64. Round float arguments and
 * results at the function boundary while sharing the double implementation. */
#define __c_variants(name)                                                             \
  static inline float name##f(float x) {                                               \
    return (float)name(x);                                                             \
  }                                                                                    \
  static inline long double name##l(long double x) {                                   \
    return (long double)name(x);                                                       \
  }

// clang-format off
__c_variants(acos)
__c_variants(asin)
__c_variants(atan)
__c_variants(cos)
__c_variants(sin)
__c_variants(tan)
__c_variants(acosh)
__c_variants(asinh)
__c_variants(atanh)
__c_variants(cosh)
__c_variants(sinh)
__c_variants(tanh)
__c_variants(exp)
__c_variants(exp2)
__c_variants(expm1)
__c_variants(log)
__c_variants(log10)
__c_variants(log1p)
__c_variants(log2)
__c_variants(logb)
__c_variants(cbrt)
__c_variants(fabs)
__c_variants(sqrt)
__c_variants(erf)
__c_variants(erfc)
__c_variants(lgamma)
__c_variants(tgamma)
__c_variants(ceil)
__c_variants(floor)
__c_variants(nearbyint)
__c_variants(rint)
__c_variants(round)
__c_variants(trunc)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, float y) {                                      \
    return (float)name(x, y);                                                          \
  }                                                                                    \
  static inline long double name##l(long double x, long double y) {                    \
    return (long double)name(x, y);                                                    \
  }
    // clang-format off
__c_variants(atan2)
__c_variants(hypot)
__c_variants(pow)
__c_variants(fmod)
__c_variants(remainder)
__c_variants(copysign)
__c_variants(fdim)
__c_variants(fmax)
__c_variants(fmin)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, int *e) {                                       \
    return (float)name(x, e);                                                          \
  }                                                                                    \
  static inline long double name##l(long double x, int *e) {                           \
    return (long double)name(x, e);                                                    \
  }
    // clang-format off
__c_variants(frexp)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, int e) {                                        \
    return (float)name(x, e);                                                          \
  }                                                                                    \
  static inline long double name##l(long double x, int e) {                            \
    return (long double)name(x, e);                                                    \
  }
    // clang-format off
__c_variants(ldexp)
__c_variants(scalbn)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, long e) {                                       \
    return (float)name(x, e);                                                          \
  }                                                                                    \
  static inline long double name##l(long double x, long e) {                           \
    return (long double)name(x, e);                                                    \
  }
    // clang-format off
__c_variants(scalbln)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, float y, int *q) {                              \
    return (float)name(x, y, q);                                                       \
  }                                                                                    \
  static inline long double name##l(long double x, long double y, int *q) {            \
    return (long double)name(x, y, q);                                                 \
  }
    // clang-format off
__c_variants(remquo)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline int name##f(float x) {                                                 \
    return (int)name(x);                                                               \
  }                                                                                    \
  static inline int name##l(long double x) {                                           \
    return (int)name(x);                                                               \
  }
    // clang-format off
__c_variants(ilogb)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline long name##f(float x) {                                                \
    return (long)name(x);                                                              \
  }                                                                                    \
  static inline long name##l(long double x) {                                          \
    return (long)name(x);                                                              \
  }
    // clang-format off
__c_variants(lrint)
__c_variants(lround)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline long long name##f(float x) {                                           \
    return (long long)name(x);                                                         \
  }                                                                                    \
  static inline long long name##l(long double x) {                                     \
    return (long long)name(x);                                                         \
  }
    // clang-format off
__c_variants(llrint)
__c_variants(llround)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(const char *tag) {                                       \
    return (float)name(tag);                                                           \
  }                                                                                    \
  static inline long double name##l(const char *tag) {                                 \
    return (long double)name(tag);                                                     \
  }
    // clang-format off
__c_variants(nan)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float x, float y, float z) {                             \
    return (float)name(x, y, z);                                                       \
  }                                                                                    \
  static inline long double name##l(long double x, long double y, long double z) {     \
    return (long double)name(x, y, z);                                                 \
  }
    // clang-format off
__c_variants(fma)
// clang-format on
#undef __c_variants

#ifdef _GNU_SOURCE
#include <__math_ext.h>
#endif
#endif
