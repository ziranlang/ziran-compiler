#ifndef ZIRAN_COMPILER_TYPED_CALLS_H
#define ZIRAN_COMPILER_TYPED_CALLS_H
#include "encode.h"
#include "../../zx/host_call.h"
#include "../../zx/typed.h"
#include <stdlib.h>
#include <string.h>

/* What both writers of machine code know about functions of numbers. Such a function
 * gets a body without values, which needs no frame of the runtime. */

/* The portable type of parameter I of F, or of its result when I is its arity. Zero for
 * a value that is not a number or a boolean, and for no result. */
static uint32_t scalar_type(const ZxFunction *f, uint32_t i) {
  if (f->signature) {
    return zx01_scalar(f->signature[i]) ? f->signature[i] : 0;
  }
  unsigned char tag = i < f->arity ? f->parameters[i] : f->result;
  return tag == (unsigned char)ZX_NUMBER    ? ZX01_F64
         : tag == (unsigned char)ZX_BOOLEAN ? ZX01_BOOL
                                            : 0;
}

/* Whether such a body can call F through the runtime, which boxes the arguments. */
static int scalar_target(const ZxFunction *f, uint32_t count) {
  if (count != f->arity || f->captures || f->result == ZX_RESULT_ASYNC ||
      f->result == ZX_RESULT_PACK ||
      (!scalar_type(f, f->arity) && f->result != (unsigned char)ZX_VOID)) {
    return 0;
  }
  for (uint32_t i = 0; i < f->arity; i++) {
    if (!scalar_type(f, i)) {
      return 0;
    }
  }
  return 1;
}

/* ---------- functions that also call the host or a function value ----------
 *
 * Only the function that they call and what comes back are not numbers. The body never
 * holds those: the register of a function has the number of its name or its address in
 * memory, the runtime looks it up when it makes the call (see zx/host_call.h), and the
 * result is a number or not used. */

/* The register of a call's result, for anything but the operation behind the call,
 * which checks or converts it. */
enum { HOST_RESULT = UINT8_MAX, HOST_ROOM = 1 << 22 };

/* The operands of OP that are registers it reads, from *FIRST to before *END, and
 * whether it writes the register named first. Returns 0 for other operations than such
 * a body can have. */
static int host_operands(const ZxInstruction *op, uint32_t type, uint32_t *first,
                         uint32_t *end, int *writes) {
  const uint32_t *a = op->args;
  *first = *end = 0;
  *writes = 1;
  switch (op->op) {
  case ZX_OP_LINE:
  case ZX_OP_JUMP:
  case ZX_OP_CLEAR:
    *writes = 0;
    return 1;
  case ZX_OP_UNDEFINED:
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_ARGUMENT:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_ARGUMENT:
  case ZX_OP_GLOBAL_GET:
  case ZX_OP_NATIVE:
    return 1;
  case ZX_OP_MOVE:
    *first = 1;
    *end = 2;
    return 1;
  case ZX_OP_TYPED_SELECT:
    *first = 1;
    *end = 4;
    return 1;
  case ZX_OP_CALL: /* Its function is looked for in another way. */
  case ZX_OP_DIRECT:
    *first = 2;
    *end = op->count;
    return op->count >= 2;
  case ZX_OP_ARITH:
    *first = 2;
    *end = 4;
    return a[1] <= 4 || (a[1] >= 6 && a[1] <= 11);
  case ZX_OP_UNARY:
    *first = 2;
    *end = 3;
    return a[1] <= 2;
  case ZX_OP_TYPED_UNBOX:
  case ZX_OP_TYPED_LOAD:
    *first = 2;
    *end = 3;
    return 1;
  case ZX_OP_I32:
    *first = 3;
    *end = a[1] == ZX01_CONVERT || a[1] == ZX01_NEG ? 4 : 5;
    return 1;
  case ZX_OP_TYPED:
    *first = 3;
    *end = a[2] == ZX01_NEG || ZX01_FLOAT_UNARY(a[2]) ? 4 : 5;
    return 1;
  case ZX_OP_TYPED_COMPARE:
    *first = 3;
    *end = 5;
    return 1;
  case ZX_OP_TYPED_CONVERT:
    *first = 4;
    *end = 5;
    return 1;
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
    *end = 1;
    *writes = 0;
    return 1;
  case ZX_OP_GLOBAL_SET:
    *first = 2;
    *end = 3;
    *writes = 0;
    return 1;
  case ZX_OP_TYPED_STORE:
    *first = 1;
    *end = 3;
    *writes = 0;
    return 1;
  case ZX_OP_TYPED_MEMORY: {
    uint32_t types[3], result;
    if (a[1] >= ZX_MEMORY_OPERATIONS) {
      return 0;
    }
    *first = 2;
    *end = 2 + zx01_memory_shape(a[1], types, &result);
    *writes = type != 0;
    return 1;
  }
  default:
    return 0;
  }
}

