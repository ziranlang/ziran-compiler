/* Prepares the functions of an image for the shaders that write machine code. */
#include "x86_plan.h"
#ifdef ZIRAN_GPU
#include "../../zx/heap.h"
#include "../../zx/ops01.h"
#include "../../zx/typed.h"
#include "../codegen/typed_calls.h"
#include "shaders/x86_layout.glsl"
#include <stdlib.h>
#include <string.h>

/* The shaders spell the numbers of the wire format themselves. */
_Static_assert(OP_ADD == ZX01_ADD && OP_SUB == ZX01_SUB && OP_MUL == ZX01_MUL &&
                   OP_SDIV == ZX01_SDIV && OP_UDIV == ZX01_UDIV &&
                   OP_SREM == ZX01_SREM && OP_UREM == ZX01_UREM && OP_DIV == ZX01_DIV &&
                   OP_FREM == ZX01_FREM && OP_BAND == ZX01_BAND && OP_BOR == ZX01_BOR &&
                   OP_XOR == ZX01_XOR && OP_SHL == ZX01_SHL && OP_LSHR == ZX01_LSHR &&
                   OP_ASHR == ZX01_ASHR && OP_NEG == ZX01_NEG &&
                   OP_FLOOR == ZX01_FLOOR && OP_CEIL == ZX01_CEIL &&
                   OP_TRUNC == ZX01_TRUNC && OP_SQRT == ZX01_SQRT,
               "the shaders know the operations by other numbers");
_Static_assert(TYPE_BOOL == ZX01_BOOL && TYPE_I32 == ZX01_I32 && TYPE_I64 == ZX01_I64 &&
                   TYPE_F32 == ZX01_F32 && TYPE_F64 == ZX01_F64,
               "the shaders know the types by other numbers");
_Static_assert(MEMORY_ENTER == ZX_MEMORY_ENTER && MEMORY_LEAVE == ZX_MEMORY_LEAVE &&
                   TAG_VOID == ZX_VOID && TAG_NUMBER == ZX_NUMBER &&
                   TAG_BOOLEAN == ZX_BOOLEAN && TAG_WORD == (uint32_t)ZX_WORD,
               "the shaders know the runtime's values by other numbers");
_Static_assert(offsetof(ZxMemory, base) == 0 && offsetof(ZxMemory, stack) == 8 &&
                   offsetof(ZxMemory, stack_limit) == 12 &&
                   offsetof(ZxMemory, globals) == 32 && sizeof(ZxValue) == 16 &&
                   offsetof(ZxValue, number) == 8,
               "the shaders expect another layout of linear memory");

uint32_t *x86_add(X86Words *list, size_t count) {
  if (list->count + count > list->capacity) {
    list->capacity = 2 * (list->count + count) + 1024;
    list->words = realloc(list->words, list->capacity * sizeof *list->words);
    if (!list->words) {
      zx_error("out of memory");
    }
  }
  uint32_t *words = list->words + list->count;
  list->count += count;
  return words;
}

/* What an item reads and does besides its kind, type and result. */
enum {
  X = 1u << ITEM_OPERANDS_SHIFT,
  Y = 2u << ITEM_OPERANDS_SHIFT,
  Z = 4u << ITEM_OPERANDS_SHIFT,
  CALLS = 1u << ITEM_CALLS_SHIFT
};

uint32_t *x86_add_item(X86Plan *plan, uint32_t kind, uint32_t type, uint32_t result,
                       uint32_t to, uint32_t x, uint32_t y, uint32_t z) {
  uint32_t *words = x86_add(&plan->items, ITEM_WORDS);
  words[ITEM_KIND] = kind | type << ITEM_TYPE_SHIFT | result << ITEM_RESULT_SHIFT;
  words[ITEM_TO] = to;
  words[ITEM_X] = x;
  words[ITEM_Y] = y;
  words[ITEM_Z] = z;
  words[ITEM_FUNCTION] = (uint32_t)(plan->functions.count / FUNCTION_WORDS) - 1;
  words[ITEM_LINE] = plan->line;
  words[ITEM_DATA] = 0;
  return words;
}

