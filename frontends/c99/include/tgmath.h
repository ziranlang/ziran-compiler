#ifndef ZIRAN_TGMATH_H
#define ZIRAN_TGMATH_H
#include <complex.h>

/* List generic arguments first, then calls for real and complex inputs at
 * both portable precisions. Parentheses suppress recursive macro expansion. */
#define acos(x) __c_tgmath1(x, (acos)(x), (acosf)(x), (cacos)(x), (cacosf)(x))
#define asin(x) __c_tgmath1(x, (asin)(x), (asinf)(x), (casin)(x), (casinf)(x))
#define atan(x) __c_tgmath1(x, (atan)(x), (atanf)(x), (catan)(x), (catanf)(x))
#define cos(x) __c_tgmath1(x, (cos)(x), (cosf)(x), (ccos)(x), (ccosf)(x))
#define sin(x) __c_tgmath1(x, (sin)(x), (sinf)(x), (csin)(x), (csinf)(x))
#define tan(x) __c_tgmath1(x, (tan)(x), (tanf)(x), (ctan)(x), (ctanf)(x))
#define acosh(x) __c_tgmath1(x, (acosh)(x), (acoshf)(x), (cacosh)(x), (cacoshf)(x))
#define asinh(x) __c_tgmath1(x, (asinh)(x), (asinhf)(x), (casinh)(x), (casinhf)(x))
#define atanh(x) __c_tgmath1(x, (atanh)(x), (atanhf)(x), (catanh)(x), (catanhf)(x))
#define cosh(x) __c_tgmath1(x, (cosh)(x), (coshf)(x), (ccosh)(x), (ccoshf)(x))
#define sinh(x) __c_tgmath1(x, (sinh)(x), (sinhf)(x), (csinh)(x), (csinhf)(x))
#define tanh(x) __c_tgmath1(x, (tanh)(x), (tanhf)(x), (ctanh)(x), (ctanhf)(x))
#define exp(x) __c_tgmath1(x, (exp)(x), (expf)(x), (cexp)(x), (cexpf)(x))
#define log(x) __c_tgmath1(x, (log)(x), (logf)(x), (clog)(x), (clogf)(x))
#define sqrt(x) __c_tgmath1(x, (sqrt)(x), (sqrtf)(x), (csqrt)(x), (csqrtf)(x))
#define fabs(x) __c_tgmath1(x, (fabs)(x), (fabsf)(x), (cabs)(x), (cabsf)(x))
#define pow(x, y)                                                                      \
  __c_tgmath2(x, y, (pow)(x, y), (powf)(x, y), (cpow)(x, y), (cpowf)(x, y))
#define carg(x) __c_tgmath1(x, (carg)(x), (cargf)(x), (carg)(x), (cargf)(x))
#define cimag(x) __c_tgmath1(x, (cimag)(x), (cimagf)(x), (cimag)(x), (cimagf)(x))
#define conj(x) __c_tgmath1(x, (conj)(x), (conjf)(x), (conj)(x), (conjf)(x))
#define cproj(x) __c_tgmath1(x, (cproj)(x), (cprojf)(x), (cproj)(x), (cprojf)(x))
#define creal(x) __c_tgmath1(x, (creal)(x), (crealf)(x), (creal)(x), (crealf)(x))
#define ceil(x) __c_tgmath1(x, (ceil)(x), (ceilf)(x), (ceil)(x), (ceilf)(x))
#define floor(x) __c_tgmath1(x, (floor)(x), (floorf)(x), (floor)(x), (floorf)(x))
#define rint(x) __c_tgmath1(x, (rint)(x), (rintf)(x), (rint)(x), (rintf)(x))
#define trunc(x) __c_tgmath1(x, (trunc)(x), (truncf)(x), (trunc)(x), (truncf)(x))
#define round(x) __c_tgmath1(x, (round)(x), (roundf)(x), (round)(x), (roundf)(x))
#define exp2(x) __c_tgmath1(x, (exp2)(x), (exp2f)(x), (exp2)(x), (exp2f)(x))
#define log2(x) __c_tgmath1(x, (log2)(x), (log2f)(x), (log2)(x), (log2f)(x))
#define log10(x) __c_tgmath1(x, (log10)(x), (log10f)(x), (log10)(x), (log10f)(x))
#define erf(x) __c_tgmath1(x, (erf)(x), (erff)(x), (erf)(x), (erff)(x))
#define erfc(x) __c_tgmath1(x, (erfc)(x), (erfcf)(x), (erfc)(x), (erfcf)(x))
#define lgamma(x) __c_tgmath1(x, (lgamma)(x), (lgammaf)(x), (lgamma)(x), (lgammaf)(x))
#define tgamma(x) __c_tgmath1(x, (tgamma)(x), (tgammaf)(x), (tgamma)(x), (tgammaf)(x))
#define cbrt(x) __c_tgmath1(x, (cbrt)(x), (cbrtf)(x), (cbrt)(x), (cbrtf)(x))
#define expm1(x) __c_tgmath1(x, (expm1)(x), (expm1f)(x), (expm1)(x), (expm1f)(x))
#define log1p(x) __c_tgmath1(x, (log1p)(x), (log1pf)(x), (log1p)(x), (log1pf)(x))
#define nearbyint(x)                                                                   \
  __c_tgmath1(x, (nearbyint)(x), (nearbyintf)(x), (nearbyint)(x), (nearbyintf)(x))
