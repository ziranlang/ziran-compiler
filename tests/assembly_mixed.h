#define PARAMS                                                                         \
  float a, double b, unsigned n, float c, long long w, double d, float e, unsigned m,  \
      double f, float g, double h, float i, double j, float k, double l, unsigned o,   \
      double p, float q, long long r, double s
#define ARGS a, b, n, c, w, d, e, m, f, g, h, i, j, k, l, o, p, q, r, s

#ifndef ZX_FIXTURE
typedef double WideEntry(unsigned, ZxMemory *, void *, PARAMS);
typedef float SingleEntry(unsigned, ZxMemory *, void *, PARAMS);

struct Mixed {
  WideEntry *wide;
  SingleEntry *single;
  unsigned wide_id, single_id, indirect, narrow;
};
#endif
