#include "zx/heap.h"
#include "zx/memory.h"
#include <stdio.h>

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
static ZxRuntime runtime;
typedef double Func(unsigned, ZxMemory *, void *, double, int);
extern Func RISE, FALL;
static Func *volatile table[] = {RISE, FALL};

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  zx_memory_stack_start(&runtime.memory);
  unsigned stack = runtime.memory.stack;
  ZxFunction *body = &runtime.program.functions[MIXED];
  if (!body->native || body->native == zx_interpret) {
    return 1;
  }
#if defined(__arm__)
  if (((uintptr_t)table[0] & 1) != THUMB || ((uintptr_t)table[1] & 1) != THUMB) {
    return 2;
  }
#endif
  for (int i = 0; i < 128; ++i) {
    if ((i & 3) == 2) {
      Func *save = table[0];
      table[0] = table[1];
      table[1] = save;
    }
    double x = i * 0.125 + (i & 4 ? 12345.75 : -12345.75);
    /* Force INT32_MIN / -1 without evaluating undefined division in C. */
    if (i == 70) {
      x = (double)INT32_MIN - table[0](32, &runtime.memory, NULL, 0, i);
    }
    ZxValue args[] = {zx_number(x), zx_number(i)};
    if (i == 71) {
      ZxValue result;
      ZxValue mixed = zx_direct_closure(&runtime, MIXED);
      if (zx_protected_call(&runtime, mixed, args, 2, &result) ||
          runtime.memory.stack != stack || runtime.frame || runtime.depth) {
        return 4;
      }
      continue;
    }
    int n = (int)table[i & 1](32, &runtime.memory, NULL, x, i);
    double y = table[(i + 1) & 1](32, &runtime.memory, NULL, x, i - 5);
    int quotient = i == 70 ? INT32_MIN : n / (i - 71);
    int remainder = i == 70 ? 0 : n % (i - 71);
    double want = RISE(32, &runtime.memory, NULL, n, i + 3) + y + quotient + remainder +
                  (unsigned)n / (unsigned)(i + 7) + (unsigned)n % (unsigned)(i + 7);
    ZxValue result = zx_call_direct(&runtime, MIXED, args, 2);
    if (result.type != ZX_NUMBER || result.number != want ||
        runtime.memory.stack != stack || runtime.frame || runtime.depth) {
      fprintf(stderr, "i=%d got %.17g want %.17g\n", i, result.number, want);
      return 3;
    }
  }
  zx_dispose(&runtime);
  return 0;
}
