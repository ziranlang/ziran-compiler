/* Narrow execution fixture for cross-unit scalar calls and relocated operands. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  int32_t tag;
  double number;
} Value;

#include "native-context.h"

typedef struct {
  NativeContext native;
  Value *regs, *args;
  Value storage[8];
  unsigned variant, depth;
} Context;

typedef int32_t (*Body)(Context *, Value *, Value *, Value *, int32_t);
extern const Body zx_bodies[];
const uint32_t zx_ir_context_size = sizeof(Context);
static double expected_argument;

void zx_ir_poll(Context *ctx) {
  (void)ctx;
}

void zx_ir_missing_return(void) {
  abort();
}

int32_t zx_ir_scalar_leaf(Context *ctx, uint32_t id, uint32_t height) {
  assert(id == (ctx->variant ? 3u : 2u));
  return 1;
}

static const Heap *closure_heap(const Value *value) {
  const Heap *heap;
  memcpy(&heap, &value->number, sizeof heap);
  return heap;
}

void zx_ir_scalar_enter(Context *parent, Context *ctx, Value *closure, Value **regs,
                        Value **locals, Value *args, uint32_t id) {
  assert(closure->tag == 6 && closure_heap(closure)->function == id);
  *ctx = (Context){.native = parent->native, .args = args, .variant = parent->variant};
  ctx->regs = ctx->storage;
  *regs = ctx->regs;
  *locals = ctx->regs;
}

void zx_ir_scalar_leave(Context *ctx, Value *result) {
  (void)ctx;
  (void)result;
}

void zx_value_copy(Value *out, const Value *value) {
  *out = *value;
}

void zx_ir_direct_enter_id(Context *parent, Context *ctx, uint32_t id, Value *args,
                           uint32_t count, Value **regs, Value **locals) {
  assert(id == (parent->variant ? 3u : 2u));
  assert(count == 0 || count == 4096);
  for (uint32_t i = 0; i < count; i++) {
    assert(args[i].tag == 1 && args[i].number == (i % 2 ? -5 : expected_argument));
  }
  *ctx = (Context){.native = parent->native, .args = args, .variant = parent->variant};
  ctx->regs = ctx->storage;
  *regs = *locals = ctx->regs;
}

void zx_ir_direct_leave(Context *ctx, Value *result) {
  (void)ctx;
  (void)result;
}

unsigned zx_ir_typed_calls(Context *ctx) {
  (void)ctx;
  return 512;
}

/* The start of the runtime's ZxMemory, with the slots of the one module that runs. */
void *zx_ir_typed_memory(Context *ctx) {
  static Value global = {1, 42};
  static Value *globals[3];

  static struct {
    unsigned char *base;
    uint32_t stack, stack_limit, stack_bytes, size;
    unsigned char *ref_grains;
    Value **globals;
  } memory = {.globals = globals};

  globals[1] = ctx->variant ? NULL : &global;
  globals[2] = ctx->variant ? &global : NULL;
  return &memory;
}

void *zx_ir_typed_enter(Context *ctx, uint32_t id) {
  (void)id;
  return zx_ir_typed_memory(ctx);
}

void zx_ir_call_checked(Context *ctx, Value *result, uint32_t id, const Value *args,
                        uint32_t count) {
  (void)ctx;
  (void)result;
  (void)id;
  (void)args;
  (void)count;
  abort();
}

void zx_ir_typed_failure(void *memory, void *trace, unsigned trap, unsigned line,
                         unsigned id) {
  (void)trace;
  (void)id;
  (void)memory;
  (void)trap;
  (void)line;
  abort();
}

uint64_t zx_ir_typed_call(void *memory, uint32_t id, uint32_t caller, uint32_t line,
                          ...) {
  (void)memory;
  (void)id;
  (void)caller;
  (void)line;
  abort();
}

void zx_op_CLOSURE(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 2);
  static Heap closures[4];
  assert(a[1] < 4);
  Heap *heap = closures + a[1];
  *heap = (Heap){.type = 6, .builtin = -1, .function = a[1]};
  ctx->regs[a[0]] = (Value){6, 0};
  memcpy(&ctx->regs[a[0]].number, &heap, sizeof heap);
}

void zx_op_ARGUMENT(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 2);
  ctx->regs[a[0]] = ctx->args[a[1]];
}

void zx_op_BINARY(Context *ctx, const uint32_t *a, uint32_t count) {
  assert(count == 4 && a[1] == 0);
  ctx->regs[a[0]] = (Value){1, ctx->regs[a[2]].number + ctx->regs[a[3]].number};
}

void zx_op_CALL(Context *ctx, const uint32_t *a, uint32_t count) {
  (void)ctx;
  (void)a;
  (void)count;
  abort(); /* The proven scalar fast path must survive the unit boundary. */
}

int main(int argc, char **argv) {
  assert(argc == 3);
  unsigned variant = (unsigned)atoi(argv[1]);
  expected_argument = variant ? 4 : 3;
  Value regs[8] = {0};
  Context context = {.regs = regs, .variant = variant == 3 ? 0 : variant};
  /* Only the constant the dependency names holds the expected value. */
  Value strings[7] = {{0}};
  strings[context.variant ? 6 : 2] = (Value){3, 7};
  context.native.strings = strings;
  int32_t result = zx_bodies[0](&context, regs, NULL, NULL, 0);
  double expected = (!strcmp(argv[2], "direct") || !strcmp(argv[2], "large-args"))
                        ? (variant == 2 ? 43 : 42)
                    : variant == 2 ? (!strcmp(argv[2], "typed") ? -38 : 47)
                    : variant      ? 46
                                   : 45;
  assert(regs[result].number == expected);
  result = zx_bodies[context.variant ? 2 : 1](&context, regs, NULL, NULL, 0);
  assert(regs[result].number == 7);
  printf("PASS native units: %s variant %u execution\n", argv[2], variant);
  return 0;
}
