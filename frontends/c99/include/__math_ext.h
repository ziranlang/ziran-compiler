/* Classify at the source type's precision. In particular, a binary32
 * subnormal becomes a normal number if classified as a double. */
static inline int isfinitef(float x) {
  return isfinite(x);
}

static inline int isfinitel(long double x) {
  return isfinite(x);
}

static inline int isinff(float x) {
  return isinf(x);
}

static inline int isinfl(long double x) {
  return isinf(x);
}

static inline int isnanf(float x) {
  return isnan(x);
}

static inline int isnanl(long double x) {
  return isnan(x);
}

static inline int isnormalf(float x) {
  return __classify(x, FLT_MIN) == FP_NORMAL;
}

static inline int isnormall(long double x) {
  return __classify(x, LDBL_MIN) == FP_NORMAL;
}

/* Preserve the declared argument precision for Bionic's exported
 * classifiers, including binary32 subnormals promoted during evaluation. */
static inline int __fpclassify(double x) {
  return fpclassify(x);
}

static inline int __isfinite(double x) {
  return isfinite(x);
}

static inline int __isnan(double x) {
  return isnan(x);
}

static inline int __isinf(double x) {
  return isinf(x);
}

static inline int __isnormal(double x) {
  return isnormal(x);
}

static inline int __fpclassifyf(float x) {
  return fpclassify(x);
}

static inline int __isfinitef(float x) {
  return isfinitef(x);
}

static inline int __isnanf(float x) {
  return isnanf(x);
}

static inline int __isinff(float x) {
  return isinff(x);
}

static inline int __isnormalf(float x) {
  return isnormalf(x);
}

static inline int __fpclassifyl(long double x) {
  return fpclassify(x);
}

static inline int __isfinitel(long double x) {
  return isfinitel(x);
}

static inline int __isnanl(long double x) {
  return isnanl(x);
}

static inline int __isinfl(long double x) {
  return isinfl(x);
}

static inline int __isnormall(long double x) {
  return isnormall(x);
}

static inline int __fpclassifyd(double x) {
  return fpclassify(x);
}

static inline int finite(double x) {
  return isfinite(x);
}

static inline int finitef(float x) {
  return isfinite(x);
}

static inline int __signbit(double x) {
  union {
    double number;
    unsigned words[2];
  } u;

  u.number = x;
  return u.words[1] >> 31;
}

static inline int __signbitf(float x) {
  union {
    float number;
    unsigned bits;
  } u;

  u.number = x;
  return u.bits >> 31;
}

static inline int __signbitl(long double x) {
  return __signbit(x);
}

static inline double drem(double x, double y) {
  return remainder(x, y);
}

static inline float dremf(float x, float y) {
  return remainderf(x, y);
}

static inline double significand(double x) {
  return x && isfinite(x) ? scalbn(x, -ilogb(x)) : x;
}

static inline float significandf(float x) {
  return (float)significand(x);
}

static inline long double significandl(long double x) {
  return significand(x);
}

static inline double scalb(double x, double exponent) {
  if (!isfinite(exponent)) {
    return exponent < 0 ? x / -exponent : x * exponent;
  }
  if (exponent != floor(exponent)) {
    return NAN;
  }
  return scalbn(x, exponent > 2098 ? 2099 : exponent < -2098 ? -2099 : (int)exponent);
}

static inline float scalbf(float x, float exponent) {
  return (float)scalb(x, exponent);
}

static inline void sincos(double x, double *s, double *c) {
  *s = sin(x);
  *c = cos(x);
}

static inline void sincosf(float x, float *s, float *c) {
  *s = sinf(x);
  *c = cosf(x);
}

static inline void sincosl(long double x, long double *s, long double *c) {
  *s = sinl(x);
  *c = cosl(x);
}

static inline float lgammaf_r(float x, int *sign) {
  return (float)lgamma_r(x, sign);
}

static inline long double lgammal_r(long double x, int *sign) {
  return lgamma_r(x, sign);
}

static inline double gamma_r(double x, int *sign) {
  return lgamma_r(x, sign);
}

static inline float gammaf_r(float x, int *sign) {
  return lgammaf_r(x, sign);
}

static inline double gamma(double x) {
  return lgamma(x);
}

static inline float gammaf(float x) {
  return lgammaf(x);
}