/* An operation on registers. OPERANDS says which of X, Y and Z are registers. */
static uint32_t *operation(X86Plan *plan, uint32_t kind, uint32_t detail, uint32_t type,
                           uint32_t result, uint32_t to, uint32_t operands, uint32_t x,
                           uint32_t y, uint32_t z) {
  uint32_t *words = x86_add_item(plan, kind, type, result, to, x, y, z);
  words[ITEM_KIND] |= operands | detail << ITEM_DETAIL_SHIFT;
  return words;
}

uint32_t x86_next(const X86Plan *plan) {
  return (uint32_t)(plan->items.count / ITEM_WORDS);
}

uint32_t x86_wide_data(X86Plan *plan, uint64_t bits) {
  if (plan->data.count % 2) {
    *x86_add(&plan->data, 1) = 0;
  }
  uint32_t *words = x86_add(&plan->data, 2);
  words[0] = (uint32_t)bits;
  words[1] = (uint32_t)(bits >> 32);
  return (uint32_t)((size_t)(words - plan->data.words) * 4);
}

/* ---------- what has machine code ---------- */

static int numeric_global(const ZxProgram *p, uint32_t module, uint32_t slot) {
  const ZxModule *m = &p->modules[module];
  return m->types && m->types[slot] != ZX01_BOOL && zx01_scalar(m->types[slot]);
}

/* Whether operation PC is one on plain numbers. */
static int is_numeric(const ZxProgram *p, const ZxFunction *f, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_NUMBER:
  case ZX_OP_BOOLEAN:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_ARGUMENT:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_ARGUMENT:
  case ZX_OP_MOVE:
  case ZX_OP_I32:
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_COMPARE:
  case ZX_OP_TYPED_CONVERT:
  case ZX_OP_TYPED_SELECT:
  case ZX_OP_JUMP:
  case ZX_OP_BRANCH:
  case ZX_OP_RETURN:
  case ZX_OP_LINE:
  case ZX_OP_CLEAR:
  case ZX_OP_UNDEFINED:
  case ZX_OP_NATIVE: /* These three only with the types of typed_calls.h. */
  case ZX_OP_CALL:
  case ZX_OP_TYPED_UNBOX:
    return 1;
  case ZX_OP_UNARY:
    return a[1] <= 2;
  case ZX_OP_ARITH:
    return a[1] <= 4 || (a[1] >= 6 && a[1] <= 11);
  case ZX_OP_TYPED_LOAD:
    return a[1] <= ZX_LOAD_VALUE;
  case ZX_OP_TYPED_STORE:
    return a[0] < ZX_STORE_VALUE;
  case ZX_OP_TYPED_MEMORY: {
    uint32_t types[3], result;
    if (a[1] > ZX_MEMORY_TRIM) {
      return 0;
    }
    uint32_t count = zx01_memory_shape(a[1], types, &result);
    int dynamic = result == ZX01_DYN;
    for (uint32_t i = 0; i < count; i++) {
      dynamic |= types[i] == ZX01_DYN;
    }
    return !dynamic;
  }
  case ZX_OP_DIRECT:
    return p->functions[a[1]].types ||
           scalar_target(p->functions + a[1], op->count - 2);
  case ZX_OP_GLOBAL_GET:
    return numeric_global(p, a[1], a[2]);
  case ZX_OP_GLOBAL_SET:
    return numeric_global(p, a[0], a[1]);
  default:
    return 0;
  }
}

/* Whether every value in F is a number, so that it needs no frame of the runtime. */
static int all_numbers(const ZxProgram *p, const ZxFunction *f) {
  if (!f->types || f->arity > 64 || f->registers >= 1u << 16) {
    return 0;
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    if (!is_numeric(p, f, pc)) {
      return 0;
    }
  }
  return 1;
}

/* A module's initializer runs once. Interpreting one without a loop costs less than
 * its machine code. */
static int runs_once(const ZxProgram *p, uint32_t id) {
  const ZxFunction *f = p->functions + id;
  if (p->modules[f->module].init != id) {
    return 0;
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    const ZxInstruction *op = f->code + pc;
    if ((op->op == ZX_OP_JUMP || op->op == ZX_OP_BRANCH) &&
        op->args[op->op == ZX_OP_BRANCH] <= pc) {
      return 0;
    }
  }
  return 1;
}

/* NULL when function ID gets machine code. */
static const char *why_not(const ZxProgram *p, uint32_t id,
                           const unsigned char *selected) {
  if (selected) {
    return selected[id] ? NULL : "not in the native profile";
  }
  return runs_once(p, id) ? "a module's start, which runs once" : NULL;
}

