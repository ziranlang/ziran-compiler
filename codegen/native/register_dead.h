#ifndef ZIRAN_REGISTER_DEAD_H
#define ZIRAN_REGISTER_DEAD_H
#include "../../../zx/ops01.h"

enum { DEAD_STEPS = 2048, DEAD_PLACES = 64 };

/* The jump targets one search has reached, and how much it may still read. */
typedef struct {
  uint32_t places[DEAD_PLACES], count, next, steps;
} DeadSearch;

/* Search a jump target once. Loops and joins lead back to the same places. */
static int dead_visit(DeadSearch *search, uint32_t pc) {
  for (uint32_t i = 0; i < search->count; i++) {
    if (search->places[i] == pc) {
      return 1;
    }
  }
  if (search->count == DEAD_PLACES) {
    return 0;
  }
  search->places[search->count++] = pc;
  return 1;
}

/* Follow one path until it writes REG, returns or jumps. A read keeps the value
 * live, and so do unknown operations and the end of the search's budget. */
static int dead_on_path(const ZxFunction *f, uint32_t pc, uint32_t reg,
                        DeadSearch *search) {
  while (pc < f->length && search->steps) {
    --search->steps;
    const ZxInstruction *op = f->code + pc++;
    const uint32_t *a = op->args;
    uint32_t first = op->count;
    const char *roles = NULL;
    switch (op->op) {
    case ZX_OP_CLEAR:
      if (reg >= a[0] && reg - a[0] < a[1]) {
        return 1;
      }
      continue;
    case ZX_OP_LINE:
      continue;
    case ZX_OP_RETURN:
    case ZX_OP_THROW:
      return a[0] != reg;
    case ZX_OP_JUMP:
      return dead_visit(search, a[0]);
    case ZX_OP_BRANCH:
      if (a[0] == reg || !dead_visit(search, a[1])) {
        return 0;
      }
      continue;
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW:
    case ZX_OP_CAPTURE_SET:
      if (a[1] == reg) {
        return 0;
      }
      continue;
    case ZX_OP_GLOBAL_SET:
      if (a[2] == reg) {
        return 0;
      }
      continue;
    case ZX_OP_TYPED_STORE:
      if (a[1] == reg || a[2] == reg) {
        return 0;
      }
      continue;
    case ZX_OP_SET:
      if (a[0] == reg || a[1] == reg || a[2] == reg) {
        return 0;
      }
      continue;
    case ZX_OP_CELL_LOCAL:
    case ZX_OP_CELL_CAPTURE:
    case ZX_OP_BUILTIN:
    case ZX_OP_LOCAL_GET:
    case ZX_OP_GLOBAL_GET:
    case ZX_OP_CAPTURE_GET:
    case ZX_OP_ARGUMENT:
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_NULL:
    case ZX_OP_UNDEFINED:
    case ZX_OP_STRING:
    case ZX_OP_TYPED_CONST:
      break;
    case ZX_OP_CALL:
    case ZX_OP_MOVE:
    case ZX_OP_TYPED_SELECT:
    /* Names among these words can only keep a value longer. */
    case ZX_OP_ARRAY:
    case ZX_OP_OBJECT:
    case ZX_OP_METHOD:
    case ZX_OP_SPREAD_ARRAY:
    case ZX_OP_SPREAD_OBJECT:
    case ZX_OP_CALL_SPREAD:
    case ZX_OP_METHOD_SPREAD:
    case ZX_OP_GUARDED:
      first = 1;
      break;
    case ZX_OP_CLOSURE:
    case ZX_OP_ARITH:
    case ZX_OP_UNARY:
    case ZX_OP_DIRECT:
    case ZX_OP_TYPED_UNBOX:
    case ZX_OP_TYPED_LOAD:
    case ZX_OP_TYPED_MEMORY:
      first = 2;
      break;
    case ZX_OP_I32:
    case ZX_OP_TYPED:
    case ZX_OP_TYPED_COMPARE:
      first = 3;
      break;
    case ZX_OP_TYPED_CONVERT:
      first = 4;
      break;
    default: {
      /* Fixed-width intrinsics describe every input after the destination.
         Only value operands read registers. Leave setters and variadic
         forms unproven unless handled explicitly above. */
      ZxWireIntrinsic schema;
      if (!zx_wire_intrinsic(op->op, &schema) || zx01_setter(op->op) ||
          schema.count <= 0 || (uint32_t)schema.count != op->count) {
        return 0;
      }
      roles = schema.roles;
      first = 1;
      break;
    }
    }
    /* Inputs are consumed before a possibly aliased result is written. */
    for (uint32_t k = first; k < op->count; k++) {
      if (a[k] == reg && (!roles || roles[k - 1] == 'v')) {
        return 0;
      }
    }
    if (a[0] == reg) {
      return 1;
    }
  }
  return 0;
}

/* Whether nothing reads what REG holds at START. */
static int register_dead_after(const ZxFunction *f, uint32_t start, uint32_t reg) {
  DeadSearch search = {.steps = DEAD_STEPS};
  if (!dead_on_path(f, start, reg, &search)) {
    return 0;
  }
  while (search.next < search.count) {
    if (!dead_on_path(f, search.places[search.next++], reg, &search)) {
      return 0;
    }
  }
  return 1;
}

#endif