/* The type that the body of F expects in operand K of OP, whose result has TYPE. Zero
 * stands for any number or boolean. */
static uint32_t host_expects(const ZxProgram *p, const ZxFunction *f,
                             const ZxInstruction *op, uint32_t k, uint32_t type) {
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_MOVE:
    return type;
  case ZX_OP_I32:
    return a[1] == ZX01_CONVERT && a[2] >= 5 ? ZX01_F64 : ZX01_I32;
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
  case ZX_OP_TYPED_UNBOX:
    return a[1];
  case ZX_OP_TYPED_CONVERT:
    return a[2];
  case ZX_OP_TYPED_SELECT:
    return k == 1 ? ZX01_BOOL : type;
  case ZX_OP_ARITH:
    return ZX01_F64;
  case ZX_OP_UNARY:
    return a[1] ? ZX01_F64 : ZX01_BOOL;
  case ZX_OP_BRANCH:
    return ZX01_BOOL;
  case ZX_OP_GLOBAL_SET:
    return p->modules[a[0]].types ? p->modules[a[0]].types[a[1]] : ZX01_DYN;
  case ZX_OP_TYPED_STORE:
    return k == 1 ? ZX01_I32 : zx01_store_type(a[0]);
  case ZX_OP_DIRECT:
    return scalar_type(p->functions + a[1], k - 2);
  case ZX_OP_RETURN:
    return scalar_type(f, f->arity);
  case ZX_OP_CALL:
    return 0;
  default:
    return ZX01_I32;
  }
}

/* The operation before PC that gave the call there its function, if it is one that such
 * a body can have. Nothing between them changes memory, so the call may look the
 * function up itself. What lies between may jump over parts of itself. COMING has the
 * number of jumps to each place. */
static const ZxInstruction *host_callee(const ZxFunction *f, const uint32_t *coming,
                                        uint32_t pc) {
  uint32_t reg = f->code[pc].args[1], call = pc, jumps = 0;
  while (pc) {
    jumps += coming[pc];
    const ZxInstruction *op = f->code + --pc;
    switch (op->op) {
    case ZX_OP_LINE:
    case ZX_OP_CLEAR:
    case ZX_OP_UNDEFINED:
      continue;
    case ZX_OP_JUMP:
    case ZX_OP_BRANCH: {
      uint32_t to = op->args[op->op == ZX_OP_BRANCH];
      if (to <= pc || to > call) {
        return NULL;
      }
      jumps--; /* It leads to one of the places that have been counted. */
      continue;
    }
    case ZX_OP_NATIVE:
    case ZX_OP_TYPED_LOAD:
    case ZX_OP_NUMBER:
    case ZX_OP_BOOLEAN:
    case ZX_OP_TYPED_CONST:
    case ZX_OP_ARGUMENT:
    case ZX_OP_I32_ARGUMENT:
    case ZX_OP_TYPED_ARGUMENT:
    case ZX_OP_MOVE:
    case ZX_OP_I32:
    case ZX_OP_ARITH:
    case ZX_OP_TYPED:
    case ZX_OP_TYPED_COMPARE:
    case ZX_OP_TYPED_CONVERT:
    case ZX_OP_TYPED_SELECT:
      break;
    default:
      return NULL;
    }
    if (op->args[0] == reg) {
      int function = op->op == ZX_OP_NATIVE ||
                     (op->op == ZX_OP_TYPED_LOAD && op->args[1] == ZX_LOAD_VALUE);
      return function && !jumps ? op : NULL;
    }
  }
  return NULL;
}

