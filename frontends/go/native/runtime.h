/* Runtime for Go programs compiled through the C99 path. It holds what Go's
 * language definition needs and no library policy. */
#if !defined(__GNUC__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The number of a function whose address the program takes. The generated
 * go_call_plain, go_fire and go_describe call one by its C type; 0 is no function. */
typedef int32_t GoCode;

enum { K_go_main = 1, K_go_wake_sleeper };

typedef struct {
  const uint8_t *p;
  int64_t n;
} GoString;

typedef struct {
  void *p;
  int64_t n, c;
} GoSlice;

typedef struct {
  uint8_t *p;
  int64_t n, c;
} GoBytes;

typedef struct {
  int32_t *p;
  int64_t n, c;
} GoRunes;

typedef struct {
  double re, im;
} GoComplex;

typedef struct {
  float re, im;
} GoComplex64;

typedef struct GoFunc {
  GoCode code;
} GoFunc;
typedef struct GoChan GoChan;
typedef struct GoType GoType;

typedef struct {
  GoString name, tag, package;
  const GoType *type;
  int64_t offset;
  int64_t embedded;
} GoField;

typedef struct {
  GoString name, signature;
  GoCode code, bound, expression;
  const GoType *bound_type, *expression_type;
} GoMethod;

typedef struct {
  GoCode code;
  void *receiver;
} GoBoundMethod;

/* internal/reflectlite in std mirrors these layouts. */
struct GoType {
  GoString name, bare, package;
  int32_t kind;
  uint32_t reflect_kind;
  int64_t size;
  const GoType *elem, *key;
  int64_t length;
  const GoField *fields;
  int64_t count;
  const GoMethod *methods;
  int64_t method_count;
  const GoType *pointer;       /* The type *T, when the program has it. */
  const GoType *const *params; /* Parameters, then results. */
  int64_t ins, outs, variadic;
};

typedef struct {
  const GoType *t;
  void *data;
} GoAny;

typedef struct {
  const GoType *t;
  GoCode code;
} GoCache;

enum {
  GO_BOOL = 1,
  GO_INT,
  GO_UINT,
  GO_FLOAT32,
  GO_FLOAT64,
  GO_STRING,
  GO_POINTER,
  GO_STRUCT,
  GO_ARRAY,
  GO_SLICE_KIND,
  GO_MAP,
  GO_FUNC,
  GO_INTERFACE,
  GO_UNSAFE,
  GO_CHAN,
  GO_COMPLEX
};

#define GO_TEXT(s, n) ((GoString){(const uint8_t *)(s), (n)})
#define GO_CHECK(p)                                                                    \
  do {                                                                                 \
    if (!(p))                                                                          \
      go_nil();                                                                        \
  } while (0)
#define GO_BOUND(i, n)                                                                 \
  do {                                                                                 \
    if ((uint64_t)(i) >= (uint64_t)(n))                                                \
      go_index((int64_t)(i), (n));                                                     \
  } while (0)
#define GO_SLICE(low, high, limit, size)                                               \
  do {                                                                                 \
    if ((low) < 0 || (high) < (low) || (limit) < (high) || (limit) > (size))           \
      go_slice_failed((low), (high), (size));                                          \
  } while (0)
#define GO_MAKE(n, limit, size)                                                        \
  do {                                                                                 \
    if ((n) < 0 || (limit) < (n) || (limit) > 2147483647 / (int64_t)(size))            \
      go_make_failed((n), (limit), (size));                                            \
  } while (0)
#define GO_METHOD(v, cache, name)                                                      \
  ((v).t && (cache).t == (v).t ? (cache).code : go_method(&(cache), (v).t, (name)))

static int go_argc;
static char **go_argv;
static void go_flush(void);
static void go_call_plain(GoCode code, void *env);
static void go_fire(GoCode code, void *env, GoAny arg, uint64_t a, int64_t b);
static GoString go_describe(GoCode code, void *data);
static void go_trace_value(GoAny value);

#if !defined(__GNUC__)
#define GO_ON_ZX
#include <ziran.h>
#endif

#ifdef GO_ON_ZX
#include "heap.h"
#else
/* A host C compiler only builds the tests. Memory comes from zeroed blocks there and
 * nothing is returned. */
static int64_t go_block, go_block_end; /* Addresses. */

static void *go_new_block(int64_t size) {
  if (size > 65536) {
    void *p = calloc(1, (size_t)size);
    if (!p) {
      fputs("fatal error: out of memory\n", stderr);
      exit(2);
    }
    return p;
  }
  int64_t room = 1048576;
  go_block = (int64_t)(uintptr_t)calloc(1, (size_t)room);
  if (!go_block) {
    fputs("fatal error: out of memory\n", stderr);
    exit(2);
  }
  go_block_end = go_block + room;
  int64_t at = go_block;
  go_block += size;
  return (void *)(uintptr_t)at;
}

static inline void *go_take(int64_t size, bool plain) {
  (void)plain;
  size = (size + 7) & ~(int64_t)7;
  if (size == 0) {
    size = 8;
  }
  if (size > go_block_end - go_block) {
    return go_new_block(size);
  }
  int64_t at = go_block;
  go_block += size;
  return (void *)(uintptr_t)at;
}

static void go_collect(void) {
}

static int64_t go_live, go_total, go_allocated, go_heap_limit, go_reserved,
    go_collections;
static int go_heap_percent = 100;

enum { GO_PAGE = 32768 };
#endif

/* SIZE cleared bytes that may come to hold pointers. */
static inline void *go_new(int64_t size) {
  return go_take(size, false);
}

/* SIZE cleared bytes that never do. */
static inline void *go_new_plain(int64_t size) {
  return go_take(size, true);
}

static inline void go_move(void *to, const void *from, int64_t n) {
  if (n > 0) {
    memmove(to, from, (size_t)n);
  }
}

static inline void go_copy(void *to, const void *from, int64_t n) {
  if (n > 0) {
    memcpy(to, from, (size_t)n);
  }
}

static inline void go_zero(void *to, int64_t n) {
  if (n > 0) {
    memset(to, 0, (size_t)n);
  }
}

/* Panics and deferred calls. A panic calls what is deferred on top of the function
 * that panicked. Only a function that defers a call which may recover needs a place to
 * jump back to. */
typedef struct GoDeferred {
  GoFunc *call;
  struct GoDeferred *next;
  bool recovers; /* The deferred function itself may call recover. */
} GoDeferred;

typedef struct GoFrame {
  struct GoFrame *outer;
  GoDeferred *deferred;
  jmp_buf *jump; /* Zero when no deferred call can recover. */
  bool panicking, recovered;
  GoAny value;
} GoFrame;

static GoFrame *go_frame; /* Functions with deferred calls. */
/* The frame that calls a deferred function, for that function to take when it starts.
 */
static GoFrame *go_called;

static inline void go_enter(GoFrame *f, jmp_buf *jump) {
  f->outer = go_frame;
  f->deferred = 0;
  f->jump = jump;
  f->panicking = f->recovered = false;
  go_frame = f;
}

static inline void go_defer(GoFrame *f, GoDeferred *d, GoFunc *call, bool recovers) {
  d->call = call;
  d->recovers = recovers;
  d->next = f->deferred;
  f->deferred = d;
}

static inline void go_run_one(GoFrame *f) {
  GoDeferred *d = f->deferred;
  f->deferred = d->next;
  if (d->recovers) {
    go_called = f;
    go_call_plain(d->call->code, d->call);
    go_called = 0;
  } else {
    go_call_plain(d->call->code, d->call);
  }
}

static inline void go_run_deferred(GoFrame *f) {
  while (f->deferred) {
    go_run_one(f);
  }
  go_frame = f->outer;
}

static _Noreturn void go_panic(GoAny value) {
  while (go_frame) {
    /* The panic replaces one whose deferred calls were running. */
    GoFrame *f = go_frame;
    f->value = value;
    f->panicking = true;
    f->recovered = false;
    while (f->deferred) {
      go_run_one(f);
      if (f->recovered) {
        _longjmp(*f->jump, 1);
      }
    }
    go_frame = f->outer;
  }
  go_flush();
  fputs("panic: ", stderr);
  go_trace_value(value);
  fputs("\n\ngoroutine 1 [running]:\n", stderr);
  exit(2);
}

static const GoType *const go_error_type; /* runtime.errorString */

static _Noreturn void go_panic_text(const char *text) {
  GoString *s = go_new(sizeof *s);
  *s = GO_TEXT(text, (int64_t)strlen(text));
  go_panic((GoAny){go_error_type, s});
}

/* A failure that the program cannot recover from. */
static _Noreturn void go_fatal(const char *text) {
  go_flush();
  fprintf(stderr, "fatal error: %s\n", text);
  exit(2);
}

static inline GoFrame *go_take_called(void) {
  GoFrame *called = go_called;
  go_called = 0;
  return called;
}

static GoAny go_recover(GoFrame *called) {
  if (!called || !called->panicking || called->recovered) {
    return (GoAny){0};
  }
  called->recovered = true;
  return called->value;
}

static void go_unreachable(void) {
  go_panic_text("unreachable");
}

static _Noreturn void go_nil(void) {
  go_panic_text("runtime error: invalid memory address or nil pointer dereference");
}

static _Noreturn void go_make_failed(int64_t n, int64_t limit, int64_t size) {
  go_panic_text(n < 0 || n > 2147483647 / size
                    ? "runtime error: makeslice: len out of range"
                    : "runtime error: makeslice: cap out of range");
}

static _Noreturn void go_index(int64_t i, int64_t n) {
  char *text = go_new_plain(96);
  if (i < 0) {
    snprintf(text, 96, "runtime error: index out of range [%lld]", (long long)i);
  } else {
    snprintf(text, 96, "runtime error: index out of range [%lld] with length %lld",
             (long long)i, (long long)n);
  }
  go_panic_text(text);
}

static _Noreturn void go_slice_failed(int64_t low, int64_t high, int64_t size) {
  char *text = go_new_plain(96);
  if (high < 0 || high > size) {
    snprintf(text, 96,
             "runtime error: slice bounds out of range [:%lld] with capacity %lld",
             (long long)high, (long long)size);
  } else {
    snprintf(text, 96, "runtime error: slice bounds out of range [%lld:%lld]",
             (long long)low, (long long)high);
  }
  go_panic_text(text);
}

/* Text. */
static GoString go_c_text(const char *s) {
  return s ? GO_TEXT(s, (int64_t)strlen(s)) : (GoString){0};
}

static inline bool go_same_text(GoString a, GoString b) {
  if (a.n != b.n) {
    return false;
  }
  if (a.n == 0 || a.p == b.p) {
    return true;
  }
  if (a.n >= 8) {
    uint64_t x, y;
    memcpy(&x, a.p, 8);
    memcpy(&y, b.p, 8);
    if (x != y || a.n > 16) {
      return x == y && memcmp(a.p, b.p, (size_t)a.n) == 0;
    }
    memcpy(&x, a.p + a.n - 8, 8);
    memcpy(&y, b.p + b.n - 8, 8);
    return x == y;
  }
  if (a.n >= 4) {
    uint32_t x, y, u, v;
    memcpy(&x, a.p, 4);
    memcpy(&y, b.p, 4);
    memcpy(&u, a.p + a.n - 4, 4);
    memcpy(&v, b.p + b.n - 4, 4);
    return x == y && u == v;
  }
  return a.p[0] == b.p[0] && a.p[a.n / 2] == b.p[b.n / 2] &&
         a.p[a.n - 1] == b.p[b.n - 1];
}

static inline int go_compare(GoString a, GoString b) {
  int64_t n = a.n < b.n ? a.n : b.n;
  if (n >= 8) {
    /* Most texts differ in their first bytes. */
    uint64_t x, y;
    memcpy(&x, a.p, 8);
    memcpy(&y, b.p, 8);
    if (x != y) {
      return __builtin_bswap64(x) < __builtin_bswap64(y) ? -1 : 1;
    }
  }
  int order = n ? memcmp(a.p, b.p, (size_t)n) : 0;
  return order ? order : a.n < b.n ? -1 : a.n > b.n;
}

