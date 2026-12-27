#ifndef ZIRAN_FENV_H
#define ZIRAN_FENV_H
/* The portable floating environment records explicitly raised exceptions.
 * GNU trap masks affect explicit raises in this image. Arithmetic on ZX
 * numbers itself uses IEEE round-to-nearest and does not set flags. */
#define FE_INVALID 1
#define FE_DIVBYZERO 2
#define FE_OVERFLOW 4
#define FE_UNDERFLOW 8
#define FE_INEXACT 16
#define FE_ALL_EXCEPT 31
#define FE_TONEAREST 0
#define FE_DOWNWARD 1
#define FE_UPWARD 2
#define FE_TOWARDZERO 3

typedef unsigned fexcept_t;

typedef struct {
  fexcept_t exceptions;
  int rounding;
  fexcept_t enabled;
} fenv_t;

fenv_t __c_fenv;
static const fenv_t __c_default_env = {0, FE_TONEAREST, 0};
#define FE_DFL_ENV (&__c_default_env)

#ifdef _GNU_SOURCE
/* Raising SIGFPE must not pull stdio formatting into a partial math.h. */
#include <__signal_core.h>

static inline int fegetexcept(void) {
  return __c_fenv.enabled;
}

static inline int feenableexcept(int mask) {
  int old = fegetexcept();
  __c_fenv.enabled |= mask & FE_ALL_EXCEPT;
  return old;
}

static inline int fedisableexcept(int mask) {
  int old = fegetexcept();
  __c_fenv.enabled &= ~(mask & FE_ALL_EXCEPT);
  return old;
}
#endif

static inline int feclearexcept(int mask) {
  __c_fenv.exceptions &= ~(mask & FE_ALL_EXCEPT);
  return 0;
}

static inline int fetestexcept(int mask) {
  return __c_fenv.exceptions & mask;
}

static inline int fegetexceptflag(fexcept_t *out, int mask) {
  *out = fetestexcept(mask);
  return 0;
}

static inline int feraiseexcept(int mask) {
  __c_fenv.exceptions |= mask & FE_ALL_EXCEPT;
#ifdef _GNU_SOURCE
  if (mask & __c_fenv.enabled) {
    return raise(SIGFPE);
  }
#endif
  return 0;
}

static inline int fesetexceptflag(const fexcept_t *flags, int mask) {
  feclearexcept(mask);
  /* Restoring flags must not raise the corresponding exceptions. */
  __c_fenv.exceptions |= *flags & mask & FE_ALL_EXCEPT;
  return 0;
}

static inline int fegetround(void) {
  return __c_fenv.rounding;
}

static inline int fesetround(int mode) {
  if (mode < FE_TONEAREST || mode > FE_TOWARDZERO) {
    return -1;
  }
  __c_fenv.rounding = mode;
  return 0;
}

static inline int fegetenv(fenv_t *out) {
  *out = __c_fenv;
  return 0;
}

static inline int feholdexcept(fenv_t *out) {
  fegetenv(out);
  __c_fenv.enabled = 0;
  return feclearexcept(FE_ALL_EXCEPT);
}

static inline int fesetenv(const fenv_t *env) {
  __c_fenv = *env;
  return 0;
}

static inline int feupdateenv(const fenv_t *env) {
  int pending = fetestexcept(FE_ALL_EXCEPT);
  fesetenv(env);
  return feraiseexcept(pending);
}
#endif