static void skip(X86Plan *plan, const char *reason) {
  for (uint32_t i = 0; i < plan->reason_count; i++) {
    if (!strcmp(plan->skipped[i].reason, reason)) {
      plan->skipped[i].functions++;
      return;
    }
  }
  if (plan->reason_count == X86_REASONS) {
    zx_error("too many reasons for functions without machine code");
  }
  plan->skipped[plan->reason_count++] = (X86Skipped){reason, 1};
}

/* ---------- functions of numbers ---------- */

/* A constant and its place in the data that code can read. */
static void constant(X86Plan *plan, uint32_t to, uint32_t type, uint64_t bits) {
  uint32_t *words = x86_add_item(plan, KIND_CONST, type, type, to, (uint32_t)bits,
                                 (uint32_t)(bits >> 32), 0);
  if (type == ZX01_F64) {
    words[ITEM_DATA] = x86_wide_data(plan, bits);
  } else if (type == ZX01_F32) {
    words[ITEM_DATA] = (uint32_t)(plan->data.count * 4);
    *x86_add(&plan->data, 1) = (uint32_t)bits;
  }
}

/* A call is an item for each argument, then one for the call. */
static void call(X86Plan *plan, const uint32_t *a) {
  const ZxFunction *callee = plan->program->functions + a[1];
  int compiled = plan->heads[a[1]] && !plan->dynamic[a[1]];
  uint32_t arity = callee->arity, rest = arity > 2 ? arity - 2 : 0;
  for (uint32_t k = 0; k < arity; k++) {
    /* The runtime takes the first two in registers, and the others from the stack. */
    uint32_t to = compiled ? k : k < 2 ? rest + k : k - 2;
    uint32_t *words = operation(plan, KIND_PASS, 0,
                                compiled ? callee->types[k] : scalar_type(callee, k), 0,
                                NO_REGISTER, X, a[k + 2], to, 0);
    words[ITEM_DATA] = !compiled;
  }
  uint32_t result = compiled ? callee->types[arity] : scalar_type(callee, arity);
  /* Until every function has its place, a call names the function itself. */
  operation(plan, compiled ? KIND_CALL : KIND_BRIDGE, 0, 0, result,
            result ? a[0] : NO_REGISTER, CALLS, 0, arity, a[1]);
  uint32_t *function = plan->functions.words + plan->functions.count - FUNCTION_WORDS;
  if (function[FUNCTION_OUT] < arity) {
    function[FUNCTION_OUT] = arity;
  }
  function[FUNCTION_CALLS] |= compiled;
}

/* A native function by the number of its name, or the function value at an address. */
static void call_host(X86Plan *plan, const ZxFunction *f, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  uint32_t count = op->count - 1, rest = count > 2 ? count - 2 : 0;
  uint32_t asks = host_call(f, pc), result = host_wanted_type(asks & 3);
  for (uint32_t k = 0; k < count; k++) {
    uint32_t type = k ? host_argument_type(asks, k - 1) : ZX01_I32;
    uint32_t *words = operation(plan, KIND_PASS, 0, type, 0, NO_REGISTER, X, a[k + 1],
                                k < 2 ? rest + k : k - 2, 0);
    words[ITEM_DATA] = 1;
  }
  operation(plan, KIND_BRIDGE, 0, 0, result, result ? a[0] : NO_REGISTER, CALLS, 0,
            count, asks);
  uint32_t *function = plan->functions.words + plan->functions.count - FUNCTION_WORDS;
  if (function[FUNCTION_OUT] < count) {
    function[FUNCTION_OUT] = count;
  }
}

