#include "zx/heap.h"
#include "zx/memory.h"
#include <stdio.h>
#include "reference.inc"

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
static ZxRuntime runtime;
static Transform volatile transform = shift;
static unsigned calls;

/* Enter the emitted typed symbols from a separately compiled C caller. The
 * hidden destination follows the ZX context, with the last double on the stack. */
typedef unsigned SmallEntry(unsigned, ZxMemory *, void *, unsigned, unsigned, int);
typedef unsigned ShiftEntry(unsigned, ZxMemory *, void *, unsigned, unsigned, unsigned,
                            unsigned, unsigned, double, double, double, double, double,
                            double, double, double, double);
extern SmallEntry DIRECT_SMALL;
extern ShiftEntry DIRECT_SHIFT;
static SmallEntry *volatile small_entry = DIRECT_SMALL;
static ShiftEntry *volatile shift_entry = DIRECT_SHIFT;

/* The ZX ABI passes aggregate offsets, including the hidden destination.
 * Cross into the platform C ABI here, with a real indirect struct return. */
static ZxValue host(ZxRuntime *r, ZxValue self, const ZxValue *a, size_t n) {
  if (n != 14) {
    abort();
  }
  for (unsigned i = 0; i < n; ++i) {
    if (a[i].type != ZX_NUMBER) {
      abort();
    }
  }
  Tiny t;
  Big b;
  Dense p;
  unsigned char *base = r->memory.base;
  memcpy(&t, base + (unsigned)a[1].number, sizeof t);
  memcpy(&b, base + (unsigned)a[2].number, sizeof b);
  memcpy(&p, base + (unsigned)a[3].number, sizeof p);
  Big out = transform(t, b, p, (unsigned)a[4].number, a[5].number, a[6].number,
                      a[7].number, a[8].number, a[9].number, a[10].number, a[11].number,
                      a[12].number, a[13].number);
  memcpy(base + (unsigned)a[0].number, &out, sizeof out);
  ++calls;
  return a[0];
}

static int check(void) {
  const unsigned ids[] = {SHIFT, INVOKE, SMALL};
  for (unsigned i = 0; i < 3; ++i) {
    const ZxFunction *fn = &runtime.program.functions[ids[i]];
    if (!fn->native || fn->native == zx_interpret) {
      return 1;
    }
  }
  ZxMemory *m = &runtime.memory;
  zx_memory_stack_start(m);
  unsigned stack = m->stack, start = zx_memory_alloc(m, 128);
  if (!start) {
    return 2;
  }
  unsigned tiny = start, large = start + 8, packed = start + 35, dest = start + 64;
  ZxValue args[7] = {0};
  ZxRoots roots = {runtime.roots, args, 7};
  runtime.roots = &roots;
  for (unsigned i = 0; i < 64; ++i) {
    Tiny t = {65520 + i, i * 37};
    Big b = {0xffffffe0u + i, 3.25 * i, 0xfedcba9876543210ULL + i};
    Dense p = {i * 5, i * -0.125, 0xfffffff0u + i};
    unsigned key = i * 0x1234567u;
    double last = i * 0.75 - 123.125;
    memset(m->base + start, 0xa5, 128);
    memcpy(m->base + tiny, &t, sizeof t);
    memcpy(m->base + large, &b, sizeof b);
    memcpy(m->base + packed, &p, sizeof p);
    args[0] = zx_number(dest);
    args[1] = zx_number(tiny);
    args[2] = zx_number(i + 3);
    ZxValue ret = zx_call_direct(&runtime, SMALL, args, 3);
    Tiny want = small(t, i + 3);
    if (ret.type != ZX_NUMBER || ret.number != dest ||
        memcmp(m->base + dest, &want, sizeof want) || m->base[dest + 4] != 0xa5) {
      return 3;
    }
    memset(m->base + dest, 0xa5, sizeof(Tiny));
    if (small_entry(32, m, NULL, dest, tiny, i + 3) != dest ||
        memcmp(m->base + dest, &want, sizeof want) || m->base[dest + 4] != 0xa5) {
      return 7;
    }
    Big expected = invoke(transform, t, b, p, key, last);
    for (unsigned j = 0; j < 3; ++j) {
      memset(m->base + dest, 0xa5, sizeof(Big));
      if (j == 2) {
        ret = zx_number(shift_entry(32, m, NULL, dest, tiny, large, packed, key, 1, 2,
                                    3, 4, 5, 6, 7, 8, last));
      } else {
        args[1] = j ? zx_native_closure(&runtime, host, NULL, 0)
                    : zx_direct_closure(&runtime, SHIFT);
        args[2] = zx_number(tiny);
        args[3] = zx_number(large);
        args[4] = zx_number(packed);
        args[5] = zx_number(key);
        args[6] = zx_number(last);
        ret = zx_call_direct(&runtime, INVOKE, args, 7);
      }
      Big actual;
      memcpy(&actual, m->base + dest, sizeof actual);
      if (ret.type != ZX_NUMBER || ret.number != dest || actual.key != expected.key ||
          actual.x != expected.x || actual.y != expected.y) {
        fprintf(stderr, "case %u path %u returned %g: %u %g %llx vs %u %g %llx\n", i, j,
                ret.number, actual.key, actual.x, actual.y, expected.key, expected.x,
                expected.y);
        return 4;
      }
      if (m->stack != stack || runtime.frame || runtime.depth ||
          runtime.roots != &roots || m->base[dest - 1] != 0xa5 ||
          m->base[dest + sizeof(Big)] != 0xa5 || memcmp(m->base + tiny, &t, sizeof t) ||
          memcmp(m->base + large, &b, sizeof b) ||
          memcmp(m->base + packed, &p, sizeof p)) {
        return 5;
      }
    }
  }
  runtime.roots = roots.parent;
  return calls == 64 ? 0 : 6;
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  int status = check();
  zx_dispose(&runtime);
  return status;
}
