#include "zx/heap.h"
#include "zx/typed.h"
#include <stdarg.h>
#include <stdio.h>
#include "variadic.h"

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
extern unsigned ENTRY(unsigned, ZxMemory *, void *, unsigned, unsigned, double,
                      unsigned);
static ZxRuntime runtime;

/* Keep the outer and nested returns in distinct guarded slots. */
enum {
  ARG_BYTES = 56 + 9 * 16,
  SLOT = sizeof(Pair) + 8,
  BUFFER = ARG_BYTES + 8 + 2 * SLOT
};

static unsigned dest, nested, area, callbacks;

static __attribute__((always_inline)) inline void aligned(void) {
#if defined(__arm__) || defined(__aarch64__)
  uintptr_t sp;
  __asm__ volatile("mov %0, sp" : "=r"(sp));
  if (sp % (2 * sizeof(void *))) {
    abort();
  }
#endif
}

/* ZX stdarg.h rounds every promoted argument up to an eight-byte slot.
 * Native va_list is platform-specific, so cross the boundary field by field. */
static Pair enter(unsigned key, double first, ...) {
  aligned();
  ZxMemory *m = &runtime.memory;
  unsigned char *p = m->base + area;
  va_list ap;
  va_start(ap, first);
#define PUT(T)                                                                         \
  do {                                                                                 \
    T value = va_arg(ap, T);                                                           \
    memcpy(p, &value, sizeof value);                                                   \
    p += (sizeof value + 7) & ~(size_t)7;                                              \
  } while (0)
  PUT(int);
  PUT(double);
  PUT(Word);
  PUT(Triple);
  PUT(Pair);
  for (int i = 0; i < 9; ++i) {
    PUT(unsigned);
    PUT(double);
  }
#undef PUT
  va_end(ap);
  if (p != m->base + area + ARG_BYTES ||
      ENTRY(32, m, NULL, nested, key, first, area) != nested) {
    abort();
  }
  Pair out;
  memcpy(&out, m->base + nested, sizeof out);
  return out;
}

/* A native variadic caller receives a 64-bit register pair on ARMv7. Test
 * both the typed entry and its managed ZX adapter with the same live list. */
extern Word NESTED_ENTRY(unsigned, ZxMemory *, void *, Word, unsigned);
static int managed;
static unsigned nested_calls;

static Word reenter(Word seed, ...) {
  aligned();
  va_list ap;
  va_start(ap, seed);
  unsigned char *p = runtime.memory.base + area;
  for (int i = 0; i < 10; ++i) {
    double x = va_arg(ap, double);
    Word bits = va_arg(ap, Word);
    memcpy(p + i * 16, &x, 8);
    memcpy(p + i * 16 + 8, &bits, 8);
  }
  va_end(ap);
  ++nested_calls;
  if (!managed) {
    return NESTED_ENTRY(32, &runtime.memory, NULL, seed, area);
  }
  ZxValue args[] = {{ZX_WORD, .word = seed}, zx_number(area)};
  ZxValue out = zx_call_direct(&runtime, NESTEDSUM, args, 2);
  if (out.type != ZX_WORD) {
    abort();
  }
  return out.word;
}

static int check_nested(int t) {
  Word seed = 0xfedcba9876543210ULL ^ (0x100000001ULL * t);
  Triple v[6];
  for (int i = 0; i < 6; ++i) {
    float x = (t - 33) * (i + 1) * 0.125f;
    v[i] = (Triple){x + i, x * 2 - 3, x * 3 + 0.25f};
  }
  /* Bypass the HFA argument and return path for the native oracle. */
  Word bits =
      nestedSum(seed, v[0].x, seed + 1, v[0].y, seed - 2, v[0].z, seed + 3, v[1].x,
                seed - 4, v[1].y, seed + 5, v[1].z, seed - 6, v[2].x, seed + 7, v[3].y,
                seed - 8, v[4].z, seed + 9, v[5].x, seed - 10);
  Triple want = {bits & 0x3fffff, (bits >> 22) & 0x3fffff, bits >> 44};
  unsigned stack = runtime.memory.stack;
  for (managed = 0; managed < 2; ++managed) {
    memset(runtime.memory.base + area, 0xa5, BUFFER);
    Triple out = cross(reenter, seed, v[0], v[1], v[2], v[3], v[4], v[5]);
    if (out.x != want.x || out.y != want.y || out.z != want.z ||
        runtime.memory.stack != stack || runtime.depth || runtime.frame ||
        runtime.memory.base[area + 160] != 0xa5) {
      fprintf(stderr, "nested %d managed %d got %a %a %a expected %a %a %a\n", t,
              managed, out.x, out.y, out.z, want.x, want.y, want.z);
      return 0;
    }
  }
  return 1;
}

