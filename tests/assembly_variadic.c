#include "zx/heap.h"
#include "zx/memory.h"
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
  unsigned ids[] = {INVOKE, COLLECT};
  for (int i = 0; i < 2; ++i) {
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
  return callbacks == 128 ? 0 : 4;
}