/* What the operation behind the call at PC wants of its result. */
static uint32_t host_wants(const ZxFunction *f, uint32_t pc) {
  uint32_t reg = f->code[pc].args[0];
  do {
    pc++;
  } while (pc < f->length && f->code[pc].op == ZX_OP_LINE);
  const ZxInstruction *op = f->code + pc;
  if (pc == f->length || op->count < 3 || op->args[2] != reg) {
    return ZX_HOST_NOTHING;
  }
  if (op->op == ZX_OP_UNARY && op->args[1] == 2) {
    return ZX_HOST_NUMBER;
  }
  if (op->op != ZX_OP_TYPED_UNBOX) {
    return ZX_HOST_NOTHING;
  }
  return op->args[1] == ZX01_F64    ? ZX_HOST_UNBOX
         : op->args[1] == ZX01_BOOL ? ZX_HOST_UNBOX_BOOL
                                    : ZX_HOST_NOTHING;
}

static uint32_t host_wanted_type(uint32_t wants) {
  return wants == ZX_HOST_NOTHING      ? 0
         : wants == ZX_HOST_UNBOX_BOOL ? ZX01_BOOL
                                       : ZX01_F64;
}

/* A walk over F that gives its operations the types that they have in such a body. */
typedef struct {
  const ZxProgram *p;
  const ZxFunction *f;
  const unsigned char *given; /* By instruction: the type of its result. */
  unsigned char *results;     /* The same in the body. */
  uint32_t *calls;            /* By instruction: what its call asks for, or 0. */
  uint32_t *coming;           /* By place: how many jumps lead there. */
  unsigned char *now;         /* By register: the type of what it holds, or 0. */
} HostWalk;

static int host_step(HostWalk *w, uint32_t pc) {
  const ZxFunction *f = w->f;
  const ZxInstruction *op = f->code + pc, *callee = NULL;
  const uint32_t *a = op->args;
  uint32_t type = w->given[pc], first, end, types = 0;
  int writes;
  if (!host_operands(op, type, &first, &end, &writes) || end > op->count) {
    return 0;
  }
  if (op->op == ZX_OP_CLEAR) {
    for (uint32_t k = 0; k < a[1] && a[0] + k < f->registers; k++) {
      w->now[a[0] + k] = 0;
    }
  }
  if (op->op == ZX_OP_CALL) {
    callee = host_callee(f, w->coming, pc);
    if (!callee || end - first > ZX_HOST_ARGUMENTS) {
      return 0;
    }
  }
  if (op->op == ZX_OP_DIRECT && !scalar_target(w->p->functions + a[1], end - first)) {
    return 0;
  }
  if (op->op == ZX_OP_RETURN && !scalar_type(f, f->arity)) {
    end = first; /* Nobody uses what it returns. */
  }
  for (uint32_t k = first; k < end; k++) {
    if (a[k] >= f->registers) {
      return 0;
    }
    uint32_t held = w->now[a[k]], expected = host_expects(w->p, f, op, k, type);
    if (held == HOST_RESULT && (op->op == ZX_OP_UNARY || op->op == ZX_OP_TYPED_UNBOX)) {
      uint32_t call = pc;
      while (call && f->code[--call].op == ZX_OP_LINE) {
      }
      held = f->code[call].op == ZX_OP_CALL && f->code[call].args[0] == a[k]
                 ? host_wanted_type(host_wants(f, call))
                 : 0;
    }
    if (!zx01_scalar(held) || (expected && held != expected)) {
      return 0;
    }
    types |= callee ? held << 3 * (k - first) : 0;
  }
  uint32_t holds;
  if (op->op == ZX_OP_NATIVE || (op->op == ZX_OP_TYPED_LOAD && a[1] == ZX_LOAD_VALUE)) {
    type = ZX01_I32;
    holds = HOST_RESULT;
  } else if (callee) {
    uint32_t wants = host_wants(f, pc);
    w->calls[pc] = ZX_HOST_CALL | types << ZX_HOST_TYPES | wants |
                   (callee->op == ZX_OP_NATIVE ? ZX_HOST_NATIVE : 0);
    type = host_wanted_type(wants);
    holds = HOST_RESULT;
  } else {
    type = op->op == ZX_OP_UNARY       ? host_expects(w->p, f, op, 2, 0)
           : op->op == ZX_OP_UNDEFINED ? 0
                                       : type;
    holds = type;
    if (type && !zx01_scalar(type)) {
      return 0;
    }
  }
  w->results[pc] = (unsigned char)type;
  if (writes) {
    if (a[0] >= f->registers) {
      return 0;
    }
    w->now[a[0]] = (unsigned char)holds;
  }
  return 1;
}

/* Hand the types in NOW over to a block. A register that the ways there give different
 * types has none. Returns whether that is news for the block. */
