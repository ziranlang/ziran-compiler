/* Narrow scalar host interface; native arithmetic and CFG execute in LLVM. */
#include <assert.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef SCALAR_COUNT
#define SCALAR_COUNT 2305
#endif

typedef struct {
  int32_t tag;
  double number;
} Value;

#include "native-context.h"
typedef struct Context Context;

struct Context {
  NativeContext native;
  Value *regs, *args;
  Value registers[6], locals[3];
  Context *parent;
  unsigned leaf, depth, checks, frames, leaves, polls;
};

const uint32_t zx_ir_context_size = sizeof(Context);
static jmp_buf trapped;

uint32_t zx_ir_scalar_leaf(Context *parent, uint32_t id, uint32_t height) {
  assert(id < 3);
  ++parent->checks;
  return parent->leaf && parent->depth < 512;
}

void zx_ir_scalar_enter(Context *parent, Context *ctx, void *closure, Value **regs,
                        Value **locals, Value *args, uint32_t id) {
  assert(!closure && id < 3);
  ++parent->frames;
  if (parent->depth >= 512) {
    parent->native.frame.line = 77;
    longjmp(trapped, 1);
  }
  *ctx = (Context){.regs = ctx->registers,
                   .args = args,
                   .parent = parent,
                   .depth = parent->depth + 1};
  ctx->locals[0] = args[0];
  *regs = ctx->registers;
  *locals = ctx->locals;
}

void zx_ir_scalar_leave(Context *ctx, Value *result) {
  assert(result->tag >= 0);
  ++ctx->parent->leaves;
}

void zx_ir_poll(Context *ctx) {
  ++ctx->parent->polls;
}

void zx_ir_missing_return(void) {
  abort();
}

void zx_ir_typed_trap(void *mem, uint32_t code, uint32_t line, uint32_t id) {
  (void)id;
  (void)mem;
  (void)code;
  (void)line;
  abort();
}

void zx_op_LOCAL_GET(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 2);
  ctx->regs[a[0]] = ctx->locals[a[1]];
}

void zx_op_LOCAL_SET(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 2);
  ctx->locals[a[0]] = ctx->regs[a[1]];
}

void zx_op_LOCAL_NEW(Context *ctx, const uint32_t *a, uint32_t count) {
  zx_op_LOCAL_SET(ctx, a, count);
}

void zx_op_BINARY(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 4 && a[1] == 0);
  ctx->regs[a[0]].tag = ctx->regs[a[2]].tag;
  ctx->regs[a[0]].number = ctx->regs[a[2]].number + ctx->regs[a[3]].number;
}

void zx_op_UNARY(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 3 && (a[1] == 1 || a[1] == 2));
  ctx->regs[a[0]].tag = ctx->regs[a[2]].tag;
  ctx->regs[a[0]].number = a[1] == 1 ? -ctx->regs[a[2]].number : ctx->regs[a[2]].number;
}

double scalar_fixture_0(Context *, double);
double scalar_fixture_1(Context *, double);
double scalar_fixture_2(Context *, double);

int main(void) {
  for (unsigned leaf = 0; leaf < 2; leaf++) {
    Context parent = {.leaf = leaf};
    assert(scalar_fixture_0(&parent, 3.25) == 9.75 + SCALAR_COUNT - 10);
    assert(scalar_fixture_2(&parent, 7.25) == 14.5);
    double inputs[] = {0.0, -0.0, 3.25, -1.25, INFINITY, -INFINITY, NAN};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; i++) {
      double expected = ((SCALAR_COUNT - 12) & 1) ? -inputs[i] : inputs[i];
      double result = scalar_fixture_1(&parent, inputs[i]);
      if (isnan(expected)) {
        assert(isnan(result));
      } else {
        assert(result == expected && signbit(result) == signbit(expected));
      }
    }
    assert(parent.checks == 9 && parent.polls == 0);
    assert(parent.frames == (leaf ? 0 : 9) && parent.leaves == parent.frames);
  }
  static Context parent = {.leaf = 1, .depth = 512};
  if (!setjmp(trapped)) {
    scalar_fixture_0(&parent, 1);
    abort();
  }
  assert(parent.checks == 1 && parent.frames == 1 && parent.native.frame.line == 77);
  puts("PASS scalar leaf and managed paths, locals/arguments, FP edges and depth");
}