static void numeric_operation(X86Plan *plan, const ZxFunction *f, uint32_t pc) {
  const ZxInstruction *op = f->code + pc;
  const uint32_t *a = op->args;
  uint32_t type = f->types[f->arity + 1 + pc];
  switch (op->op) {
  case ZX_OP_NUMBER: {
    uint64_t bits = (uint64_t)a[1] | (uint64_t)a[2] << 32;
    if (type == ZX01_I32) {
      double value;
      memcpy(&value, &bits, sizeof value);
      bits = (uint32_t)value;
    } else if (type != ZX01_F64) {
      zx_error("a constant without a type");
    }
    constant(plan, a[0], type, bits);
    break;
  }
  case ZX_OP_BOOLEAN:
    constant(plan, a[0], ZX01_BOOL, a[1] != 0);
    break;
  case ZX_OP_TYPED_CONST:
    constant(plan, a[0], a[1],
             a[1] == ZX01_I64 || a[1] == ZX01_F64
                 ? (uint64_t)a[2] | (uint64_t)a[3] << 32
                 : a[2]);
    break;
  case ZX_OP_ARGUMENT:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_ARGUMENT:
    type = f->types[a[1]];
    x86_add_item(plan, KIND_ARGUMENT, type, type, a[0], a[1], 0, 0);
    break;
  case ZX_OP_MOVE:
    if (!type) {
      zx_error("a move without a type");
    }
    operation(plan, KIND_MOVE, 0, type, type, a[0], X, a[1], 0, 0);
    break;
  case ZX_OP_I32:
    if (a[1] == ZX01_CONVERT) {
      int whole = a[2] >= 5;
      operation(plan, KIND_CONVERT, a[2], whole ? ZX01_F64 : ZX01_I32,
                whole ? ZX01_I32 : ZX01_F64, a[0], X, a[3], 0, 3);
    } else if (a[1] == ZX01_COMPARE) {
      operation(plan, KIND_COMPARE, a[2], ZX01_I32, ZX01_BOOL, a[0], X | Y, a[3], a[4],
                0);
    } else {
      operation(plan, KIND_INTEGER, a[1], ZX01_I32, ZX01_I32, a[0],
                a[1] == ZX01_NEG ? X : X | Y, a[3], a[4], 0);
    }
    break;
  case ZX_OP_TYPED: {
    int one = a[2] == ZX01_NEG || (a[2] >= ZX01_FLOOR && a[2] <= ZX01_SQRT);
    int calls = a[2] == ZX01_FREM || (a[2] >= ZX01_FLOOR && a[2] <= ZX01_TRUNC);
    operation(plan, a[1] == ZX01_F32 || a[1] == ZX01_F64 ? KIND_FLOAT : KIND_INTEGER,
              a[2], a[1], a[1], a[0], (one ? X : X | Y) | (calls ? CALLS : 0), a[3],
              a[4], 0);
    break;
  }
  case ZX_OP_TYPED_COMPARE:
    operation(plan, KIND_COMPARE, a[2], a[1], ZX01_BOOL, a[0], X | Y, a[3], a[4], 0);
    break;
  case ZX_OP_TYPED_CONVERT:
    operation(plan, KIND_CONVERT, a[1], a[2], a[3], a[0], X, a[4], 0, 4);
    break;
  case ZX_OP_TYPED_SELECT:
    operation(plan, KIND_SELECT, 0, ZX01_BOOL, type, a[0], X | Y | Z, a[1], a[2], a[3]);
    break;
  case ZX_OP_ARITH: {
    static const unsigned char operations[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV,
                                               ZX01_FREM};
    static const unsigned char predicates[] = {0, 1, 10, 11, 12, 13};
    if (a[1] <= 4) {
      operation(plan, KIND_FLOAT, operations[a[1]], ZX01_F64, ZX01_F64, a[0],
                X | Y | (a[1] == 4 ? CALLS : 0), a[2], a[3], 0);
    } else {
      operation(plan, KIND_COMPARE, predicates[a[1] - 6], ZX01_F64, ZX01_BOOL, a[0],
                X | Y, a[2], a[3], 0);
    }
    break;
  }
  case ZX_OP_UNARY:
    if (a[1] == 0) {
      operation(plan, KIND_NOT, 0, ZX01_BOOL, ZX01_BOOL, a[0], X, a[2], 0, 0);
    } else if (a[1] == 1) {
      operation(plan, KIND_FLOAT, ZX01_NEG, ZX01_F64, ZX01_F64, a[0], X, a[2], 0, 0);
    } else {
      operation(plan, KIND_MOVE, 0, ZX01_F64, ZX01_F64, a[0], X, a[2], 0, 0);
    }
    break;
  case ZX_OP_GLOBAL_GET:
    x86_add_item(plan, KIND_GLOBAL_GET, type, type, a[0], 0, a[1], a[2]);
    break;
  case ZX_OP_GLOBAL_SET:
    operation(plan, KIND_GLOBAL_SET, 0, plan->program->modules[a[0]].types[a[1]], 0,
              NO_REGISTER, X, a[2], a[0], a[1]);
    break;
  case ZX_OP_TYPED_UNBOX:
    operation(plan, KIND_MOVE, 0, a[1], a[1], a[0], X, a[2], 0, 0);
    break;
  case ZX_OP_NATIVE:
    constant(plan, a[0], ZX01_I32, a[1]);
    break;
  case ZX_OP_CALL:
    call_host(plan, f, pc);
    break;
  case ZX_OP_TYPED_LOAD:
    if (a[1] == ZX_LOAD_VALUE) {
      /* A function: the call that follows reads it at this address. */
      operation(plan, KIND_MOVE, 0, ZX01_I32, ZX01_I32, a[0], X, a[2], 0, 0);
      break;
    }
    operation(plan, KIND_LOAD, a[1], ZX01_I32, zx01_load_type(a[1]), a[0], X, a[2], 0,
              0);
    break;
  case ZX_OP_TYPED_STORE:
    operation(plan, KIND_STORE, a[0], zx01_store_type(a[0]), 0, NO_REGISTER, X | Y,
              a[1], a[2], 0);
    break;
  case ZX_OP_TYPED_MEMORY: {
    uint32_t types[3], result, count = zx01_memory_shape(a[1], types, &result);
    /* Most frames are made without a call. */
    int calls = a[1] != ZX_MEMORY_LEAVE && a[1] != ZX_MEMORY_ENTER;
    operation(plan, KIND_MEMORY, a[1], ZX01_I32, result, result ? a[0] : NO_REGISTER,
              (count > 0 ? X : 0) | (count > 1 ? Y : 0) | (count > 2 ? Z : 0) |
                  (calls ? CALLS : 0),
              a[2], a[3], a[4]);
    break;
  }
  case ZX_OP_DIRECT:
    call(plan, a);
    break;
  case ZX_OP_JUMP:
    x86_add_item(plan, KIND_JUMP, 0, 0, NO_REGISTER, 0, 0, a[0]);
    break;
  case ZX_OP_BRANCH:
    operation(plan, KIND_BRANCH, 0, ZX01_BOOL, 0, NO_REGISTER, X, a[0], 0, a[1]);
    break;
  case ZX_OP_RETURN:
    type = f->types[f->arity];
    operation(plan, KIND_RETURN, 0, type, 0, NO_REGISTER, type ? X : 0, a[0], 0, 0);
    break;
  default: /* Lines and cleared registers matter only to a frame of the runtime. */
    break;
  }
}

