#ifndef ZIRAN_COMPILER_VALUE_FLOW_H
#define ZIRAN_COMPILER_VALUE_FLOW_H

/* A frame local that no closure and no debug hook can observe is an ordinary
 * value. Give it a register of its own so it flows between blocks like any
 * other value, including as a typed block parameter. Fixed positional
 * parameters enter those registers at the top of the body. */
typedef struct {
  ZxFunction fn;
  ZxInstruction *code;
  uint32_t *words;
} Promoted;

static const ZxFunction *promote_locals(const ZxFunction *f, int pack, Promoted *out) {
  if (!f->locals || !f->length || f->signature) {
    return f;
  }
  for (uint32_t k = 0; k < f->arity; k++) {
    if (typed_parameter(f, k)) {
      return f;
    }
  }
  unsigned char *keep = calloc(f->locals, 1);
  uint32_t *slot = slots(f->locals);
  if (!keep) {
    zx_error("out of memory");
  }
  int used = 0;
  size_t words = 0;
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = &f->code[i];
    words += op->count;
    switch (op->op) {
    case ZX_OP_CELL_LOCAL:
      if (op->args[1] >= f->locals) {
        zx_error("ZX01 invalid local capture");
      }
      keep[op->args[1]] = 1;
      break;
    case ZX_OP_LOCAL_GET:
      used |= op->args[1] < f->locals;
      break;
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW:
      used |= op->args[0] < f->locals;
      break;
    default:
      break;
    }
  }
  uint32_t promoted = 0, prologue = 0;
  for (uint32_t k = 0; used && k < f->locals; k++) {
    if (!keep[k] && (k >= f->arity || !pack)) {
      slot[k] = f->registers + promoted++;
      prologue += k < f->arity;
    } else {
      slot[k] = NONE;
    }
  }
  free(keep);
  if (!promoted) {
    free(slot);
    return f;
  }
  if (f->registers > UINT32_MAX - promoted || f->length > UINT32_MAX - prologue) {
    zx_error("ZX01 function too large");
  }
  out->fn = *f;
  out->fn.registers = f->registers + promoted;
  out->fn.length = f->length + prologue;
  out->code = calloc(out->fn.length, sizeof *out->code);
  out->words = calloc(words + 2 * (size_t)prologue + 1, sizeof *out->words);
  if (!out->code || !out->words) {
    zx_error("out of memory");
  }
  uint32_t *next = out->words, at = 0;
  for (uint32_t k = 0; k < f->arity; k++) {
    if (slot[k] != NONE) {
      next[0] = slot[k];
      next[1] = k;
      out->code[at++] = (ZxInstruction){ZX_OP_ARGUMENT, 2, next};
      next += 2;
    }
  }
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = &f->code[i];
    ZxInstruction *copy = &out->code[prologue + i];
    *copy = (ZxInstruction){op->op, op->count, next};
    if (op->count) {
      memcpy(next, op->args, op->count * sizeof *next);
    }
    next += op->count;
    uint32_t *a = copy->args;
    switch (op->op) {
    case ZX_OP_JUMP:
      a[0] += prologue;
      break;
    case ZX_OP_BRANCH:
      a[1] += prologue;
      break;
    case ZX_OP_LOCAL_GET:
      if (a[1] < f->locals && slot[a[1]] != NONE) {
        copy->op = ZX_OP_MOVE;
        a[1] = slot[a[1]];
      }
      break;
    case ZX_OP_LOCAL_SET:
    case ZX_OP_LOCAL_NEW:
      if (a[0] < f->locals && slot[a[0]] != NONE) {
        copy->op = ZX_OP_MOVE;
        a[0] = slot[a[0]];
      }
      break;
    default:
      break;
    }
  }
  free(slot);
  out->fn.code = out->code;
  return &out->fn;
}

static uint32_t parameter(const ZxFunction *fn, uint32_t k);

/* A Number that is the signed or the unsigned reading of a word on every path
 * enters a block as that i32. A constant below 2^31 is both. These states exist
 * only during the analysis, next to the portable types. */