static int host_meet(const HostWalk *w, unsigned char *entry, unsigned char *seen) {
  uint32_t n = w->f->registers;
  if (!*seen) {
    *seen = 1;
    memcpy(entry, w->now, n);
    return 1;
  }
  int news = 0;
  for (uint32_t k = 0; k < n; k++) {
    if (entry[k] && entry[k] != w->now[k]) {
      entry[k] = 0;
      news = 1;
    }
  }
  return news;
}

static void *host_room(size_t count, size_t size) {
  void *room = calloc(count ? count : 1, size);
  if (!room) {
    zx_error("out of memory");
  }
  return room;
}

static int host_walk(HostWalk *w) {
  const ZxFunction *f = w->f;
  uint32_t n = f->registers, blocks = 0, waiting = 0;
  uint32_t *block = host_room(f->length, sizeof *block);
  for (uint32_t pc = 0; pc < f->length; pc++) {
    /* The code behind a branch begins a block as well. */
    int begins = !pc || w->coming[pc] || f->code[pc - 1].op == ZX_OP_BRANCH;
    block[pc] = begins ? blocks++ : UINT32_MAX;
  }
  if ((uint64_t)n * blocks > HOST_ROOM) {
    free(block);
    return 0;
  }
  unsigned char *entry = host_room(blocks, n ? n : 1), *seen = host_room(blocks, 1);
  unsigned char *listed = host_room(blocks, 1);
  uint32_t *work = host_room(blocks, sizeof *work);
  int typed = 1;
  seen[0] = 1;
  work[waiting++] = 0;
  while (typed && waiting) {
    uint32_t pc = work[--waiting], next[2], count = 0;
    listed[block[pc]] = 0;
    memcpy(w->now, entry + (size_t)block[pc] * n, n);
    for (int more = 1; more && typed;) {
      const ZxInstruction *op = f->code + pc;
      typed = host_step(w, pc);
      if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
        next[count++] = op->args[op->op == ZX_OP_BRANCH];
      }
      more = op->op != ZX_OP_JUMP && op->op != ZX_OP_RETURN && ++pc < f->length;
      if (more && block[pc] != UINT32_MAX) {
        next[count++] = pc;
        more = 0;
      }
    }
    while (typed && count--) {
      if (next[count] >= f->length) {
        typed = 0;
        break;
      }
      uint32_t to = block[next[count]];
      if (host_meet(w, entry + (size_t)to * n, seen + to) && !listed[to]) {
        listed[to] = 1;
        work[waiting++] = next[count];
      }
    }
  }
  free(entry);
  free(seen);
  free(listed);
  free(work);
  free(block);
  return typed;
}

/* Where the types of F end and what its calls ask for begins. */
static size_t host_calls_at(const ZxFunction *f) {
  return ((size_t)f->arity + 1 + f->length + 3) / 4 * 4;
}

/* Give F the types of ZxFunction.types if only its calls keep it from having them. */
static void host_types(const ZxProgram *p, ZxFunction *f) {
  int calls = 0;
  if (f->types || f->decoded != ZX_DECODED_TYPES || !f->code || !f->length ||
      f->arity > 64 || !scalar_target(f, f->arity)) {
    return;
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    calls |= f->code[pc].op == ZX_OP_CALL;
  }
  if (!calls) {
    return;
  }
  size_t at = host_calls_at(f);
  unsigned char *types = host_room(at + (size_t)f->length * sizeof(uint32_t), 1);
  for (uint32_t k = 0; k <= f->arity; k++) {
    types[k] = (unsigned char)scalar_type(f, k);
  }
  HostWalk w = {.p = p,
                .f = f,
                .given = (const unsigned char *)(f->code + f->length),
                .results = types + f->arity + 1,
                .calls = (uint32_t *)(void *)(types + at),
                .coming = host_room((size_t)f->length + 1, sizeof *w.coming),
                .now = host_room(f->registers, 1)};
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if (op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) {
      w.coming[op->args[op->op == ZX_OP_BRANCH]]++;
    }
  }
  if (host_walk(&w)) {
    f->types = types;
  } else {
    free(types);
  }
  free(w.coming);
  free(w.now);
}

/* What the call at PC of such a function asks of the runtime. */
static uint32_t host_call(const ZxFunction *f, uint32_t pc) {
  return ((const uint32_t *)(const void *)(f->types + host_calls_at(f)))[pc];
}

static uint32_t host_argument_type(uint32_t call, uint32_t k) {
  return call >> (ZX_HOST_TYPES + 3 * k) & 7;
}
#endif
