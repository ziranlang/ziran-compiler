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

static int compiled(unsigned id) {
  const ZxFunction *fn = &runtime.program.functions[id];
  return fn->native && fn->native != zx_interpret;
}

/* Two closures share a body but must keep distinct writable cells, even after
 * the creating frame is gone and the heap has been collected. */
static int captured_calls(ZxValue saved[2]) {
  double totals[] = {-31.25, 101.5};
  for (unsigned j = 0; j < 2; j++) {
    ZxValue seed = zx_number(totals[j]);
    saved[j] = zx_call_direct(&runtime, COUNTER, &seed, 1);
    if (saved[j].type != ZX_FUNCTION || saved[j].heap->builtin != ZX_HEAP_CLOSURE ||
        !compiled(saved[j].heap->function) || !saved[j].heap->length) {
      return 3;
    }
  }
  if (saved[0].heap == saved[1].heap ||
      saved[0].heap->function != saved[1].heap->function) {
    return 4;
  }
  for (unsigned i = 0; i < 64; ++i) {
    unsigned j = i & 1;
    if (!(i % 8)) {
      zx_collect(&runtime);
    }
    input.number = (int)i - 27.75;
    totals[j] += input.number;
    ZxValue args[] = {saved[j], zx_number(input.number)};
    expected = saved[j].heap;
    calls = 0;
    ZxValue result = zx_call_direct(&runtime, APPLY, args, 2);
    expected = NULL;
    if (calls != 1 || result.type != ZX_NUMBER || result.number != ~(int)totals[j] ||
        runtime.frame || runtime.depth) {
      return 5;
    }
  }
  return 0;
}

/* Re-enter the emitted closure from a native called by the managed bridge.
 * Its captured cell is live through the generated frame during collection. */
static ZxValue reenter(ZxRuntime *r, ZxValue self, const ZxValue *args, size_t n) {
  ZxFrame *caller = r->frame;
  unsigned depth = r->depth;
  if (r != &runtime || !caller || !caller->native ||
      caller->closure.heap->function != BRIDGE || self.type != ZX_FUNCTION || n != 10 ||
      args[0].type != ZX_FUNCTION || !compiled(args[0].heap->function) ||
      args[1].type != ZX_NUMBER || args[1].number != input.number ||
      args[2].type != ZX_BOOLEAN || !args[2].number || args[3].type != ZX_STRING ||
      args[4].type != ZX_NUMBER || args[4].number != -2.25 ||
      args[5].type != ZX_NUMBER || args[5].number != 5 || args[6].type != ZX_BOOLEAN ||
      args[6].number || args[7].type != ZX_NUMBER || args[7].number != 7 ||
      args[8].type != ZX_NUMBER || args[8].number != 8 || args[9].type != ZX_NUMBER ||
      args[9].number != input.number + 9.5) {
    abort();
  }
  ++calls;
  zx_collect(r);
  ZxValue first = zx_call(r, args[0], args + 4, 1);
  zx_collect(r);
  ZxValue second = zx_call(r, args[0], args + 9, 1);
  if (r->frame != caller || r->depth != depth || !caller->native ||
      first.type != ZX_NUMBER || first.number != input.number - 2.25 ||
      zx_string_order(args[3], zx_utf8(r, "ZX"))) {
    abort();
  }
  return second;
}

static int native_calls(void) {
  ZxValue args[] = {zx_native_closure(&runtime, reenter, NULL, 0), zx_void()};
  ZxRoots roots = {runtime.roots, args, 2};
  runtime.roots = &roots;
  int status = 0;
  for (unsigned i = 0; i < 32; ++i) {
    input.number = i * 0.75 - 13;
    args[1] = zx_number(input.number);
    calls = 0;
    ZxValue result = zx_call_direct(&runtime, BRIDGE, args, 2);
    if (calls != 1 || result.type != ZX_NUMBER ||
        result.number != 2 * input.number + 7.25 || runtime.frame || runtime.depth ||
        runtime.roots != &roots) {
      status = 6;
      break;
    }
  }
  runtime.roots = roots.parent;
  return status;
}

/* A thrown number must escape APPLY before its complement runs. Then call
 * through the same entry again to catch stale frames or protection state. */
static int protected_calls(void) {
  ZxValue apply = zx_direct_closure(&runtime, APPLY);
  ZxRoots *roots = runtime.roots;
  uint32_t stack = runtime.memory.stack;
  for (unsigned i = 0; i < 16; i++) {
    input.number = i - 7.5;
    for (unsigned retry = 0; retry < 2; retry++) {
      ZxValue args[] = {zx_direct_closure(&runtime, retry ? ADD : RAISEVALUE),
                        zx_number(input.number)};
      expected = args[0].heap;
      calls = 0;
      ZxValue result;
      int ok = zx_protected_call(&runtime, apply, args, 2, &result);
      expected = NULL;
      double want = retry ? ~(int)(input.number + 3.25) : input.number;
      if (ok != (int)retry || calls != 1 || result.type != ZX_NUMBER ||
          result.number != want || runtime.frame || runtime.depth ||
          runtime.memory.stack != stack || runtime.roots != roots) {
        return 7;
      }
    }
  }
  return 0;
}

int main(void) {
  zx_load(&runtime, zx_image, zx_image_size);
  zx_native_bind(&runtime);
  zx_initialize(&runtime);
  const unsigned ids[] = {ADD, SUB, APPLY, COUNTER, BRIDGE, RAISEVALUE};
  for (unsigned i = 0; i < sizeof ids / sizeof *ids; i++) {
    if (!compiled(ids[i])) {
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
  ZxValue saved[2] = {zx_void(), zx_void()};
  ZxRoots roots = {runtime.roots, saved, 2};
  runtime.roots = &roots;
  int status = captured_calls(saved);
  runtime.roots = roots.parent;
  if (!status) {
    status = native_calls();
  }
  if (!status) {
    status = protected_calls();
  }
  zx_dispose(&runtime);
  return status;
}