static Callback target;

static ZxValue host(ZxRuntime *rt, ZxValue self, const ZxValue *args, size_t count) {
  aligned();
  if (count != 4) {
    abort();
  }
  for (int i = 0; i < 4; ++i) {
    if (args[i].type != ZX_NUMBER) {
      abort();
    }
  }
  unsigned offset = (unsigned)args[3].number;
  if (offset % 8) {
    abort();
  }
  const unsigned char *p = rt->memory.base + offset;
  int small;
  double f, x[9];
  Word bits;
  Triple v;
  Pair pair;
  unsigned n[9];
  memcpy(&small, p, 4);
  memcpy(&f, p + 8, 8);
  memcpy(&bits, p + 16, 8);
  memcpy(&v, p + 24, sizeof v);
  memcpy(&pair, p + 40, sizeof pair);
  for (int i = 0; i < 9; i++) {
    memcpy(&n[i], p + 56 + i * 16, 4);
    memcpy(&x[i], p + 64 + i * 16, 8);
  }
  unsigned stack = rt->memory.stack;
  Pair out = target((unsigned)args[1].number, args[2].number, small, f, bits, v, pair,
                    n[0], x[0], n[1], x[1], n[2], x[2], n[3], x[3], n[4], x[4], n[5],
                    x[5], n[6], x[6], n[7], x[7], n[8], x[8]);
  aligned();
  if (rt->memory.stack != stack) {
    abort();
  }
  memcpy(rt->memory.base + (unsigned)args[0].number, &out, sizeof out);
  ++callbacks;
  return args[0];
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
#if defined(__arm__)
  /* Thumb function pointers carry the instruction-set bit in bit zero. */
  if (!(((uintptr_t)cross ^ (uintptr_t)reenter) & 1) ||
      (((uintptr_t)NESTED_ENTRY ^ (uintptr_t)reenter) & 1)) {
    return 7;
  }
#endif
  unsigned ids[] = {INVOKE, COLLECT, NESTEDSUM, REDUCE};
  for (unsigned i = 0; i < sizeof ids / sizeof *ids; ++i) {
    const ZxFunction *fn = &runtime.program.functions[ids[i]];
    if (!fn->native || fn->native == zx_interpret) {
      return 5;
    }
  }
  ZxMemory *m = &runtime.memory;
  zx_memory_stack_start(m);
  unsigned stack = m->stack;
  area = zx_memory_alloc(m, BUFFER);
  if (!area || area % 8) {
    return 1;
  }
  dest = area + ARG_BYTES + 8;
  nested = dest + SLOT;
  ZxValue args[4] = {zx_number(dest)};
  ZxRoots roots = {runtime.roots, args, 4};
  runtime.roots = &roots;
  for (int t = 0; t < 64; ++t) {
    if (!check_nested(t) || runtime.roots != &roots) {
      return 6;
    }
    unsigned key = 0xffffffdfu + t;
    double first = t * 0.125 - 5.75 + 0x1p-30;
    Pair want = invoke(collect, key, first);
    for (int path = 0; path < 4; ++path) {
      memset(m->base + area, 0xa5, BUFFER);
      Pair out;
      if (!path) {
        out = invoke(enter, key, first);
      } else {
        /* Path 3 reenters the typed ZX body from a native variadic call. */
        target = path == 3 ? enter : collect;
        args[1] = path == 1 ? zx_direct_closure(&runtime, COLLECT)
                            : zx_native_closure(&runtime, host, NULL, 0);
        args[2] = zx_number(key);
        args[3] = zx_number(first);
        ZxValue ret = zx_call_direct(&runtime, INVOKE, args, 4);
        if (ret.type != ZX_NUMBER || ret.number != dest) {
          return 2;
        }
        memcpy(&out, m->base + dest, sizeof out);
      }
      if (out.value != want.value || out.bits != want.bits ||
          m->base[nested - 1] != 0xa5 || m->base[nested + sizeof out] != 0xa5 ||
          m->base[dest - 1] != 0xa5 || m->base[dest + sizeof out] != 0xa5 ||
          m->stack != stack || runtime.frame || runtime.depth ||
          runtime.roots != &roots) {
        fprintf(stderr, "case %d path %d got %a %llx expected %a %llx\n", t, path,
                out.value, out.bits, want.value, want.bits);
        return 3;
      }
    }
  }
  runtime.roots = roots.parent;
  zx_dispose(&runtime);
  return callbacks == 128 && nested_calls == 128 ? 0 : 4;
}
