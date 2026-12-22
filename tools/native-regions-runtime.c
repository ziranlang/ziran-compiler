/* Narrow host fixture for the generated region CFG, not an alternative runtime. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
  int32_t tag;
  double number;
} Value;

#include "native-context.h"

typedef struct {
  NativeContext native;
  Value *regs;
  unsigned polls, sets, calls;
} Context;

int32_t fn_zx_9(void *, Value *, Value *, Value *, int32_t);
int32_t fn_zx_10(void *, Value *, Value *, Value *, int32_t);
const uint32_t zx_ir_context_size = sizeof(Context);

void zx_ir_direct_enter_id(Context *parent, Context *child, uint32_t id, Value *args,
                           uint32_t count, Value **regs, Value **locals) {
  assert(id == 11 && count == 4096);
  for (uint32_t k = 0; k < count; k++) {
    assert(args[k].number == k % 5);
  }
  ++parent->calls;
  child->regs = args;
  *regs = args;
  *locals = NULL;
}

void zx_ir_direct_leave(Context *child, Value *result) {
  assert(result->number == child->regs[0].number);
}

int32_t zx_ir_truth(Context *ctx, uint32_t reg) {
  return ctx->regs[reg].number != 0;
}

void zx_ir_poll(Context *ctx) {
  assert(++ctx->polls <= 2);
}

void zx_ir_backedge(Context *ctx, uint32_t target, uint32_t pc) {
  (void)ctx;
  (void)target;
  (void)pc;
  abort();
}

void zx_ir_missing_return(void) {
  abort();
}

void zx_op_TYPED_CONVERT(Context *ctx, const uint32_t *args, uint32_t count) {
  (void)ctx;
  (void)args;
  (void)count;
  abort();
}

void zx_op_SET(Context *ctx, const uint32_t *args, uint32_t count) {
  assert(count == 3);
  assert(args[0] == 0 && args[1] == 2 && args[2] == 1);
  assert(ctx->regs[0].number == 42 && ctx->regs[1].number == 42);
  ++ctx->sets;
}

void zx_ir_call(Context *ctx, Value *result, const Value *callee, const Value *args,
                uint32_t count) {
  (void)args;
  assert(count == 0 && result == ctx->regs && callee == ctx->regs + 1);
  ++ctx->calls;
}

int main(void) {
  for (int flag = 0; flag < 2; flag++) {
    Value regs[5] = {{0, -1}, {0, 42}, {0, flag}, {0, 0}, {0, 0}};
    Context ctx = {.regs = regs};
    assert(fn_zx_9(&ctx, regs, NULL, NULL, 0) == 1);
    assert(regs[0].number == 42 && regs[1].number == 42);
    assert(regs[3].number == 1);
    assert(regs[4].number == 4294967253.0);
    assert(ctx.polls == 2 && ctx.sets == 2 && ctx.calls == 1);
  }
  Value regs[5] = {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {0, 4}};
  Context ctx = {.regs = regs};
  assert(fn_zx_10(&ctx, regs, NULL, NULL, 0) == 0);
  assert(ctx.calls == 1 && ctx.polls == 1);
  puts("PASS optimized region edges, loop, aliases, SET and CALL");
}