static GoString go_concat(GoString a, GoString b) {
  if (!a.n) {
    return b;
  }
  if (!b.n) {
    return a;
  }
  uint8_t *p = go_new_plain(a.n + b.n);
  memcpy(p, a.p, (size_t)a.n);
  memcpy(p + a.n, b.p, (size_t)b.n);
  return (GoString){p, a.n + b.n};
}

static GoString go_slice_text(GoString s, int64_t low, int64_t high) {
  if (low < 0 || high < low || high > s.n) {
    go_slice_failed(low, high, s.n);
  }
  return (GoString){s.p + (low == high ? 0 : low), high - low};
}

static int32_t go_decode(GoString s, int64_t at, int64_t *width) {
  const uint8_t *p = s.p + at;
  int64_t left = s.n - at;
  int32_t c = p[0];
  *width = 1;
  if (c < 128) {
    return c;
  }
  int need = c >= 0xc2 && c < 0xe0   ? 1
             : c >= 0xe0 && c < 0xf0 ? 2
             : c >= 0xf0 && c < 0xf5 ? 3
                                     : 0;
  if (!need || left <= need) {
    return 0xfffd;
  }
  int32_t r = c & (0x3f >> need);
  for (int i = 1; i <= need; i++) {
    if ((p[i] & 0xc0) != 0x80) {
      return 0xfffd;
    }
    r = r << 6 | (p[i] & 0x3f);
  }
  if ((need == 2 && r < 0x800) || (need == 3 && (r < 0x10000 || r > 0x10ffff)) ||
      (r >= 0xd800 && r < 0xe000)) {
    return 0xfffd;
  }
  *width = need + 1;
  return r;
}

static int go_encode(uint8_t *p, int64_t r) {
  if (r < 0 || r > 0x10ffff || (r >= 0xd800 && r < 0xe000)) {
    r = 0xfffd;
  }
  if (r < 0x80) {
    p[0] = (uint8_t)r;
    return 1;
  }
  if (r < 0x800) {
    p[0] = (uint8_t)(0xc0 | r >> 6);
    p[1] = (uint8_t)(0x80 | (r & 63));
    return 2;
  }
  if (r < 0x10000) {
    p[0] = (uint8_t)(0xe0 | r >> 12);
    p[1] = (uint8_t)(0x80 | (r >> 6 & 63));
    p[2] = (uint8_t)(0x80 | (r & 63));
    return 3;
  }
  p[0] = (uint8_t)(0xf0 | r >> 18);
  p[1] = (uint8_t)(0x80 | (r >> 12 & 63));
  p[2] = (uint8_t)(0x80 | (r >> 6 & 63));
  p[3] = (uint8_t)(0x80 | (r & 63));
  return 4;
}

static GoString go_text_of_rune(int64_t r) {
  uint8_t *p = go_new_plain(4);
  return (GoString){p, go_encode(p, r)};
}

static GoString go_text_of_bytes(GoBytes b) {
  uint8_t *p = go_new_plain(b.n);
  go_copy(p, b.p, b.n);
  return (GoString){p, b.n};
}

static GoBytes go_bytes_of_text(GoString s) {
  uint8_t *p = go_new_plain(s.n);
  go_copy(p, s.p, s.n);
  return (GoBytes){p, s.n, s.n};
}

static GoString go_text_of_runes(GoRunes r) {
  uint8_t *p = go_new_plain(r.n * 4);
  int64_t n = 0;
  for (int64_t i = 0; i < r.n; i++) {
    n += go_encode(p + n, r.p[i]);
  }
  return (GoString){p, n};
}

static GoRunes go_runes_of_text(GoString s) {
  int32_t *p = go_new_plain(s.n * 4);
  int64_t n = 0, width = 0;
  for (int64_t i = 0; i < s.n; i += width) {
    p[n++] = go_decode(s, i, &width);
  }
  return (GoRunes){p, n, n};
}

/* S with room for MORE elements. A slice whose address never leaves a function can stay
   in registers there, so this returns the new one. */
static GoSlice go_grown(GoSlice s, int64_t more, int64_t size, bool plain) {
  int64_t need = s.n + more, c = s.c < 256 ? s.c * 2 : s.c + (s.c + 768) / 4;
  if (c < need) {
    c = need;
  }
  if (c * size < 8) {
    c = 8 / size;
  }
  void *p = go_take(c * size, plain);
  go_copy(p, s.p, s.n * size);
  return (GoSlice){p, s.n, c};
}

#include "json.h"

/* Numbers. */
static inline uint64_t go_bits64(double x) {
  uint64_t b;
  memcpy(&b, &x, 8);
  return b;
}

static inline double go_from64(uint64_t b) {
  double x;
  memcpy(&x, &b, 8);
  return x;
}

static inline uint32_t go_bits32(float x) {
  uint32_t b;
  memcpy(&b, &x, 4);
  return b;
}

static inline float go_from32(uint32_t b) {
  float x;
  memcpy(&x, &b, 4);
  return x;
}

static inline int64_t go_signed(double x) {
  return x >= -9223372036854775808.0 && x < 9223372036854775808.0
             ? (int64_t)x
             : (-9223372036854775807ll - 1);
}

static inline uint64_t go_unsigned(double x) {
  if (x >= 9223372036854775808.0 && x < 18446744073709551616.0) {
    return (uint64_t)(int64_t)(x - 9223372036854775808.0) + 9223372036854775808ull;
  }
  return (uint64_t)go_signed(x);
}

static double go_min(double a, double b) {
  return a != a || b != b   ? NAN
         : a == 0 && b == 0 ? (signbit(a) ? a : b)
         : a < b            ? a
                            : b;
}

static double go_max(double a, double b) {
  return a != a || b != b   ? NAN
         : a == 0 && b == 0 ? (signbit(a) ? b : a)
         : a > b            ? a
                            : b;
}

