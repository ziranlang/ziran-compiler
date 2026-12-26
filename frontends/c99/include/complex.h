#ifndef ZIRAN_COMPLEX_H
#define ZIRAN_COMPLEX_H
#include <math.h>

#define complex _Complex
#define imaginary _Imaginary
double complex __zxv_complex(double, double);
double __zxv_imag(double complex);
#define _Complex_I ((float complex)__zxv_complex(0, 1))
#define _Imaginary_I ((const float _Imaginary)_Complex_I)
#define I _Imaginary_I

static inline double creal(double complex z) {
  return (double)z;
}

static inline double cimag(double complex z) {
  return __zxv_imag(z);
}

static inline double cabs(double complex z) {
  return hypot(creal(z), cimag(z));
}

static inline double carg(double complex z) {
  return atan2(cimag(z), creal(z));
}

static inline double complex conj(double complex z) {
  return __zxv_complex(creal(z), -cimag(z));
}

static inline double complex cproj(double complex z) {
  if (isinf(creal(z)) || isinf(cimag(z))) {
    return __zxv_complex(INFINITY, copysign(0.0, cimag(z)));
  }
  return z;
}

static inline double complex csqrt(double complex z) {
  double x = creal(z), y = cimag(z);
  if (y == 0) {
    return x < 0 ? __zxv_complex(0, copysign(sqrt(-x), y))
                 : __zxv_complex(sqrt(fabs(x)), y);
  }
  /* Compute the larger component first to avoid subtracting nearly equal numbers. */
  double t = sqrt(0.5 * cabs(z) + 0.5 * fabs(x));
  if (x < 0) {
    return __zxv_complex(fabs(y) / (2 * t), copysign(t, y));
  }
  return __zxv_complex(t, y / (2 * t));
}

static inline double complex cexp(double complex z) {
  double scale = exp(creal(z)), y = cimag(z);
  return __zxv_complex(scale * cos(y), y == 0 ? y : scale * sin(y));
}

static inline double complex clog(double complex z) {
  return __zxv_complex(log(cabs(z)), carg(z));
}

static inline double complex cpow(double complex z, double complex w) {
  if (w == 0) {
    return 1;
  }
  if (cimag(w) == 0 && cimag(z) == 0 && creal(z) >= 0) {
    return pow(creal(z), creal(w));
  }
  return cexp(w * clog(z));
}

static inline double complex csin(double complex z) {
  double x = creal(z), y = cimag(z);
  return __zxv_complex(sin(x) * cosh(y), cos(x) * sinh(y));
}

static inline double complex ccos(double complex z) {
  double x = creal(z), y = cimag(z);
  return __zxv_complex(cos(x) * cosh(y), -sin(x) * sinh(y));
}

static inline double complex ctan(double complex z) {
  return csin(z) / ccos(z);
}

static inline double complex csinh(double complex z) {
  double x = creal(z), y = cimag(z);
  return __zxv_complex(sinh(x) * cos(y), cosh(x) * sin(y));
}

static inline double complex ccosh(double complex z) {
  double x = creal(z), y = cimag(z);
  return __zxv_complex(cosh(x) * cos(y), sinh(x) * sin(y));
}

static inline double complex ctanh(double complex z) {
  return csinh(z) / ccosh(z);
}

static inline double complex casinh(double complex z) {
  if (cimag(z) == 0) {
    return __zxv_complex(asinh(creal(z)), cimag(z));
  }
  if (creal(z) < 0) {
    return -casinh(-z);
  }
  return clog(z + csqrt(z * z + 1));
}

static inline double complex cacosh(double complex z) {
  return clog(z + csqrt(z - 1) * csqrt(z + 1));
}

static inline double complex catanh(double complex z) {
  return 0.5 * (clog(1 + z) - clog(1 - z));
}

static inline double complex casin(double complex z) {
  return -I * casinh(I * z);
}

static inline double complex cacos(double complex z) {
  if (cimag(z) == 0 && fabs(creal(z)) <= 1) {
    return __zxv_complex(acos(creal(z)), -cimag(z));
  }
  return M_PI_2 - casin(z);
}

static inline double complex catan(double complex z) {
  return -I * catanh(I * z);
}

/* The portable long double ABI is binary64. Round float arguments and
 * results at the function boundary while sharing the double implementation. */
#define __c_variants(name)                                                             \
  static inline float complex name##f(float complex x) {                               \
    return (float complex)name(x);                                                     \
  }                                                                                    \
  static inline long double complex name##l(long double complex x) {                   \
    return (long double complex)name(x);                                               \
  }
// clang-format off
__c_variants(cacos)
__c_variants(casin)
__c_variants(catan)
__c_variants(ccos)
__c_variants(csin)
__c_variants(ctan)
__c_variants(cacosh)
__c_variants(casinh)
__c_variants(catanh)
__c_variants(ccosh)
__c_variants(csinh)
__c_variants(ctanh)
__c_variants(cexp)
__c_variants(clog)
__c_variants(csqrt)
__c_variants(conj)
__c_variants(cproj)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float name##f(float complex x) {                                       \
    return (float)name(x);                                                             \
  }                                                                                    \
  static inline long double name##l(long double complex x) {                           \
    return (long double)name(x);                                                       \
  }
    // clang-format off
__c_variants(cabs)
__c_variants(carg)
__c_variants(cimag)
__c_variants(creal)
// clang-format on
#undef __c_variants

#define __c_variants(name)                                                             \
  static inline float complex name##f(float complex x, float complex y) {              \
    return (float complex)name(x, y);                                                  \
  }                                                                                    \
  static inline long double complex name##l(long double complex x,                     \
                                            long double complex y) {                   \
    return (long double complex)name(x, y);                                            \
  }
    // clang-format off
__c_variants(cpow)
// clang-format on
#undef __c_variants

#endif