uint32_t x86_line_of(const ZxFunction *f, uint32_t pc) {
  return f->code[pc].op == ZX_OP_LINE ? f->code[pc].args[0]
         : f->code_lines              ? f->code_lines[pc]
                                      : 0;
}

static void numeric_function(X86Plan *plan, uint32_t id) {
  const ZxFunction *f = plan->program->functions + id;
  uint32_t *function = x86_add(&plan->functions, FUNCTION_WORDS);
  function[FUNCTION_REGISTERS] = f->registers;
  function[FUNCTION_BASE] = plan->register_count;
  function[FUNCTION_ARITY] = f->arity;
  function[FUNCTION_OUT] = 0;
  function[FUNCTION_RESULT] = f->types[f->arity];
  function[FUNCTION_ID] = id;
  function[FUNCTION_CALLS] = 0;
  plan->register_count += f->registers;

  /* The first line there is, for a call that nests too deep. */
  plan->line = 0;
  for (uint32_t pc = 0; pc < f->length && !plan->line; pc++) {
    plan->line = x86_line_of(f, pc);
  }
  x86_add_item(plan, KIND_ENTRY, 0, 0, NO_REGISTER, 0, 0, 0);
  for (uint32_t k = 0; k < f->arity; k++) {
    x86_add_item(plan, KIND_TAKE, f->types[k], 0, NO_REGISTER, k, 0, 0);
  }
  x86_add_item(plan, KIND_ENTERED, f->types[f->arity], 0, NO_REGISTER, 0, 0, 0);
  function[FUNCTION_HEAD] = x86_next(plan);
  x86_add_item(plan, KIND_HEAD, 0, 0, NO_REGISTER, 0, 0, 0);

  uint32_t first = x86_next(plan);
  uint32_t *places = malloc((f->length + (size_t)1) * sizeof *places);
  if (!places) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    uint32_t line = x86_line_of(f, pc);
    plan->line = line ? line : plan->line;
    places[pc] = x86_next(plan);
    numeric_operation(plan, f, pc);
  }
  places[f->length] = x86_next(plan);
  x86_add_item(plan, KIND_TAIL, 0, 0, NO_REGISTER, 0, 0, 0);
  for (uint32_t i = first; i < places[f->length]; i++) {
    uint32_t *words = plan->items.words + i * (size_t)ITEM_WORDS;
    uint32_t kind = words[ITEM_KIND] & 255;
    if (kind == KIND_JUMP || kind == KIND_BRANCH) {
      words[ITEM_Z] = places[words[ITEM_Z]];
    }
  }
  free(places);
}