static GoComplex go_complex_mul(GoComplex a, GoComplex b) {
  return (GoComplex){a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}

static GoComplex go_complex_div(GoComplex n, GoComplex m) {
  double e, f;
  if (fabs(m.re) >= fabs(m.im)) {
    double ratio = m.im / m.re, denominator = m.re + ratio * m.im;
    e = (n.re + n.im * ratio) / denominator;
    f = (n.im - n.re * ratio) / denominator;
  } else {
    double ratio = m.re / m.im, denominator = m.im + ratio * m.re;
    e = (n.re * ratio + n.im) / denominator;
    f = (n.im * ratio - n.re) / denominator;
  }
  return (GoComplex){e, f};
}

static const char *go_format(const char *format, const char *a, const char *b,
                             const char *c);

static _Noreturn void go_type_failed(const char *format, const GoType *t) {
  go_panic_text(go_format(format, (const char *)t->name.p, "", ""));
}

/* Equality and hashing follow the type's description. */
static bool go_equal(const GoType *t, const void *a, const void *b);

static bool go_comparable(const GoType *t);

static bool go_same_any(GoAny a, GoAny b) {
  if (a.t != b.t) {
    return false;
  }
  if (!a.t) {
    return true;
  }
  if (a.t->kind >= GO_STRUCT && !go_comparable(a.t)) {
    go_type_failed("runtime error: comparing uncomparable type %s%s%s", a.t);
  }
  if (a.t->kind == GO_POINTER) {
    return a.data == b.data;
  }
  return go_equal(a.t, a.data, b.data);
}

static bool go_equal(const GoType *t, const void *a, const void *b) {
  switch (t->kind) {
  case GO_FLOAT32:
    return *(const float *)a == *(const float *)b;
  case GO_FLOAT64:
    return *(const double *)a == *(const double *)b;
  case GO_COMPLEX:
    if (t->size == 8) {
      return ((const float *)a)[0] == ((const float *)b)[0] &&
             ((const float *)a)[1] == ((const float *)b)[1];
    }
    return ((const double *)a)[0] == ((const double *)b)[0] &&
           ((const double *)a)[1] == ((const double *)b)[1];
  case GO_STRING:
    return go_same_text(*(const GoString *)a, *(const GoString *)b);
  case GO_INTERFACE:
    return go_same_any(*(const GoAny *)a, *(const GoAny *)b);
  case GO_STRUCT:
    for (int i = 0; i < t->count; i++) {
      const GoField *f = &t->fields[i];
      if (!go_same_text(f->name, GO_TEXT("_", 1)) &&
          !go_equal(f->type, (const char *)a + f->offset,
                    (const char *)b + f->offset)) {
        return false;
      }
    }
    return true;
  case GO_ARRAY:
    for (int64_t i = 0; i < t->length; i++) {
      if (!go_equal(t->elem, (const char *)a + i * t->elem->size,
                    (const char *)b + i * t->elem->size)) {
        return false;
      }
    }
    return true;
  case GO_SLICE_KIND:
  case GO_MAP:
  case GO_FUNC:
    go_type_failed("runtime error: comparing uncomparable type %s%s%s", t);
  }
  return memcmp(a, b, (size_t)t->size) == 0;
}

static inline uint64_t go_mix(uint64_t h) {
  h ^= h >> 32;
  h *= 0xd6e8feb86659fd93ull;
  h ^= h >> 32;
  return h;
}

static inline uint64_t go_word(const char *p) {
  uint64_t w;
  memcpy(&w, p, 8);
  return w;
}

/* The two halves of the 128-bit product, folded into one word. */
static inline uint64_t go_fold(uint64_t a, uint64_t b) {
  uint64_t al = a & 0xffffffffull, ah = a >> 32, bl = b & 0xffffffffull, bh = b >> 32;
  uint64_t middle = ah * bl + (al * bl >> 32);
  uint64_t low = (middle & 0xffffffffull) + al * bh;
  return (ah * bh + (middle >> 32) + (low >> 32)) ^ a * b;
}

static uint64_t go_hash_text(const char *p, int64_t n) {
  uint64_t a = 0, b = 0, h = (uint64_t)n ^ 0xa0761d6478bd642full;
  if (n >= 16) {
    for (int64_t i = 0; i < n - 16; i += 16) {
      h = go_fold(go_word(p + i) ^ 0xe7037ed1a0b428dbull, go_word(p + i + 8) ^ h);
    }
    a = go_word(p + n - 16);
    b = go_word(p + n - 8);
  } else if (n >= 8) {
    a = go_word(p);
    b = go_word(p + n - 8);
  } else if (n >= 4) {
    uint32_t first, last;
    memcpy(&first, p, 4);
    memcpy(&last, p + n - 4, 4);
    a = first;
    b = last;
  } else if (n > 0) {
    a = (uint64_t)(uint8_t)p[0] << 16 | (uint64_t)(uint8_t)p[n >> 1] << 8 |
        (uint8_t)p[n - 1];
  }
  return go_fold(a ^ 0x8ebc6af09c88c6e3ull, b ^ h);
}

static bool go_comparable(const GoType *t) {
  switch (t->kind) {
  case GO_SLICE_KIND:
  case GO_MAP:
  case GO_FUNC:
    return false;
  case GO_ARRAY:
    return go_comparable(t->elem);
  case GO_STRUCT:
    for (int i = 0; i < t->count; i++) {
      if (!go_comparable(t->fields[i].type)) {
        return false;
      }
    }
  }
  return true;
}

static uint64_t go_hash(const GoType *t, const void *p) {
  uint64_t h = 0;
  switch (t->kind) {
  case GO_STRING: {
    GoString s = *(const GoString *)p;
    return go_hash_text((const char *)s.p, s.n);
  }
  case GO_FLOAT32: {
    double x = *(const float *)p;
    return go_mix(x == 0 ? 0 : go_bits64(x));
  }
  case GO_FLOAT64: {
    double x = *(const double *)p;
    return go_mix(x == 0 ? 0 : go_bits64(x));
  }
  case GO_COMPLEX: {
    bool small = t->size == 8;
    double re = small ? ((const float *)p)[0] : ((const double *)p)[0],
           im = small ? ((const float *)p)[1] : ((const double *)p)[1];
    return go_mix(go_mix(re == 0 ? 0 : go_bits64(re)) ^ (im == 0 ? 0 : go_bits64(im)));
  }
  case GO_INTERFACE: {
    GoAny v = *(const GoAny *)p;
    if (!v.t) {
      return 0;
    }
    if (v.t->kind >= GO_STRUCT && !go_comparable(v.t)) {
      go_type_failed("runtime error: hash of unhashable type %s%s%s", v.t);
    }
    return v.t->kind == GO_POINTER ? go_mix((uint64_t)(uintptr_t)v.data)
                                   : go_hash(v.t, v.data);
  }
  case GO_STRUCT:
    for (int i = 0; i < t->count; i++) {
      const GoField *field = &t->fields[i];
      if (!go_same_text(field->name, GO_TEXT("_", 1))) {
        h = go_mix(h ^ go_hash(field->type, (const char *)p + field->offset));
      }
    }
    return h;
  case GO_ARRAY:
    for (int64_t i = 0; i < t->length; i++) {
      h = go_mix(h ^ go_hash(t->elem, (const char *)p + i * t->elem->size));
    }
    return h;
  case GO_SLICE_KIND:
  case GO_MAP:
  case GO_FUNC:
    go_type_failed("runtime error: hash of unhashable type %s%s%s", t);
  }
  if (t->size == 8) {
    return go_mix(*(const uint64_t *)p);
  }
  if (t->size == 4) {
    return go_mix(*(const uint32_t *)p);
  }
  if (t->size == 2) {
    return go_mix(*(const uint16_t *)p);
  }
  return go_mix(*(const uint8_t *)p);
}

/* Maps keep entries in insertion order beside an open-addressed index. A slot holds the
 * hash of an entry above its number, which counts from one. */
typedef struct GoMap {
  const GoType *key, *elem;
  int64_t plain; /* GO_INT for keys of 8 bytes, GO_STRING, or zero. */
  int64_t live, used, room, value_at, stride;
  uint32_t *hashes; /* Zero marks a deleted entry. */
  char *entries;
  uint64_t *slots;
  uint32_t mask;
} GoMap;

static GoMap *go_map_new(const GoType *key, const GoType *elem, int64_t size) {
  GoMap *m = go_new(sizeof *m);
  m->key = key;
  m->elem = elem;
  m->plain = (key->kind == GO_INT || key->kind == GO_UINT) && key->size == 8 ? GO_INT
             : key->kind == GO_STRING                                        ? GO_STRING
                                                                             : 0;
  m->value_at = (key->size + 7) & ~(int64_t)7;
  m->stride = m->value_at + ((elem->size + 7) & ~(int64_t)7);
  if (size > 8) {
    m->room = -size;
  }
  return m;
}

/* Whether a value of type T never holds a pointer. */
static bool go_pointerless(const GoType *t) {
  switch (t->kind) {
  case GO_BOOL:
  case GO_INT:
  case GO_UINT:
  case GO_FLOAT32:
  case GO_FLOAT64:
  case GO_COMPLEX:
    return true;
  case GO_ARRAY:
    return go_pointerless(t->elem);
  case GO_STRUCT:
    for (int64_t i = 0; i < t->count; i++) {
      if (!go_pointerless(t->fields[i].type)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

static void go_map_rebuild(GoMap *m) {
  int64_t room = m->room < 0 ? -m->room : m->live < 4 ? 8 : m->live * 2;
  uint32_t slots = 16;
  while ((int64_t)slots * 3 < room * 4) {
    slots *= 2;
  }
  char *entries =
      go_take(room * m->stride, go_pointerless(m->key) && go_pointerless(m->elem));
  uint32_t *hashes = go_new_plain(room * 4);
  m->slots = go_new_plain((int64_t)slots * 8);
  m->mask = slots - 1;
  /* Most growing maps have no deleted entries. Move both dense arrays in
   * bulk, and compact only when deletion left gaps. */
  if (m->live && m->live == m->used) {
    memcpy(entries, m->entries, (size_t)(m->live * m->stride));
    memcpy(hashes, m->hashes, (size_t)m->live * sizeof *hashes);
  } else {
    int64_t n = 0;
    for (int64_t i = 0; i < m->used; i++) {
      if (m->hashes[i]) {
        memcpy(entries + n * m->stride, m->entries + i * m->stride, (size_t)m->stride);
        hashes[n++] = m->hashes[i];
      }
    }
  }
  for (int64_t i = 0; i < m->live; i++) {
    uint32_t at = hashes[i] & m->mask;
    while (m->slots[at]) {
      at = (at + 1) & m->mask;
    }
    m->slots[at] = (uint64_t)hashes[i] << 32 | (uint64_t)(i + 1);
  }
  m->entries = entries;
  m->hashes = hashes;
  m->room = room;
  m->used = m->live;
}

/* maps.Clone preserves the dynamic type and copies keys and values by
 * assignment. Reuse the stored hashes, even for non-reflexive keys. */
static GoAny gort_maps_clone(GoAny value) {
  GoMap *src = *(GoMap **)value.data;
  if (!src) {
    return value;
  }
  GoMap *dst = go_map_new(src->key, src->elem, src->live);
  if (src->live) {
    dst->live = src->live;
    dst->used = src->used;
    dst->entries = src->entries;
    dst->hashes = src->hashes;
    go_map_rebuild(dst);
  }
  GoMap **box = go_new(sizeof *box);
  *box = dst;
  return (GoAny){value.t, box};
}

static inline uint32_t go_map_hash(const GoMap *m, const void *key) {
  uint64_t hash;
  if (m->plain == GO_INT) {
    hash = go_mix(*(const uint64_t *)key);
  } else if (m->plain == GO_STRING) {
    GoString s = *(const GoString *)key;
    hash = go_hash_text((const char *)s.p, s.n);
  } else {
    hash = go_hash(m->key, key);
  }
  return (uint32_t)hash | 0x80000000u;
}

/* The slot of KEY, or the empty one that ends its search. */
static uint32_t go_map_at(const GoMap *m, const void *key, uint32_t hash) {
  const uint64_t *slots = m->slots;
  const char *entries = m->entries;
  int64_t stride = m->stride;
  uint32_t mask = m->mask, at = hash & mask;
  if (m->plain == GO_INT) {
    int64_t wanted = *(const int64_t *)key;
    for (uint64_t slot; (slot = slots[at]); at = (at + 1) & mask) {
      if ((uint32_t)(slot >> 32) == hash &&
          *(const int64_t *)(entries + ((int64_t)(uint32_t)slot - 1) * stride) ==
              wanted) {
        break;
      }
    }
    return at;
  }
  for (uint64_t slot; (slot = slots[at]); at = (at + 1) & mask) {
    if ((uint32_t)(slot >> 32) != hash) {
      continue;
    }
    const char *entry = entries + ((int64_t)(uint32_t)slot - 1) * stride;
    if (m->plain ? go_same_text(*(const GoString *)entry, *(const GoString *)key)
                 : go_equal(m->key, entry, key)) {
      break;
    }
  }
  return at;
}

static void *go_map_find(GoMap *m, const void *key) {
  if (!m || !m->live) {
    return 0;
  }
  uint64_t slot = m->slots[go_map_at(m, key, go_map_hash(m, key))];
  return slot ? m->entries + ((int64_t)(uint32_t)slot - 1) * m->stride + m->value_at
              : 0;
}

/* The same for a map with texts or 64-bit integers as keys. The key comes by value, so
 * that it need not be in memory. */
static void *go_map_find_text(GoMap *m, GoString key) {
  if (!m || !m->live) {
    return 0;
  }
  uint32_t hash = (uint32_t)go_hash_text((const char *)key.p, key.n) | 0x80000000u;
  const uint64_t *slots = m->slots;
  uint32_t mask = m->mask, at = hash & mask;
  for (uint64_t slot; (slot = slots[at]); at = (at + 1) & mask) {
    if ((uint32_t)(slot >> 32) == hash) {
      char *entry = m->entries + ((int64_t)(uint32_t)slot - 1) * m->stride;
      if (go_same_text(*(const GoString *)entry, key)) {
        return entry + m->value_at;
      }
    }
  }
  return 0;
}

/* Reserve a fresh entry only after checking that the key is absent. */
static char *go_map_insert(GoMap *m, uint32_t hash, uint32_t at) {
  if (m->used >= m->room) {
    go_map_rebuild(m);
    at = hash & m->mask;
    while (m->slots[at]) {
      at = (at + 1) & m->mask;
    }
  }
  int64_t i = m->used++;
  m->live++;
  m->hashes[i] = hash;
  m->slots[at] = (uint64_t)hash << 32 | (uint64_t)(i + 1);
  return m->entries + i * m->stride;
}

static inline void *go_map_int(GoMap *m, uint64_t key, bool put) {
  if (!m) {
    if (put) {
      go_panic_text("assignment to entry in nil map");
    }
    return 0;
  }
  uint32_t hash = (uint32_t)go_mix(key) | 0x80000000u;
  const uint64_t *slots = m->slots;
  uint32_t mask = m->mask, at = hash & mask;
  if (slots) {
    for (uint64_t slot; (slot = slots[at]); at = (at + 1) & mask) {
      if ((uint32_t)(slot >> 32) == hash) {
        char *entry = m->entries + ((int64_t)(uint32_t)slot - 1) * m->stride;
        if (*(const uint64_t *)entry == key) {
          return entry + m->value_at;
        }
      }
    }
  }
  if (!put) {
    return 0;
  }
  char *entry = go_map_insert(m, hash, at);
  *(uint64_t *)entry = key;
  return entry + m->value_at;
}

static void *go_map_put(GoMap *m, const void *key) {
  if (!m) {
    go_panic_text("assignment to entry in nil map");
  }
  uint32_t hash = go_map_hash(m, key);
  uint32_t at = m->slots ? go_map_at(m, key, hash) : 0;
  if (m->slots && m->slots[at]) {
    int64_t i = (int64_t)(uint32_t)m->slots[at] - 1;
    return m->entries + i * m->stride + m->value_at;
  }
  char *entry = go_map_insert(m, hash, at);
  memcpy(entry, key, (size_t)m->key->size);
  return entry + m->value_at;
}

static void go_map_delete(GoMap *m, const void *key) {
  if (!m || !m->live) {
    return;
  }
  uint64_t *slot = &m->slots[go_map_at(m, key, go_map_hash(m, key))];
  if (!*slot) {
    return;
  }
  /* The slot stays used, so that searches go on behind it, but fits no hash. */
  *slot = (uint32_t)*slot;
  int64_t i = (int64_t)*slot - 1;
  m->hashes[i] = 0;
  memset(m->entries + i * m->stride, 0, (size_t)m->stride);
  m->live--;
}

static void go_map_clear(GoMap *m) {
  if (!m) {
    return;
  }
  m->slots = 0;
  m->hashes = 0;
  m->entries = 0;
  m->live = m->used = m->room = 0;
}

static inline int64_t go_map_len(GoMap *m) {
  return m ? m->live : 0;
}

static inline void *go_map_key(GoMap *m, int64_t i) {
  return m->entries + i * m->stride;
}

static inline void *go_map_value(GoMap *m, int64_t i) {
  return m->entries + i * m->stride + m->value_at;
}

static bool go_map_next(GoMap *m, int64_t *i) {
  while (m && *i < m->used && !m->hashes[*i]) {
    ++*i;
  }
  return m && *i < m->used;
}

/* Interfaces. */
static GoCode go_method(GoCache *cache, const GoType *t, GoString name) {
  if (!t) {
    go_nil();
  }
  for (int i = 0; i < t->method_count; i++) {
    if (go_same_text(t->methods[i].name, name)) {
      cache->t = t;
      return cache->code = t->methods[i].code;
    }
  }
  go_panic_text("missing method");
  return 0;
}

static bool go_implements(const GoType *t, const GoType *wanted) {
  if (!t) {
    return false;
  }
  for (int j = 0; j < wanted->method_count; j++) {
    const GoMethod *m = &wanted->methods[j];
    int i = 0;
    while (i < t->method_count &&
           !(go_same_text(t->methods[i].name, m->name) &&
             go_same_text(t->methods[i].signature, m->signature))) {
      i++;
    }
    if (i == t->method_count) {
      return false;
    }
  }
  return true;
}

static const char *go_format(const char *format, const char *a, const char *b,
                             const char *c) {
  size_t n = strlen(format) + strlen(a) + strlen(b) + strlen(c) + 1;
  char *text = go_new_plain((int64_t)n);
  snprintf(text, n, format, a, b, c);
  return text;
}

static _Noreturn void go_assert_failed(GoAny value, const GoType *from,
                                       const GoType *wanted) {
  const char *want = (const char *)wanted->name.p, *source = (const char *)from->name.p;
  if (!value.t) {
    go_panic_text(go_format("interface conversion: %s is nil, not %s",
                            from->bare.n ? source : "interface", want, ""));
  }
  const char *have = (const char *)value.t->name.p;
  if (go_same_text(value.t->name, wanted->name) && value.t != wanted) {
    const char *message =
        go_same_text(value.t->package, wanted->package)
            ? "interface conversion: %s is %s, not %s (types from different scopes)"
            : "interface conversion: %s is %s, not %s (types from different packages)";
    go_panic_text(go_format(message, source, have, want));
  }
  if (wanted->kind == GO_INTERFACE) {
    for (int j = 0; j < wanted->method_count; j++) {
      GoType one = *wanted;
      one.methods += j;
      one.method_count = 1;
      if (!go_implements(value.t, &one)) {
        go_panic_text(go_format("interface conversion: %s is not %s: missing method %s",
                                have, want, (const char *)one.methods->name.p));
      }
    }
  }
  go_panic_text(
      go_format("interface conversion: %s is %s, not %s", source, have, want));
}

static void go_short_slice(int64_t have, int64_t want) {
  char *text = go_new_plain(128);
  snprintf(text, 128,
           "runtime error: cannot convert slice with length %lld to array or pointer "
           "to array with length %lld",
           (long long)have, (long long)want);
  go_panic_text(text);
}

static void go_check_unsafe(const void *p, int64_t n, int64_t size, bool text) {
  /* The last byte may be exactly SIZE_MAX. Check the extent without
   * wrapping the multiplication or the address addition. */
  if (n < 0 || (size && (uint64_t)n > SIZE_MAX / (uint64_t)size) ||
      (n && size && (uint64_t)n * (uint64_t)size - 1 > SIZE_MAX - (uintptr_t)p)) {
    go_panic_text(text ? "runtime error: unsafe.String: len out of range"
                       : "runtime error: unsafe.Slice: len out of range");
  }
  if (!p && n) {
    go_panic_text(text ? "runtime error: unsafe.String: ptr is nil and len is not zero"
                       : "runtime error: unsafe.Slice: ptr is nil and len is not zero");
  }
}

/* Output. */
static uint8_t go_buffer[8192];
static int go_buffered;

static void go_flush(void) {
  if (go_buffered) {
    fwrite(go_buffer, 1, (size_t)go_buffered, stdout);
  }
  go_buffered = 0;
  fflush(stdout);
}

static void go_write(const uint8_t *p, int64_t n) {
  if (n > (int64_t)sizeof go_buffer - go_buffered) {
    go_flush();
  }
  if (n > (int64_t)sizeof go_buffer) {
    fwrite(p, 1, (size_t)n, stdout);
    return;
  }
  go_copy(go_buffer + go_buffered, p, n);
  go_buffered += (int)n;
}

static void go_trace_text(GoString s) {
  fwrite(s.p, 1, (size_t)s.n, stderr);
}

static void go_trace_float(double x) {
  if (x != x) {
    fputs("NaN", stderr);
    return;
  }
  if (isinf(x)) {
    fputs(x < 0 ? "-Inf" : "+Inf", stderr);
    return;
  }
  char text[40];
  snprintf(text, sizeof text, "%+.6e", x);
  char *e = strchr(text, 'e');
  fprintf(stderr, "%.*s%c%03d", (int)(e - text) + 1, text, e[1], atoi(e + 2));
}

static void go_trace_address(const void *p) {
  fprintf(stderr, "0x%llx", (unsigned long long)(uintptr_t)p);
}

static void go_trace(GoAny v) {
  if (!v.t) {
    fputs("nil", stderr);
    return;
  }
  switch (v.t->kind) {
  case GO_STRING:
    go_trace_text(*(GoString *)v.data);
    return;
  case GO_FLOAT32:
    go_trace_float(*(float *)v.data);
    return;
  case GO_FLOAT64:
    go_trace_float(*(double *)v.data);
    return;
  case GO_COMPLEX:
    fputs("(", stderr);
    go_trace_float(v.t->size == 8 ? ((float *)v.data)[0] : ((double *)v.data)[0]);
    go_trace_float(v.t->size == 8 ? ((float *)v.data)[1] : ((double *)v.data)[1]);
    fputs("i)", stderr);
    return;
  case GO_BOOL:
    fputs(*(bool *)v.data ? "true" : "false", stderr);
    return;
  case GO_INT:
    fprintf(stderr, "%lld",
            (long long)(v.t->size == 8   ? *(int64_t *)v.data
                        : v.t->size == 4 ? *(int32_t *)v.data
                        : v.t->size == 2 ? *(int16_t *)v.data
                                         : *(int8_t *)v.data));
    return;
  case GO_UINT:
    fprintf(stderr, "%llu",
            (unsigned long long)(v.t->size == 8   ? *(uint64_t *)v.data
                                 : v.t->size == 4 ? *(uint32_t *)v.data
                                 : v.t->size == 2 ? *(uint16_t *)v.data
                                                  : *(uint8_t *)v.data));
    return;
  }
  fprintf(stderr, "(%s) %p", (const char *)v.t->name.p, v.data);
}

/* An uncaught panic prints errors and Stringers through their methods. */
static void go_trace_value(GoAny v) {
  static const char *const names[] = {"Error", "String"};
  for (int n = 0; v.t && n < 2; n++) {
    for (int i = 0; i < v.t->method_count; i++) {
      const GoMethod *m = &v.t->methods[i];
      if (m->code && go_same_text(m->name, go_c_text(names[n])) &&
          go_same_text(m->signature, go_c_text("func() string"))) {
        go_trace_text(go_describe(m->code, v.data));
        return;
      }
    }
  }
  go_trace(v);
}

/* Functions that the replaced packages declare without a body. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

static int64_t go_compare_bytes(const void *a, int64_t n, const void *b, int64_t m) {
  return go_compare((GoString){a, n}, (GoString){b, m});
}

#define gort_internal_bytealg_Compare(a, b) go_compare_bytes((a).p, (a).n, (b).p, (b).n)
#define gort_internal_bytealg_CompareString(a, b) ((int64_t)go_compare(a, b))

/* One low bit per matching byte. The addition cannot carry across bytes:
 * stripping the high bits first leaves at most 127 + 127 in each lane. */
static inline uint64_t go_byte_matches(const uint8_t *p, uint64_t repeated) {
  const uint64_t low = UINT64_C(0x7f7f7f7f7f7f7f7f);
  uint64_t x;
  memcpy(&x, p, 8);
  x ^= repeated;
  return ~(((x & low) + low) | x | low) >> 7;
}

static int64_t go_count_byte(const uint8_t *p, int64_t n, uint8_t c) {
  const uint64_t ones = UINT64_C(0x0101010101010101);
  int64_t count = 0, i = 0;
  for (; i + 8 <= n; i += 8) {
    count += (go_byte_matches(p + i, c * ones) * ones) >> 56;
  }
  for (; i < n; i++) {
    count += p[i] == c;
  }
  return count;
}

#define gort_internal_bytealg_Count(b, c) go_count_byte((b).p, (b).n, c)
#define gort_internal_bytealg_CountString(s, c) go_count_byte((s).p, (s).n, c)

static int64_t go_find_byte(const uint8_t *p, int64_t n, uint8_t c) {
#ifdef GO_ON_ZX
  int64_t i = 0;
  for (; i + 8 <= n; i += 8) {
    uint64_t hits = go_byte_matches(p + i, c * UINT64_C(0x0101010101010101));
    if (hits) {
      /* ZX stores the first byte at the low end. Shift the matching
       * position into the high byte using the first set bit. */
      return i + (((hits & -hits) * UINT64_C(0x0001020304050607)) >> 56);
    }
  }
  for (; i < n; i++) {
    if (p[i] == c) {
      return i;
    }
  }
  return -1;
#else
  const uint8_t *at = n ? memchr(p, c, (size_t)n) : 0;
  return at ? at - p : -1;
#endif
}

#define gort_internal_bytealg_IndexByte(b, c) go_find_byte((b).p, (b).n, c)
#define gort_internal_bytealg_IndexByteString(s, c) go_find_byte((s).p, (s).n, c)

static char *go_c_path(GoString s) {
  char *z = go_new_plain(s.n + 1);
  go_copy(z, s.p, s.n);
  return z;
}

static int64_t go_or_error(int64_t n) {
  return n < 0 ? -errno : n;
}

/* Standard output is collected and written before anything else can be seen. */
static int64_t go_write_file(int64_t fd, const uint8_t *p, int64_t n) {
  if (fd == 1) {
    go_write(p, n);
    return n;
  }
  go_flush();
  return go_or_error(write((int)fd, p, (size_t)n));
}

static int64_t go_read_file(int64_t fd, uint8_t *p, int64_t n) {
  go_flush();
  return go_or_error(read((int)fd, p, (size_t)n));
}

#define gort_syscall_getdents(fd, b)                                                   \
  go_or_error(syscall(SYS_getdents64, (int)(fd), (b).p, (size_t)(b).n))
#define gort_syscall_read(fd, b) go_read_file(fd, (b).p, (b).n)
#define gort_syscall_write(fd, b) go_write_file(fd, (b).p, (b).n)
#define gort_syscall_open(path, mode, perm)                                            \
  go_or_error(open(go_c_path(path), (int)(mode) | O_CLOEXEC, (mode_t)(perm)))

static int64_t gort_syscall_closeFile(int64_t fd) {
  go_flush();
  return go_or_error(close((int)fd));
}

static int64_t gort_syscall_syncFile(int64_t fd) {
  go_flush();
  return go_or_error(fsync((int)fd));
}

#define gort_syscall_seek(fd, offset, whence)                                          \
  go_or_error(lseek((int)(fd), offset, (int)(whence)))

static int64_t go_volume_fields(int fd, GoString path, bool by_fd, int64_t *v) {
  struct statfs st;
  int result = by_fd ? fstatfs(fd, &st) : statfs(go_c_path(path), &st);
  if (result < 0) {
    return -errno;
  }
  v[0] = st.f_type;
  v[1] = st.f_bsize;
  v[2] = st.f_blocks;
  v[3] = st.f_bfree;
  v[4] = st.f_bavail;
  v[5] = st.f_files;
  v[6] = st.f_ffree;
  v[7] = st.f_fsid.__val[0];
  v[8] = st.f_fsid.__val[1];
  v[9] = st.f_namelen;
  v[10] = st.f_frsize;
  v[11] = st.f_flags;
  return 0;
}

#define gort_syscall_volumeFields(fd, path, by_fd, out)                                \
  go_volume_fields((int)(fd), path, by_fd, (out).p)
#define gort_syscall_flock(fd, op) go_or_error(flock((int)(fd), (int)(op)))

static int64_t go_stat_fields(int fd, GoString path, int flags, bool by_fd,
                              int64_t *v) {
  struct stat st;
  int result = by_fd ? fstat(fd, &st) : fstatat(fd, go_c_path(path), &st, flags);
  if (result < 0) {
    return -errno;
  }
  v[0] = st.st_dev;
  v[1] = st.st_ino;
  v[2] = st.st_nlink;
  v[3] = st.st_mode;
  v[4] = st.st_uid;
  v[5] = st.st_gid;
  v[6] = st.st_size;
  v[7] = st.st_atim.tv_sec;
  v[8] = st.st_atim.tv_nsec;
  v[9] = st.st_mtim.tv_sec;
  v[10] = st.st_mtim.tv_nsec;
  v[11] = st.st_ctim.tv_sec;
  v[12] = st.st_ctim.tv_nsec;
  return 0;
}

#define gort_syscall_statFields(fd, path, flags, by_fd, out)                           \
  go_stat_fields((int)(fd), path, (int)(flags), by_fd, (out).p)
#define gort_internal_syscall_unix_openAt(fd, path, flags, mode)                       \
  go_or_error(openat((int)(fd), go_c_path(path), (int)(flags), (mode_t)(mode)))
#ifdef GO_ON_ZX
#define gort_syscall_pread(fd, b, off)                                                 \
  go_or_error(pread64((int)(fd), (b).p, (size_t)(b).n, off))
#else
#define gort_syscall_pread(fd, b, off)                                                 \
  go_or_error(pread((int)(fd), (b).p, (size_t)(b).n, off))
#endif
static int64_t gort_syscall_sendfile(int64_t out, int64_t in, int64_t *offset,
                                     int64_t count) {
  /* Linux caps a single transfer at MAX_RW_COUNT. Apply the cap before
   * narrowing the requested length to ZX size_t. */
  if (count < 0) {
    return -EINVAL;
  }
  size_t n = count > 0x7ffff000 ? 0x7ffff000 : (size_t)count;
  return go_or_error(sendfile((int)out, (int)in, offset, n));
}

#ifndef GO_ON_ZX
extern ssize_t splice(int, off_t *, int, off_t *, size_t, unsigned);
#endif
static int64_t gort_syscall_splice(int64_t in, int64_t *from, int64_t out, int64_t *to,
                                   int64_t count, int64_t flags) {
  if (count < 0) {
    return -EINVAL;
  }
  size_t n = count > 0x7ffff000 ? 0x7ffff000 : (size_t)count;
  return go_or_error(splice((int)in, from, (int)out, to, n, (unsigned)flags));
}

#define gort_syscall_accessAt(fd, path, mode, flags)                                   \
  go_or_error(faccessat((int)(fd), go_c_path(path), (int)(mode), (int)(flags)))
#define gort_internal_syscall_unix_readlinkAt(fd, path, b)                             \
  go_or_error(readlinkat((int)(fd), go_c_path(path), (char *)(b).p, (size_t)(b).n))
#define gort_internal_syscall_unix_mkdirAt(fd, path, mode)                             \
  go_or_error(mkdirat((int)(fd), go_c_path(path), (mode_t)(mode)))
#define gort_internal_syscall_unix_chmodAt(fd, path, mode, flags)                      \
  go_or_error(fchmodat((int)(fd), go_c_path(path), (mode_t)(mode), (int)(flags)))
#define gort_syscall_unlinkAt gort_internal_syscall_unix_unlinkAt
#define gort_internal_syscall_unix_unlinkAt(fd, path, flags)                           \
  go_or_error(unlinkat((int)(fd), go_c_path(path), (int)(flags)))
#define gort_internal_syscall_unix_renameAt(from, old, to, path)                       \
  go_or_error(renameat((int)(from), go_c_path(old), (int)(to), go_c_path(path)))
#define gort_internal_syscall_unix_linkAt(from, old, to, path, flags)                  \
  go_or_error(                                                                         \
      linkat((int)(from), go_c_path(old), (int)(to), go_c_path(path), (int)(flags)))
#define gort_internal_syscall_unix_symlinkAt(target, fd, path)                         \
  go_or_error(symlinkat(go_c_path(target), (int)(fd), go_c_path(path)))

#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netpacket/packet.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#ifndef GO_ON_ZX
extern int accept4(int, struct sockaddr *, socklen_t *, int);
#endif
/* The Go source ABI uses 64-bit lengths and explicit padding. ZX pointers
 * and size_t are narrower. Translate the message and iovec headers but keep
 * the original payload buffers, including gather writes and scatter reads. */
#ifndef GO_ON_ZX
#define gort_syscall_transferBatch(send, fd, vec, n, flags)                            \
  go_or_error(syscall((send) ? SYS_sendmmsg : SYS_recvmmsg, (int)(fd), (vec), (n),     \
                      (int)(flags), NULL))
#else
typedef struct {
  void *base;
  uint64_t len;
} GoVector;

typedef struct {
  void *name;
  uint32_t namelen;
  uint8_t pad0[4];
  GoVector *iov;
  uint64_t iovlen;
  void *control;
  uint64_t controllen;
  int32_t flags;
  uint8_t pad1[4];
} GoMessage;

typedef struct {
  GoMessage header;
  uint32_t len;
  uint8_t pad[4];
} GoBatchMessage;

static int64_t go_transfer_batch(bool send, int fd, GoBatchMessage *vec, unsigned n,
                                 int flags) {
  if (n && !vec) {
    return -EFAULT;
  }
  if (n > IOV_MAX) {
    if (!send) {
      return -EINVAL;
    }
    n = IOV_MAX;
  }
  unsigned total = 0;
  for (unsigned i = 0; i < n; i++) {
    GoMessage *h = &vec[i].header;
    if (h->iovlen > IOV_MAX) {
      return -EMSGSIZE;
    }
    if (h->iovlen && !h->iov) {
      return -EFAULT;
    }
    /* Ancillary records have a separate, size_t-dependent wire layout. */
    if (h->controllen) {
      return -ENOTSUP;
    }
    total += (unsigned)h->iovlen;
  }
  struct mmsghdr *messages = calloc(n ? n : 1, sizeof *messages);
  struct iovec *iov = calloc(total ? total : 1, sizeof *iov);
  int result = -ENOMEM;
  if (messages && iov) {
    unsigned at = 0;
    for (unsigned i = 0; i < n; i++) {
      GoMessage *h = &vec[i].header;
      struct msghdr *m = &messages[i].msg_hdr;
      m->msg_name = h->name;
      m->msg_namelen = h->namelen;
      m->msg_iov = iov + at;
      m->msg_iovlen = (size_t)h->iovlen;
      for (unsigned j = 0; j < m->msg_iovlen; j++) {
        if (h->iov[j].len > UINT32_MAX) {
          result = -EMSGSIZE;
          goto done;
        }
        iov[at].iov_base = h->iov[j].base;
        iov[at++].iov_len = (size_t)h->iov[j].len;
      }
    }
    result = go_or_error(send ? sendmmsg(fd, messages, n, flags)
                              : recvmmsg(fd, messages, n, flags, NULL));
    for (int i = 0; i < result; i++) {
      vec[i].len = messages[i].msg_len;
      if (!send) {
        vec[i].header.namelen = messages[i].msg_hdr.msg_namelen;
        vec[i].header.flags = messages[i].msg_hdr.msg_flags;
      }
    }
  }
done:
  free(iov);
  free(messages);
  return result;
}

#define gort_syscall_transferBatch(send, fd, vec, n, flags)                            \
  go_transfer_batch(send, (int)(fd), (GoBatchMessage *)(vec), n, (int)(flags))
#endif

#define gort_syscall_receiveFrom(fd, b, flags, addr, len)                              \
  go_or_error(recvfrom((int)(fd), (b).p, (size_t)(b).n, (int)(flags),                  \
                       (struct sockaddr *)(addr), (socklen_t *)(len)))
#define gort_syscall_sendTo(fd, b, flags, addr, len)                                   \
  go_or_error(sendto((int)(fd), (b).p, (size_t)(b).n, (int)(flags),                    \
                     (const struct sockaddr *)(addr), (socklen_t)(len)))
#define gort_syscall_bindAddress(fd, ptr, len)                                         \
  go_or_error(bind((int)(fd), (const struct sockaddr *)(ptr), (socklen_t)(len)))
#define gort_syscall_connectAddress(fd, ptr, len)                                      \
  go_or_error(connect((int)(fd), (const struct sockaddr *)(ptr), (socklen_t)(len)))
#define gort_syscall_acceptAddress(fd, ptr, len, flags)                                \
  go_or_error(                                                                         \
      accept4((int)(fd), (struct sockaddr *)(ptr), (socklen_t *)(len), (int)(flags)))
#define gort_syscall_peerAddress(fd, ptr, len)                                         \
  go_or_error(getpeername((int)(fd), (struct sockaddr *)(ptr), (socklen_t *)(len)))
#define gort_syscall_localAddress(fd, ptr, len)                                        \
  go_or_error(getsockname((int)(fd), (struct sockaddr *)(ptr), (socklen_t *)(len)))

#define gort_syscall_socket(domain, type, proto)                                       \
  go_or_error(socket((int)(domain), (int)(type), (int)(proto)))
#define gort_syscall_shutdown(fd, how) go_or_error(shutdown((int)(fd), (int)(how)))
#define gort_syscall_listen(fd, backlog) go_or_error(listen((int)(fd), (int)(backlog)))

#ifndef GO_ON_ZX
/* The Linux host declaration is gated by _GNU_SOURCE in unistd.h. */
extern int pipe2(int pair[2], int flags);
#endif

static void gort_internal_syscall_unix_fcntl(int32_t fd, int32_t op, int32_t arg,
                                             int32_t *value, int32_t *error) {
  int n = fcntl(fd, op, arg);
  *error = n < 0 ? errno : 0;
  *value = n;
}

#define gort_syscall_fcntl gort_internal_syscall_unix_fcntl

static int64_t gort_syscall_pipe2(int32_t *first, int32_t *second, int64_t flags) {
  int pair[2];
  if (pipe2(pair, (int)flags) < 0) {
    return -errno;
  }
  *first = pair[0];
  *second = pair[1];
  return 0;
}

static int64_t gort_syscall_socketpair(int64_t domain, int64_t type, int64_t proto,
                                       int32_t *first, int32_t *second) {
  int pair[2];
  if (socketpair((int)domain, (int)type, (int)proto, pair) < 0) {
    return -errno;
  }
  *first = pair[0];
  *second = pair[1];
  return 0;
}

static int64_t gort_syscall_setOption(int64_t fd, int64_t level, int64_t option,
                                      int32_t value) {
  return go_or_error(
      setsockopt((int)fd, (int)level, (int)option, &value, sizeof value));
}

static int64_t gort_syscall_getOption(int64_t fd, int64_t level, int64_t option,
                                      int32_t *value) {
  socklen_t size = sizeof *value;
  return go_or_error(getsockopt((int)fd, (int)level, (int)option, value, &size));
}

/* Pass fixed-width fields, never host pointers or struct padding. Each record
 * holds index, flags, MTU, hardware type, address length, then name and address. */
static int64_t go_interface_links(unsigned index, uint8_t *out, int64_t room) {
  struct ifaddrs *list = NULL;
  if (getifaddrs(&list) < 0) {
    return -errno;
  }
  int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  int64_t used = fd < 0 ? -errno : 0;
  for (struct ifaddrs *item = list; fd >= 0 && item; item = item->ifa_next) {
    /* Linux reports a link with no hardware address as a null ifa_addr.
     * Its index and flags are still part of the interface table. */
    if (item->ifa_addr && item->ifa_addr->sa_family != AF_PACKET) {
      continue;
    }
    struct sockaddr_ll *link = (struct sockaddr_ll *)item->ifa_addr;
    unsigned id = link ? (unsigned)link->sll_ifindex : if_nametoindex(item->ifa_name);
    if (!id) {
      used = -errno;
      break;
    }
    if (index && id != index) {
      continue;
    }
    if ((link && link->sll_halen > sizeof link->sll_addr) ||
        strlen(item->ifa_name) >= IFNAMSIZ) {
      used = -EOVERFLOW;
      break;
    }
    if (used + 40 <= room) {
      struct ifreq request = {0};
      strcpy(request.ifr_name, item->ifa_name);
      if (ioctl(fd, SIOCGIFMTU, &request) < 0) {
        used = -errno;
        break;
      }
      uint8_t *record = out + used;
      memcpy(record, &id, 4);
      memcpy(record + 4, &item->ifa_flags, 4);
      memcpy(record + 8, &request.ifr_mtu, 4);
      if (link) {
        memcpy(record + 12, &link->sll_hatype, 2);
        record[14] = link->sll_halen;
        memcpy(record + 32, link->sll_addr, link->sll_halen);
      }
      record[15] = (uint8_t)strlen(item->ifa_name);
      memcpy(record + 16, request.ifr_name, record[15] + 1);
    }
    used += 40;
  }
  if (fd >= 0) {
    close(fd);
  }
  freeifaddrs(list);
  return used;
}

#define gort_net_interfaceLinks(index, dst)                                            \
  go_interface_links((unsigned)(index), (dst).p, (dst).n)

static int64_t go_interface_addresses(unsigned index, uint8_t *out, int64_t room) {
  struct ifaddrs *list = NULL;
  if (getifaddrs(&list) < 0) {
    return -errno;
  }
  int64_t used = 0;
  for (struct ifaddrs *item = list; item; item = item->ifa_next) {
    struct sockaddr *addr = item->ifa_addr, *mask = item->ifa_netmask;
    if (!addr || (addr->sa_family != AF_INET && addr->sa_family != AF_INET6)) {
      continue;
    }
    if (index && if_nametoindex(item->ifa_name) != index) {
      continue;
    }
    if (!mask || mask->sa_family != addr->sa_family) {
      freeifaddrs(list);
      return -EINVAL;
    }
    int v4 = addr->sa_family == AF_INET;
    size_t width = v4 ? 4 : 16;
    size_t offset = v4 ? offsetof(struct sockaddr_in, sin_addr)
                       : offsetof(struct sockaddr_in6, sin6_addr);
    if (used + 1 + 2 * (int64_t)width <= room) {
      out[used] = (uint8_t)width;
      memcpy(out + used + 1, (uint8_t *)addr + offset, width);
      memcpy(out + used + 1 + width, (uint8_t *)mask + offset, width);
    }
    used += 1 + 2 * width;
  }
  freeifaddrs(list);
  return used;
}

#define gort_net_interfaceAddresses(index, dst)                                        \
  go_interface_addresses((unsigned)(index), (dst).p, (dst).n)

#include <spawn.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#ifndef GO_ON_ZX
extern int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *,
                                                const char *);
#endif

static char **go_spawn_words(GoString *src, int64_t n) {
  char **words = go_new((n + 1) * (int64_t)sizeof *words);
  for (int64_t i = 0; i < n; i++) {
    words[i] = go_c_path(src[i]);
  }
  return words;
}

static int64_t go_spawn(GoString path, GoString *argv, int64_t argc, GoString dir,
                        GoString *env, int64_t envc, uint64_t *files, int64_t count) {
  go_flush();
  posix_spawn_file_actions_t actions;
  int error = posix_spawn_file_actions_init(&actions);
  if (error) {
    return -error;
  }
  if (dir.n) {
    error = posix_spawn_file_actions_addchdir_np(&actions, go_c_path(dir));
  }
  /* Stage descriptors above all destinations so a swap or a shared source
   * survives earlier file actions. The staging copies close on exec. */
  int limit = count > 3 ? (int)count : 3;
  int *copies = go_new_plain(count * (int64_t)sizeof *copies);
  int used = 0;
  for (int i = 0; !error && i < limit; i++) {
    if (i >= count || files[i] == UINT64_MAX) {
      error = posix_spawn_file_actions_addclose(&actions, i);
    } else if (files[i] > INT32_MAX) {
      error = EBADF;
    } else {
      int tmp = fcntl((int)files[i], F_DUPFD_CLOEXEC, limit);
      if (tmp < 0) {
        error = errno;
        break;
      }
      copies[used++] = tmp;
      error = posix_spawn_file_actions_adddup2(&actions, tmp, i);
    }
  }
  pid_t pid = 0;
  if (!error) {
    char **args = go_spawn_words(argv, argc);
    char **vars = go_spawn_words(env, envc);
    error = posix_spawn(&pid, go_c_path(path), &actions, NULL, args, vars);
  }
  while (used) {
    close(copies[--used]);
  }
  posix_spawn_file_actions_destroy(&actions);
  return error ? -error : pid;
}

#define gort_syscall_spawn(path, argv, dir, env, files)                                \
  go_spawn(path, (argv).p, (argv).n, dir, (env).p, (env).n, (files).p, (files).n)

static int64_t gort_syscall_waitChild(int64_t pid, int32_t *status, int64_t options,
                                      int64_t *out) {
  struct rusage u;
  int word;
  pid_t result = wait4((pid_t)pid, &word, (int)options, out ? &u : NULL);
  if (result < 0) {
    return -errno;
  }
  if (result > 0) {
    *status = word;
    if (out) {
      int64_t fields[] = {u.ru_utime.tv_sec,  u.ru_utime.tv_usec, u.ru_stime.tv_sec,
                          u.ru_stime.tv_usec, u.ru_maxrss,        u.ru_ixrss,
                          u.ru_idrss,         u.ru_isrss,         u.ru_minflt,
                          u.ru_majflt,        u.ru_nswap,         u.ru_inblock,
                          u.ru_oublock,       u.ru_msgsnd,        u.ru_msgrcv,
                          u.ru_nsignals,      u.ru_nvcsw,         u.ru_nivcsw};
      memcpy(out, fields, sizeof fields);
    }
  }
  return result;
}

#define gort_syscall_kill(pid, sig) go_or_error(kill((pid_t)(pid), (int)(sig)))
#define gort_syscall_Getpid() ((int64_t)getpid())
#define gort_syscall_Getppid() ((int64_t)getppid())

static int64_t go_cwd(char *buf, size_t size) {
  if (!getcwd(buf, size)) {
    return -errno;
  }
  return (int64_t)strlen(buf) + 1;
}

#define gort_syscall_chdir(path) go_or_error(chdir(go_c_path(path)))
#define gort_syscall_cwd(b) go_cwd((char *)(b).p, (size_t)(b).n)

/* Linux Utsname contains six consecutive 65-byte character arrays. */
#define gort_syscall_uname(buf) go_or_error(uname((struct utsname *)(buf)))
#define gort_os_hostname(b) go_or_error(gethostname((char *)(b).p, (size_t)(b).n))

static void gort_os_exit(int64_t code) {
  go_flush();
  exit((int)code);
}

static GoString *go_kept_text(const char *s) {
  if (!s) {
    return 0;
  }
  GoString *kept = go_new(sizeof *kept);
  *kept = go_c_text(s);
  return kept;
}

static GoString *gort_os_argument(int64_t i) {
  return go_kept_text(i < go_argc ? go_argv[i] : 0);
}

/* C environment pointers can be invalidated by the next change. */
static GoString *go_env_copy(const char *text) {
  if (!text) {
    return 0;
  }
  int64_t n = (int64_t)strlen(text);
  uint8_t *data = go_new_plain(n);
  go_copy(data, text, n);
  GoString *result = go_new(sizeof *result);
  *result = GO_TEXT(data, n);
  return result;
}

static GoString *gort_syscall_environment(GoString name) {
  return go_env_copy(getenv(go_c_path(name)));
}

#ifdef GO_DEFAULT_ROOT
static GoString gort_runtime_GOROOT(void) {
  GoString *root = go_env_copy(getenv("GOROOT"));
  return root && root->n ? *root : GO_DEFAULT_ROOT;
}
#endif

#ifndef GO_ON_ZX
extern char **environ;
#endif
static GoString *gort_syscall_entry(int64_t i) {
  char **entries = environ;
  return entries ? go_env_copy(entries[i]) : 0;
}

static int64_t gort_syscall_setenv(GoString key, GoString value) {
  char *name = go_c_path(key);
  return go_or_error(setenv(name, go_c_path(value), 1));
}

static int64_t gort_syscall_unsetenv(GoString key) {
  return go_or_error(unsetenv(go_c_path(key)));
}

static void gort_syscall_Clearenv(void) {
  clearenv();
}

static int64_t gort_syscall_Getpagesize(void) {
  return getpagesize();
}

/* Time. */
static int64_t go_clock(clockid_t id) {
  struct timespec t;
  clock_gettime(id, &t);
  return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static int64_t gort_time_runtimeNano(void) {
  return go_clock(CLOCK_MONOTONIC);
}

static void gort_time_now(int64_t *sec, int32_t *nsec, int64_t *mono) {
  int64_t t = go_clock(CLOCK_REALTIME);
  *sec = t / 1000000000;
  *nsec = (int32_t)(t % 1000000000);
  *mono = gort_time_runtimeNano();
}

#define gort_crypto_internal_fips140deps_time_monoTime gort_time_runtimeNano
#define gort_time_runtimeNow gort_time_now
#define gort_time_runtimeIsBubbled() false

static uint64_t gort_runtime_heap(int64_t which) {
  int64_t numbers[] = {go_live + go_allocated, go_total, go_reserved * GO_PAGE,
                       go_live + go_heap_limit, go_collections};
  return (uint64_t)numbers[which];
}

static int64_t gort_runtime_debug_SetGCPercent(int64_t percent) {
  int64_t old = go_heap_percent;
  go_heap_percent = percent < 0 ? -1 : percent > 100000 ? 100000 : (int)percent;
  if (percent < 0) {
    go_heap_limit = INT64_MAX;
  } else if (go_heap_limit == INT64_MAX) {
    go_heap_limit = go_live;
  }
  return old;
}

/* Reflection. */
#define gort_internal_reflectlite_describe(v) ((void *)(v).t)
#define gort_internal_reflectlite_dataOf(v) ((v).data)

static GoAny gort_internal_reflectlite_join(void *t, void *p) {
  return (GoAny){t, p};
}

#define gort_internal_reflectlite_allocate(n) go_new(n)
#define gort_internal_reflectlite_move(to, from, n) go_move(to, from, n)
#define gort_internal_reflectlite_equal(t, a, b) go_equal(t, a, b)
#define gort_internal_reflectlite_implements(t, u) go_implements(t, u)
#define gort_internal_reflectlite_grow(s, more, size)                                  \
  (*(GoSlice *)(s) = go_grown(*(GoSlice *)(s), more, size, false))
#define gort_internal_reflectlite_mapNew(k, e, n) ((void *)go_map_new(k, e, n))
#define gort_internal_reflectlite_mapLen(m) go_map_len(m)
#define gort_internal_reflectlite_mapFind(m, k) go_map_find(m, k)
#define gort_internal_reflectlite_mapPut(m, k) go_map_put(m, k)
#define gort_internal_reflectlite_mapClear(m) go_map_clear(m)
#define gort_internal_reflectlite_mapDelete(m, k) go_map_delete(m, k)

static int64_t gort_internal_reflectlite_mapNext(void *m, int64_t i) {
  return go_map_next(m, &i) ? i : -1;
}

#define gort_internal_reflectlite_mapKey(m, i) go_map_key(m, i)
#define gort_internal_reflectlite_mapValue(m, i) go_map_value(m, i)

/* Goroutines share one thread and change over only where they wait. The
 * scheduler runs outside every goroutine and resumes them in turn. */
#ifdef GO_ON_ZX
#define go_sha256_blocks __c_sha256_blocks
#else
#include <sys/mman.h>
#include <ucontext.h>
#define go_sha256_blocks                                                               \
  zx_sha256_blocks /* zx/sha256.h, which the host build includes. */
#endif

/* The state is the first field of the digest. */
#define gort_crypto_internal_fips140_sha256_block(digest, bytes)                       \
  go_sha256_blocks(digest, (bytes).p, (size_t)((bytes).n / 64))

/* A waiting goroutine owns one record for each channel it waits on. */
typedef struct GoWait {
  struct GoWait *next, *previous;
  struct GoRoutine *g;
  void *data;
  struct GoSelect *select;
  int index;
} GoWait;

typedef struct GoSelect {
  bool finished, ok;
  int chosen;
} GoSelect;

typedef struct GoRoutine {
  struct GoRoutine *next; /* In the run queue or in a wait list. */
  /* For a wait on one channel with small elements. */
  GoWait wait;
  GoSelect select;
  uint64_t item[4];
  GoFunc *start;
  GoFrame *frame, *called;
  const void *key; /* What a parked goroutine waits for. */
  bool done;
#ifdef GO_HAS_EXIT
  jmp_buf *exit;
  bool exited;
#endif
#ifdef GO_ON_ZX
  int32_t slot;
  uint32_t fiber; /* Its number, once it runs on a host with numbers. */
#else
  ucontext_t context;
  void *stack;
  size_t stack_size;
#endif
} GoRoutine;

static GoRoutine *go_current, *go_first, *go_last;
static GoRoutine *go_parked[256];
static int64_t go_alive;

static void go_ready(GoRoutine *g) {
  g->next = 0;
  if (go_last) {
    go_last->next = g;
  } else {
    go_first = g;
  }
  go_last = g;
}

#ifdef GO_HAS_EXIT
static _Noreturn void gort_runtime_Goexit(void) {
  /* Exit abandons all active panics. A new panic may still be recovered
   * by a remaining defer. Continue exiting there instead of returning to
   * a function whose execution Goexit has already terminated. */
  jmp_buf resume;
  go_called = 0;
  for (GoFrame *f = go_frame; f; f = f->outer) {
    f->panicking = false;
    f->jump = &resume;
  }
  if (_setjmp(resume) != 0) {
    go_frame->panicking = false;
  }
  while (go_frame) {
    go_run_deferred(go_frame);
  }
  _longjmp(*go_current->exit, 1);
}
#endif

static void go_body(GoRoutine *g) {
#ifdef GO_HAS_EXIT
  jmp_buf end;
  g->exit = &end;
  if (_setjmp(end) != 0) {
    g->exit = 0;
    g->exited = true;
    g->done = true;
    return;
  }
#endif
  go_call_plain(g->start->code, g->start);
#ifdef GO_HAS_EXIT
  g->exit = 0;
#endif
  g->done = true;
}

#ifdef GO_ON_ZX
static zx_value go_fibers;
static int32_t *go_spare_slots;
static int32_t go_slots, go_spare_count, go_spare_room;

static zx_value go_entry(zx_value input) {
  (void)input;
  go_current->fiber = __c_fiber();
  go_body(go_current);
  return zxv_undefined();
}

static void go_yield_value(void) {
  zxv_fiber_yield(zxv_undefined());
}

static void go_yield(void) {
  if (go_current->fiber) {
    __c_fiber_yield();
  } else {
    go_yield_value();
  }
}

static void go_begin(GoRoutine *g) {
  if (!go_slots) {
    go_fibers = zxv_array();
  }
  g->slot = go_spare_count ? go_spare_slots[--go_spare_count] : go_slots++;
  zxv_set(go_fibers, zxv_number((double)g->slot),
          zxv_fiber_new(zxv_callback(go_entry)));
}

/* Lets go of the fiber of a goroutine that has ended. */
static void go_end(GoRoutine *g) {
  if (go_spare_count == go_spare_room) {
    int32_t room = go_spare_room ? go_spare_room * 2 : 16;
    int32_t *slots = go_new_plain(room * (int64_t)sizeof *slots);
    go_copy(slots, go_spare_slots, go_spare_count * (int64_t)sizeof *slots);
    go_spare_slots = slots;
    go_spare_room = room;
  }
  go_spare_slots[go_spare_count++] = g->slot;
  zxv_set(go_fibers, zxv_number((double)g->slot), zxv_undefined());
}

static void go_resume_value(GoRoutine *g) {
  zx_value key = zxv_number((double)g->slot);
  zx_value pair = zxv_fiber_resume(zxv_get(go_fibers, key), zxv_undefined());
  if ((int)zxv_as_number(zxv_get(pair, zxv_number(0))) == 2) {
    zxv_throw(zxv_get(pair, zxv_number(1)));
  }
  if (g->done) {
    go_end(g);
  }
}

static void go_resume(GoRoutine *g) {
  if (!g->fiber) {
    go_resume_value(g);
  } else if (!__c_fiber_resume(g->fiber)) {
    go_end(g);
  }
}
#else
static ucontext_t go_root;

/* Reserve address space lazily. Deep calls must fit even before the host C
 * compiler has optimized their frames. Pages are committed on first use. */
enum { GO_WORKER_STACK = 8 << 20 };

static void *go_free_stack;

static void go_entry(void) {
  go_body(go_current);
  swapcontext(&go_current->context, &go_root);
}

static void go_yield(void) {
  swapcontext(&go_current->context, &go_root);
}

static void go_begin(GoRoutine *g) {
  g->stack_size = go_alive ? GO_WORKER_STACK : 1u << 28;
  if (go_alive && go_free_stack) {
    g->stack = go_free_stack;
    go_free_stack = *(void **)go_free_stack;
  } else {
    g->stack = mmap(0, g->stack_size, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (g->stack == MAP_FAILED) {
      go_fatal("out of memory for a goroutine stack");
    }
  }
  getcontext(&g->context);
  g->context.uc_stack.ss_sp = g->stack;
  g->context.uc_stack.ss_size = g->stack_size;
  g->context.uc_link = 0;
  makecontext(&g->context, go_entry, 0);
}

static void go_resume(GoRoutine *g) {
  swapcontext(&go_root, &g->context);
  if (g->done && g->stack_size == GO_WORKER_STACK) {
    *(void **)g->stack = go_free_stack;
    go_free_stack = g->stack;
  }
}
#endif

static void go_start(GoFunc *f) {
  GO_CHECK(f);
  GoRoutine *g = go_new(sizeof *g);
  g->start = f;
  go_begin(g);
  go_alive++;
  go_ready(g);
}

/* Timers form a heap ordered by time. The first two fields are the ones that
 * package time declares for its Timer. */
typedef struct GoTimer {
  GoChan *c;
  bool set;
  int64_t when, period, at; /* AT is the place in the heap, from one. */
  GoFunc *f;
  GoAny arg;
} GoTimer;

static GoTimer **go_timers;
static int64_t go_timer_count, go_timer_room;

static void go_timer_place(GoTimer *t, int64_t i) {
  while (i > 1 && go_timers[i / 2]->when > t->when) {
    go_timers[i] = go_timers[i / 2];
    go_timers[i]->at = i;
    i /= 2;
  }
  for (;;) {
    int64_t child = i * 2;
    if (child > go_timer_count) {
      break;
    }
    if (child < go_timer_count && go_timers[child + 1]->when < go_timers[child]->when) {
      child++;
    }
    if (go_timers[child]->when >= t->when) {
      break;
    }
    go_timers[i] = go_timers[child];
    go_timers[i]->at = i;
    i = child;
  }
  go_timers[i] = t;
  t->at = i;
}

static void go_timer_add(GoTimer *t) {
  if (go_timer_count + 1 >= go_timer_room) {
    int64_t room = go_timer_room ? go_timer_room * 2 : 64;
    GoTimer **grown = go_new(room * (int64_t)sizeof *grown);
    go_copy(grown, go_timers, go_timer_room * (int64_t)sizeof *grown);
    go_timers = grown;
    go_timer_room = room;
  }
  go_timer_place(t, ++go_timer_count);
}

static bool go_timer_remove(GoTimer *t) {
  int64_t i = t->at;
  if (!i) {
    return false;
  }
  t->at = 0;
  GoTimer *last = go_timers[go_timer_count--];
  if (last != t) {
    go_timer_place(last, i);
  }
  return true;
}

static void go_run_timers(int64_t now) {
  while (go_timer_count && go_timers[1]->when <= now) {
    GoTimer *t = go_timers[1];
    int64_t late = now - t->when;
    go_timer_remove(t);
    if (t->period > 0) {
      t->when += t->period * (1 + late / t->period);
      go_timer_add(t);
    }
    go_fire(t->f->code, t->f, t->arg, 0, late);
  }
}

static int64_t gort_time_runtimeNano(void);

/* Signal handlers can interrupt any part of the host C runtime. Only set
 * coalescing flags here. The scheduler wakes the Go signal loop itself. */
static volatile sig_atomic_t go_signals[65], go_signal_event;
static struct sigaction go_saved_action[65];
static bool go_signal_saved[65], go_signal_enabled[65];
static int go_signal_count;
static bool go_signal_waiting, go_signal_delivering;
static void go_wake(const void *key, bool all);

static void go_catch_signal(int n) {
  if (n > 0 && n <= 64) {
    go_signals[n] = 1;
    go_signal_event = 1;
  }
}

#ifndef GO_ON_ZX
static void go_host_signal(int n, siginfo_t *info, void *context) {
  (void)context;
  /* A synchronous hardware fault cannot resume at the same instruction.
   * Only asynchronous deliveries belong in the notification queue. */
  if (info->si_code > 0 &&
      (n == SIGSEGV || n == SIGBUS || n == SIGFPE || n == SIGILL || n == SIGTRAP)) {
    signal(n, SIG_DFL);
    raise(n);
    return;
  }
  go_catch_signal(n);
}
#endif

static void go_set_signal(uint32_t n, bool enable) {
  if (!n || n > 64 || n == SIGKILL || n == SIGSTOP) {
    return;
  }
  struct sigaction action = {0};
  sigemptyset(&action.sa_mask);
  action.sa_flags = SA_RESTART;
  if (enable) {
#ifdef GO_ON_ZX
    action.sa_handler = go_catch_signal;
#else
    action.sa_flags |= SA_SIGINFO;
    action.sa_sigaction = go_host_signal;
#endif
  } else {
    action.sa_handler = SIG_IGN;
  }
  if (sigaction((int)n, &action, go_signal_saved[n] ? NULL : &go_saved_action[n]) ==
      0) {
    go_signal_saved[n] = true;
    go_signal_count += (int)enable - (int)go_signal_enabled[n];
    go_signal_enabled[n] = enable;
    if (!enable) {
      go_signals[n] = 0;
    }
  }
}

#define gort_os_signal_signal_enable(n) go_set_signal(n, true)
#define gort_os_signal_signal_ignore(n) go_set_signal(n, false)

static void gort_os_signal_signal_disable(uint32_t n) {
  if (n <= 64 && go_signal_saved[n] && !sigaction((int)n, &go_saved_action[n], NULL)) {
    go_signal_count -= go_signal_enabled[n];
    go_signal_enabled[n] = go_signal_saved[n] = false;
  }
}

static bool gort_os_signal_signal_ignored(uint32_t n) {
  struct sigaction action;
  return n && n <= 64 && !sigaction((int)n, NULL, &action) &&
         action.sa_handler == SIG_IGN;
}

#include "netpoll.h"

static void go_schedule(GoFunc *start) {
  go_start(start);
  GoRoutine *first = go_first;
  for (int turn = 0;; turn++) {
    if (go_timer_count && (!go_first || turn % 64 == 0)) {
      go_run_timers(gort_time_runtimeNano());
    }
    if (go_signal_waiting && go_signal_event) {
      go_signal_waiting = false;
      go_wake(&go_signal_waiting, false);
    }
    if (go_poll_waiters && go_first && turn % 64 == 0) {
      go_poll_run(0);
    }
    GoRoutine *g = go_first;
    if (!g) {
      bool wait = go_poll_waiters != NULL;
#ifndef GO_ON_ZX
      wait = wait || (go_signal_waiting && go_signal_count);
#endif
      if (wait) {
        go_flush();
        int64_t ns = go_timer_count ? go_timers[1]->when - gort_time_runtimeNano() : -1;
        if (!go_timer_count || ns > 0) {
          go_poll_run(ns);
        }
        continue;
      }
      if (!go_timer_count) {
        go_fatal("all goroutines are asleep - deadlock!");
      }
      int64_t left = go_timers[1]->when - gort_time_runtimeNano();
      go_flush();
      if (left > 0) {
        nanosleep(&(struct timespec){left / 1000000000, left % 1000000000}, 0);
      }
      continue;
    }
    go_first = g->next;
    if (!go_first) {
      go_last = 0;
    }
    go_current = g;
    go_frame = g->frame;
    go_called = g->called;
    go_resume(g);
    g->frame = go_frame;
    g->called = go_called;
    if (g->done) {
      go_alive--;
      if (g == first) {
#ifdef GO_HAS_EXIT
        if (g->exited) {
          first = 0;
          if (!go_alive) {
            go_fatal("no goroutines (main called runtime.Goexit) - deadlock!");
          }
          continue;
        }
#endif
        return;
      }
    }
  }
}

static uint32_t go_key_at(const void *key) {
  return (uint32_t)go_mix((uint64_t)(uintptr_t)key) & 255;
}

/* Wait until another goroutine wakes KEY. */
static void go_park(const void *key) {
  GoRoutine *g = go_current;
  g->key = key;
  GoRoutine **at = &go_parked[go_key_at(key)];
  while (*at) {
    at = &(*at)->next;
  }
  g->next = 0;
  *at = g;
  go_yield();
}

static void go_wake(const void *key, bool all) {
  GoRoutine **at = &go_parked[go_key_at(key)];
  while (*at) {
    GoRoutine *g = *at;
    if (g->key != key) {
      at = &g->next;
      continue;
    }
    *at = g->next;
    go_ready(g);
    if (!all) {
      return;
    }
  }
}

static void gort_runtime_Gosched(void) {
  go_ready(go_current);
  go_yield();
}

/* A goroutine requesting consecutive explicit collections must allow other
 * runnable goroutines to make progress between them. Automatic allocation
 * collections cannot switch stacks in the middle of a runtime operation. */
static void gort_runtime_GC(void) {
  go_collect();
  gort_runtime_Gosched();
}

static uint32_t gort_os_signal_signal_recv(void) {
  go_signal_delivering = false;
  for (;;) {
    go_signal_event = 0;
    for (uint32_t n = 1; n <= 64; n++) {
      if (go_signals[n]) {
        go_signals[n] = 0;
        go_signal_delivering = true;
        return n;
      }
    }
    go_signal_waiting = true;
    go_park(&go_signal_waiting);
  }
}

static void gort_os_signal_signalWaitUntilIdle(void) {
  while (go_signal_event || go_signal_delivering) {
    gort_runtime_Gosched();
  }
}

/* Descriptor locks in internal/poll use counted semaphores. Goroutines
 * share a thread, so checking the count and parking cannot race a release. */
static void gort_internal_poll_runtime_Semacquire(uint32_t *sema) {
  while (!*sema) {
    go_park(sema);
  }
  --*sema;
}

static void gort_internal_poll_runtime_Semrelease(uint32_t *sema) {
  ++*sema;
  go_wake(sema, false);
}

#define gort_runtime_NumGoroutine() go_alive
#define gort_sync_park(key) go_park(key)
#define gort_sync_wake(key, all) go_wake(key, all)

/* Channels. */
typedef struct {
  GoWait *first, *last;
} GoQueue;

struct GoChan {
  int64_t size, room, count, head;
  char *items;
  bool closed;
  GoQueue senders, receivers;
};

typedef struct {
  GoChan *c;
  void *data;
  bool send;
} GoCase;

static GoChan *go_chan_new(int64_t size, int64_t room) {
  if (room < 0 || (size && room > 2147483647 / size)) {
    go_panic_text("makechan: size out of range");
  }
  GoChan *c = go_new(sizeof *c);
  c->size = size;
  c->room = room;
  c->items = go_new(size * room);
  return c;
}

static void go_queue_add(GoQueue *q, GoWait *w) {
  w->next = 0;
  w->previous = q->last;
  if (q->last) {
    q->last->next = w;
  } else {
    q->first = w;
  }
  q->last = w;
}

static void go_queue_drop(GoQueue *q, GoWait *w) {
  if (!w->previous && q->first != w) {
    return;
  }
  if (w->previous) {
    w->previous->next = w->next;
  } else {
    q->first = w->next;
  }
  if (w->next) {
    w->next->previous = w->previous;
  } else {
    q->last = w->previous;
  }
  w->next = w->previous = 0;
}

static GoWait *go_queue_take(GoQueue *q) {
  while (q->first) {
    GoWait *w = q->first;
    go_queue_drop(q, w);
    if (!w->select->finished) {
      return w;
    }
  }
  return 0;
}

static void go_finish(GoWait *w, bool ok) {
  w->select->finished = true;
  w->select->ok = ok;
  w->select->chosen = w->index;
  go_ready(w->g);
}

static bool go_try_send(GoChan *c, const void *data) {
  if (c->closed) {
    go_panic_text("send on closed channel");
  }
  GoWait *w = go_queue_take(&c->receivers);
  if (w) {
    if (w->data) {
      go_copy(w->data, data, c->size);
    }
    go_finish(w, true);
    return true;
  }
  if (c->count == c->room) {
    return false;
  }
  int64_t at = c->head + c->count++;
  if (at >= c->room) {
    at -= c->room;
  }
  go_copy(c->items + at * c->size, data, c->size);
  return true;
}

static bool go_try_receive(GoChan *c, void *data, bool *ok) {
  *ok = true;
  if (c->count) {
    char *item = c->items + c->head * c->size;
    if (data) {
      go_copy(data, item, c->size);
    }
    go_zero(item, c->size);
    if (++c->head == c->room) {
      c->head = 0;
    }
    c->count--;
    GoWait *w = go_queue_take(&c->senders);
    if (w) {
      int64_t at = c->head + c->count++;
      if (at >= c->room) {
        at -= c->room;
      }
      go_copy(c->items + at * c->size, w->data, c->size);
      go_finish(w, true);
    }
    return true;
  }
  GoWait *w = go_queue_take(&c->senders);
  if (w) {
    if (data) {
      go_copy(data, w->data, c->size);
    }
    go_finish(w, true);
    return true;
  }
  if (!c->closed) {
    return false;
  }
  if (data) {
    go_zero(data, c->size);
  }
  *ok = false;
  return true;
}

static uint32_t go_select_seed = 1;

/* Run one ready case, or wait for one. Without a ready case, a select that has
 * a default returns -1. */
static int go_select(GoCase *cases, int count, bool wait, bool *ok) {
  go_select_seed = go_select_seed * 1664525u + 1013904223u;
  int start = count ? (int)((go_select_seed >> 8) % (uint32_t)count) : 0;
  for (int n = 0; n < count; n++) {
    int i = start + n < count ? start + n : start + n - count;
    GoCase *k = &cases[i];
    if (k->c &&
        (k->send ? go_try_send(k->c, k->data) : go_try_receive(k->c, k->data, ok))) {
      return i;
    }
  }
  if (!wait) {
    return -1;
  }
  GoSelect *s = go_new(sizeof *s);
  GoWait *waits = go_new(count * (int64_t)sizeof *waits);
  for (int i = 0; i < count; i++) {
    GoCase *k = &cases[i];
    if (!k->c) {
      continue;
    }
    waits[i].g = go_current;
    waits[i].select = s;
    waits[i].index = i;
    /* Another goroutine reaches this data, so it cannot stay on the stack. */
    waits[i].data = go_new(k->c->size);
    if (k->send) {
      go_copy(waits[i].data, k->data, k->c->size);
    }
    go_queue_add(k->send ? &k->c->senders : &k->c->receivers, &waits[i]);
  }
  go_yield();
  for (int i = 0; i < count; i++) {
    if (cases[i].c) {
      go_queue_drop(cases[i].send ? &cases[i].c->senders : &cases[i].c->receivers,
                    &waits[i]);
    }
  }
  GoCase *k = &cases[s->chosen];
  *ok = s->ok;
  if (k->send && !s->ok) {
    go_panic_text("send on closed channel");
  }
  if (!k->send && k->data) {
    go_copy(k->data, waits[s->chosen].data, k->c->size);
  }
  return s->chosen;
}

/* Wait on one channel. Whoever finishes the wait has taken it out of the queue. */
static bool go_wait_one(GoChan *c, void *data, bool send) {
  GoRoutine *g = go_current;
  GoWait *w = &g->wait;
  w->g = g;
  w->select = &g->select;
  w->select->finished = false;
  w->data = c->size > (int64_t)sizeof g->item ? go_new(c->size) : g->item;
  if (send) {
    go_copy(w->data, data, c->size);
  }
  go_queue_add(send ? &c->senders : &c->receivers, w);
  go_yield();
  if (!send && data) {
    go_copy(data, w->data, c->size);
  }
  return w->select->ok;
}

static void go_send(GoChan *c, void *data) {
  if (c && go_try_send(c, data)) {
    return;
  }
  if (!c) {
    go_select(0, 0, true, 0);
  } else if (!go_wait_one(c, data, true)) {
    go_panic_text("send on closed channel");
  }
}

static bool go_receive(GoChan *c, void *data) {
  bool ok;
  if (!c) {
    go_select(0, 0, true, 0);
  }
  return go_try_receive(c, data, &ok) ? ok : go_wait_one(c, data, false);
}

static void go_close(GoChan *c) {
  if (!c) {
    go_panic_text("close of nil channel");
  }
  if (c->closed) {
    go_panic_text("close of closed channel");
  }
  c->closed = true;
  for (GoWait *w; (w = go_queue_take(&c->receivers));) {
    go_zero(w->data, c->size);
    go_finish(w, false);
  }
  for (GoWait *w; (w = go_queue_take(&c->senders));) {
    go_finish(w, false);
  }
}

static inline int64_t go_chan_len(GoChan *c) {
  return c ? c->count : 0;
}

static inline int64_t go_chan_cap(GoChan *c) {
  return c ? c->room : 0;
}

static void go_wake_sleeper(void *env, GoAny arg, uint64_t a, int64_t b) {
  (void)env, (void)a, (void)b;
  go_ready(arg.data);
}

static void gort_time_Sleep(int64_t n) {
  static GoFunc wake = {K_go_wake_sleeper};
  if (n <= 0) {
    gort_runtime_Gosched();
    return;
  }
  GoTimer *t = go_new(sizeof *t);
  t->when = gort_time_runtimeNano() + n;
  t->f = &wake;
  t->arg.data = go_current;
  go_timer_add(t);
  go_yield();
}

static void go_drain_timer(GoTimer *t) {
  bool ok;
  if (t->c && t->c->count) {
    go_try_receive(t->c, 0, &ok);
  }
}

static void *gort_time_newTimer(int64_t when, int64_t period, GoFunc *f, GoAny arg,
                                void *c) {
  GoTimer *t = go_new(sizeof *t);
  t->set = true;
  t->when = when;
  t->period = period;
  t->f = f;
  t->arg = arg;
  t->c = c;
  go_timer_add(t);
  return t;
}

static bool gort_time_stopTimer(void *p) {
  GoTimer *t = p;
  bool pending = t->c && t->c->count;
  go_drain_timer(t);
  return go_timer_remove(t) || pending;
}

static bool gort_time_resetTimer(void *p, int64_t when, int64_t period) {
  GoTimer *t = p;
  bool active = gort_time_stopTimer(t);
  t->when = when;
  t->period = period;
  go_timer_add(t);
  return active;
}

/* Random numbers. */
#include <sys/random.h>

static uint64_t go_random(void) {
  static uint64_t state;
  if (!state && getrandom(&state, sizeof state, 0) != sizeof state) {
    state = (uint64_t)go_clock(CLOCK_MONOTONIC);
  }
  uint64_t z = state += 0x9e3779b97f4a7c15ull;
  z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ z >> 27) * 0x94d049bb133111ebull;
  return z ^ z >> 31;
}

#define gort_os_runtime_rand go_random
#define gort_math_rand_runtime_rand go_random
#define gort_math_rand_v2_runtime_rand go_random
#define gort_hash_maphash_runtime_rand go_random

static bool go_fill_random(uint8_t *p, int64_t n) {
  while (n > 0) {
    ssize_t some = getrandom(p, (size_t)(n < 256 ? n : 256), 0);
    if (some < 0 && errno == EINTR) {
      continue;
    }
    if (some <= 0) {
      return false;
    }
    p += some;
    n -= some;
  }
  return true;
}

static uint64_t gort_net_runtime_rand(void) {
  uint64_t value;
  if (!go_fill_random((uint8_t *)&value, sizeof value)) {
    go_fatal("net: cannot obtain random bytes");
  }
  return value;
}

#define gort_crypto_internal_sysrand_fill(b) go_fill_random((b).p, (b).n)

/* The approved-service marks of Go's cryptography. */
static uint8_t go_indicator;
#define gort_crypto_internal_fips140_getIndicator() go_indicator
#define gort_crypto_internal_fips140_setIndicator(v) (go_indicator = (v))

static void gort_crypto_internal_fips140_fatal(GoString s) {
  go_flush();
  fprintf(stderr, "fatal error: %.*s\n", (int)s.n, (const char *)s.p);
  exit(2);
}

#define gort_crypto_rand_fatal gort_crypto_internal_fips140_fatal
#define gort_crypto_internal_sysrand_fatal gort_crypto_internal_fips140_fatal
#define gort_crypto_fips140_isBypassed() false
#define gort_crypto_internal_constanttime_boolToUint8(b) ((uint8_t)(b))