#define ilogb(x) __c_tgmath1(x, (ilogb)(x), (ilogbf)(x), (ilogb)(x), (ilogbf)(x))
#define llrint(x) __c_tgmath1(x, (llrint)(x), (llrintf)(x), (llrint)(x), (llrintf)(x))
#define llround(x)                                                                     \
  __c_tgmath1(x, (llround)(x), (llroundf)(x), (llround)(x), (llroundf)(x))
#define logb(x) __c_tgmath1(x, (logb)(x), (logbf)(x), (logb)(x), (logbf)(x))
#define lrint(x) __c_tgmath1(x, (lrint)(x), (lrintf)(x), (lrint)(x), (lrintf)(x))
#define lround(x) __c_tgmath1(x, (lround)(x), (lroundf)(x), (lround)(x), (lroundf)(x))
#define atan2(x, y)                                                                    \
  __c_tgmath2(x, y, (atan2)(x, y), (atan2f)(x, y), (atan2)(x, y), (atan2f)(x, y))
#define hypot(x, y)                                                                    \
  __c_tgmath2(x, y, (hypot)(x, y), (hypotf)(x, y), (hypot)(x, y), (hypotf)(x, y))
#define remainder(x, y)                                                                \
  __c_tgmath2(x, y, (remainder)(x, y), (remainderf)(x, y), (remainder)(x, y),          \
              (remainderf)(x, y))
#define fdim(x, y)                                                                     \
  __c_tgmath2(x, y, (fdim)(x, y), (fdimf)(x, y), (fdim)(x, y), (fdimf)(x, y))
#define fmax(x, y)                                                                     \
  __c_tgmath2(x, y, (fmax)(x, y), (fmaxf)(x, y), (fmax)(x, y), (fmaxf)(x, y))
#define fmin(x, y)                                                                     \
  __c_tgmath2(x, y, (fmin)(x, y), (fminf)(x, y), (fmin)(x, y), (fminf)(x, y))
#define fmod(x, y)                                                                     \
  __c_tgmath2(x, y, (fmod)(x, y), (fmodf)(x, y), (fmod)(x, y), (fmodf)(x, y))
#define nextafter(x, y)                                                                \
  __c_tgmath2(x, y, (nextafter)(x, y), (nextafterf)(x, y), (nextafter)(x, y),          \
              (nextafterf)(x, y))
#define copysign(x, y)                                                                 \
  __c_tgmath2(x, y, (copysign)(x, y), (copysignf)(x, y), (copysign)(x, y),             \
              (copysignf)(x, y))
#define frexp(x, y)                                                                    \
  __c_tgmath1(x, (frexp)(x, y), (frexpf)(x, y), (frexp)(x, y), (frexpf)(x, y))
#define ldexp(x, y)                                                                    \
  __c_tgmath1(x, (ldexp)(x, y), (ldexpf)(x, y), (ldexp)(x, y), (ldexpf)(x, y))
#define scalbn(x, y)                                                                   \
  __c_tgmath1(x, (scalbn)(x, y), (scalbnf)(x, y), (scalbn)(x, y), (scalbnf)(x, y))
#define scalbln(x, y)                                                                  \
  __c_tgmath1(x, (scalbln)(x, y), (scalblnf)(x, y), (scalbln)(x, y), (scalblnf)(x, y))
#define nexttoward(x, y)                                                               \
  __c_tgmath1(x, (nexttoward)(x, y), (nexttowardf)(x, y), (nexttoward)(x, y),          \
              (nexttowardf)(x, y))
#define remquo(x, y, z)                                                                \
  __c_tgmath2(x, y, (remquo)(x, y, z), (remquof)(x, y, z), (remquo)(x, y, z),          \
              (remquof)(x, y, z))
#define fma(x, y, z)                                                                   \
  __c_tgmath3(x, y, z, (fma)(x, y, z), (fmaf)(x, y, z), (fma)(x, y, z), (fmaf)(x, y, z))
#endif
