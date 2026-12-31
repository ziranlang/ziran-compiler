#include "zx/heap.h"
#include <stdlib.h>

extern const unsigned char zx_image[];
extern const uint64_t zx_image_size;
void zx_native_bind(ZxRuntime *);
void __real_zx_ir_call(void *, ZxValue *, const ZxValue *, const ZxValue *, uint32_t);

typedef union {
  uint64_t bits;
  double number;
} Input;

static const struct {
  Input x;
  double result[2];
} cases[] = {

#include "cases.inc"
};

static ZxRuntime runtime;
static const ZxHeap *expected;
static unsigned calls;
static Input input;

/* Observe calls from generated code without replacing the runtime dispatcher. */
void __wrap_zx_ir_call(void *ctx, ZxValue *out, const ZxValue *callee,
                       const ZxValue *args, uint32_t n) {
  if (expected) {
    if (callee->type != ZX_FUNCTION || callee->heap != expected || n != 1 ||
        args[0].type != ZX_NUMBER || args[0].word != input.bits ||
        ((ZxNativeContext *)ctx)->frame.line != 3) {
      abort();
    }
    ++calls;
  }
  __real_zx_ir_call(ctx, out, callee, args, n);
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  const unsigned ids[] = {ADD, SUB, APPLY};
  for (unsigned i = 0; i < 3; i++) {
    const ZxFunction *fn = &runtime.program.functions[ids[i]];
    if (!fn->native || fn->native == zx_interpret) {
      return 1;
    }
  }
  for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
    for (unsigned j = 0; j < 2; j++) {
      input = cases[i].x;
      ZxValue args[] = {zx_direct_closure(&runtime, ids[j]), zx_number(input.number)};
      expected = args[0].heap;
      calls = 0;
      ZxValue result = zx_call_direct(&runtime, APPLY, args, 2);
      expected = NULL;
      if (calls != 1 || result.type != ZX_NUMBER ||
          result.number != cases[i].result[j] || runtime.frame || runtime.depth) {
        return 2;
      }
    }
  }
  zx_dispose(&runtime);
  return 0;
}