X86Plan *x86_plan(const ZxProgram *p, const unsigned char *selected) {
  X86Plan *plan = calloc(1, sizeof *plan);
  if (!plan) {
    zx_error("out of memory");
  }
  plan->program = p;
  plan->heads = calloc(p->function_count + (size_t)1, sizeof *plan->heads);
  plan->dynamic = calloc(p->function_count + (size_t)1, 1);
  if (!plan->heads || !plan->dynamic) {
    zx_error("out of memory");
  }
  uint32_t count = 0;
  for (uint32_t id = 0; id < p->function_count; id++) {
    const char *reason = why_not(p, id, selected);
    if (reason) {
      skip(plan, reason);
    } else {
      plan->heads[id] = ++count;
      host_types(p, p->functions + id);
      plan->dynamic[id] = !all_numbers(p, p->functions + id);
    }
  }
  for (uint32_t id = 0; id < p->function_count; id++) {
    if (plan->dynamic[id]) {
      x86_dynamic_function(plan, id);
    } else if (plan->heads[id]) {
      numeric_function(plan, id);
    }
  }
  /* Now every function has its place. */
  for (size_t i = 0; i < plan->items.count; i += ITEM_WORDS) {
    uint32_t *words = plan->items.words + i;
    if ((words[ITEM_KIND] & 255) == KIND_CALL) {
      uint32_t callee = plan->heads[words[ITEM_Z]] - 1;
      words[ITEM_Z] = plan->functions.words[callee * FUNCTION_WORDS + FUNCTION_HEAD];
    }
  }
  while (plan->data.count % 4) {
    *x86_add(&plan->data, 1) = 0;
  }
  return plan;
}

void x86_plan_free(X86Plan *plan) {
  if (plan) {
    free(plan->items.words);
    free(plan->functions.words);
    free(plan->data.words);
    free(plan->heads);
    free(plan->dynamic);
    free(plan);
  }
}

/* The section holds constants, a jump to each runtime function, the data and the code.
 */
uint32_t x86_data_base(void) {
  return CODE_HELPERS + HELPER_BYTES * HELPER_COUNT;
}

uint32_t x86_code_base(const X86Plan *plan) {
  return x86_data_base() + (uint32_t)(plan->data.count * 4);
}

void x86_code_free(X86Code *code) {
  free(code->words);
  free(code->entries);
  *code = (X86Code){0};
}

static int more_functions(const void *a, const void *b) {
  uint32_t x = ((const X86Skipped *)a)->functions,
           y = ((const X86Skipped *)b)->functions;
  return (x < y) - (x > y);
}

void x86_report(FILE *out, const X86Plan *plan) {
  uint32_t all = plan->program->function_count;
  uint32_t done = (uint32_t)(plan->functions.count / FUNCTION_WORDS), dynamic = 0;
  for (uint32_t id = 0; id < all; id++) {
    dynamic += plan->dynamic[id];
  }
  X86Skipped skipped[X86_REASONS];
  memcpy(skipped, plan->skipped, sizeof skipped);
  qsort(skipped, plan->reason_count, sizeof *skipped, more_functions);
  fprintf(out, "gpu: machine code for %u of %u functions, %u only with numbers\n", done,
          all, done - dynamic);
  if (all > done) {
    fprintf(out, "gpu: %u functions stay interpreted:\n", all - done);
  }
  for (uint32_t i = 0; i < plan->reason_count; i++) {
    fprintf(out, "gpu: %6u  %s\n", skipped[i].functions, skipped[i].reason);
  }
}
#else
typedef int x86_unused;
#endif