enum { FLOW_SIGNED = 0x40, FLOW_UNSIGNED = 0x41, FLOW_WORD = 0x42 };

static int flow_word(uint32_t state) {
  return state >= FLOW_SIGNED && state <= FLOW_WORD;
}

static int flow_number(uint32_t state) {
  return state == ZX01_F64 || flow_word(state);
}

/* Zero is a path without the register and 0xff a dynamic value. */
static unsigned char merge_states(uint32_t x, uint32_t y) {
  if (x == y || !y) {
    return (unsigned char)x;
  }
  if (!x) {
    return (unsigned char)y;
  }
  if (!flow_number(x) || !flow_number(y)) {
    return 0xff;
  }
  return (unsigned char)(x == FLOW_WORD ? y : y == FLOW_WORD ? x : ZX01_F64);
}

static uint32_t constant_state(const uint32_t *words) {
  uint64_t bits = (uint64_t)words[1] << 32 | words[0];
  double x;
  memcpy(&x, &bits, sizeof x);
  if ((x == 0 && signbit(x)) || !(x >= INT32_MIN && x <= UINT32_MAX) || x != floor(x)) {
    return ZX01_F64;
  }
  return x < 0 ? FLOW_SIGNED : x <= INT32_MAX ? FLOW_WORD : FLOW_UNSIGNED;
}

/* The f64 or bool result a dynamic-language operation proves from its own
 * semantics or from its inputs' proofs, or ZX01_DYN. lower_function emits
 * exactly these as typed values, so a proof never outlives its value. */
static uint32_t inferred_type(const Lower *l, const ZxInstruction *op,
                              const unsigned char *state) {
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_NUMBER:
    return constant_state(a + 1);
  case ZX_OP_BOOLEAN:
    return ZX01_BOOL;
  case ZX_OP_ARGUMENT:
    if (!l->pack && a[1] < l->fn->arity) {
      /* GCC 14.2 inverts `x == 7 || x == 1 ? x : 8` at -O2. */
      switch (parameter(l->fn, a[1])) {
      case ZX01_F64:
        return ZX01_F64;
      case ZX01_BOOL:
        return ZX01_BOOL;
      default:
        return ZX01_DYN;
      }
    }
    return ZX01_DYN;
  case ZX_OP_ARITH:
    /* Identity gives bool, and so does an order unless a function takes over.
     * + can join text and the other arithmetic can produce BigInt, so they
     * need both inputs proved. The bitwise operations read the words of two
     * proved Numbers; an exponent stays a dynamic value. */
    if (a[1] >= 6 && a[1] <= 11 &&
        (op->count == 4 || a[1] <= 7 ||
         (flow_number(state[a[2]]) && flow_number(state[a[3]])))) {
      return ZX01_BOOL;
    }
    if (!flow_number(state[a[2]]) || !flow_number(state[a[3]])) {
      return ZX01_DYN;
    }
    if (a[1] >= 12 && a[1] <= 17) {
      return a[1] == 17 ? FLOW_UNSIGNED
             : a[1] == 12 && (state[a[2]] == FLOW_WORD || state[a[3]] == FLOW_WORD)
                 ? FLOW_WORD
                 : FLOW_SIGNED;
    }
    return a[1] <= 4 ? ZX01_F64 : ZX01_DYN;
  case ZX_OP_UNARY:
    /* not is bool and plus without a function takes only numbers. Minus can
     * negate a BigInt, so it needs its input proved. */
    return a[1] == 0                                                 ? ZX01_BOOL
           : a[1] == 2 && flow_number(state[a[2]])                   ? state[a[2]]
           : a[1] == 2 && op->count == 3                             ? ZX01_F64
           : a[1] == 1 && flow_number(state[a[2]])                   ? ZX01_F64
           : a[1] == 3 && flow_number(state[a[2]]) ? FLOW_SIGNED
                                                                     : ZX01_DYN;
  default:
    return ZX01_DYN;
  }
}
#endif
