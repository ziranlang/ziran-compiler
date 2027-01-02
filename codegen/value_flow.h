#ifndef ZIRAN_COMPILER_VALUE_FLOW_H
#define ZIRAN_COMPILER_VALUE_FLOW_H

/* A frame local that no closure and no debug hook can observe is an ordinary
 * value. Give it a register of its own so it flows between blocks like any
 * other value, including as a typed block parameter. Fixed positional
 * parameters enter those registers at the top of the body. */
typedef struct {
  ZxFunction fn;
  ZxInstruction *code;
  uint32_t *words, *lines;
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
  if (f->code_lines) {
    out->lines = calloc(out->fn.length, sizeof *out->lines);
    if (!out->lines) {
      zx_error("out of memory");
    }
    memcpy(out->lines + prologue, f->code_lines, f->length * sizeof *out->lines);
    out->fn.code_lines = out->lines;
  }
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
    if (a[1] == NUMERIC_PRODUCT) {
      return FLOW_SIGNED;
    }
    if (a[1] >= NUMERIC) {
      uint32_t both = merge_states(state[a[2]], state[a[3]]);
      return flow_word(both) ? both : ZX01_F64;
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
    if (l->counters && l->counters[op - l->fn->code]) {
      return l->counters[op - l->fn->code];
    }
    return a[1] <= 4 ? ZX01_F64 : ZX01_DYN;
  case ZX_OP_UNARY:
    if (a[1] >= NUMERIC) {
      return a[1] == NUMERIC_ZEROS                                   ? FLOW_WORD
             : a[1] == NUMERIC_INTEGER || a[1] == NUMERIC_FLOAT_BITS ? FLOW_SIGNED
             : (a[1] <= NUMERIC_TRUNC || a[1] == NUMERIC_ROUND) &&
                     flow_word(state[a[2]])
                 ? state[a[2]]
                 : ZX01_F64;
    }
    /* not is bool and plus without a function takes only numbers. Minus can
     * negate a BigInt, so it needs its input proved. */
    return a[1] == 0                               ? ZX01_BOOL
           : a[1] == 2 && flow_number(state[a[2]]) ? state[a[2]]
           : a[1] == 2 && op->count == 3           ? ZX01_F64
           : a[1] == 1 && flow_number(state[a[2]]) ? ZX01_F64
           : a[1] == 3 && flow_number(state[a[2]]) ? FLOW_SIGNED
                                                   : ZX01_DYN;
  default:
    return ZX01_DYN;
  }
}

/* Counters. A register that only ever holds integer constants and sums or
 * differences of such registers has an exact integer range. Interval analysis
 * over the blocks gives it: refined on the true and false edges of an order
 * test, widened at a block entry that keeps growing, then narrowed again.
 * `for (let i = 0; i < 1000; i++)` makes i a word on every path, exactly,
 * without assuming anything about how often a loop runs. A register that can
 * be read before its first write holds undefined and has no range.
 *
 * The result holds the word state of the value each instruction defines, by
 * instruction, or is NULL when no register qualifies. */
#define COUNTER_INFINITY ((int64_t)1 << 60)
#define COUNTER_CELLS ((size_t)1 << 20)

typedef struct {
  int64_t lo, hi; /* lo > hi: no value reaches here */
  int undefined;  /* some path reaches here before the first write */
} CounterRange;

static const CounterRange counter_none = {1, 0, 0};

static int counter_constant(const ZxInstruction *op, int64_t *value) {
  if (op->op != ZX_OP_NUMBER) {
    return 0;
  }
  uint64_t bits = (uint64_t)op->args[2] << 32 | op->args[1];
  double x;
  memcpy(&x, &bits, sizeof x);
  if (!(x >= -(double)UINT32_MAX && x <= (double)UINT32_MAX) || x != floor(x) ||
      (x == 0 && signbit(x))) {
    return 0;
  }
  *value = (int64_t)x;
  return 1;
}

static int64_t counter_clamp(int64_t x) {
  return x > COUNTER_INFINITY    ? COUNTER_INFINITY
         : x < -COUNTER_INFINITY ? -COUNTER_INFINITY
                                 : x;
}

static CounterRange counter_join(CounterRange a, CounterRange b) {
  int undefined = a.undefined || b.undefined;
  /* No value has one spelling, or two of them could go round a loop forever. */
  if (a.lo > a.hi && b.lo > b.hi) {
    return (CounterRange){1, 0, undefined};
  }
  if (a.lo > a.hi) {
    b.undefined = undefined;
    return b;
  }
  if (b.lo > b.hi) {
    a.undefined = undefined;
    return a;
  }
  return (CounterRange){a.lo < b.lo ? a.lo : b.lo, a.hi > b.hi ? a.hi : b.hi,
                        undefined};
}

/* Registers whose every definition is an integer constant, a copy of another
 * such register, + or - of two of them, or undefined, as a binding has before
 * its declaration runs. */
static unsigned char *counter_candidates(const ZxFunction *f) {
  unsigned char *candidate = malloc(f->registers + 1);
  if (!candidate) {
    zx_error("out of memory");
  }
  memset(candidate, 1, f->registers + 1);
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t pc = 0; pc < f->length; pc++) {
      const ZxInstruction *op = &f->code[pc];
      const uint32_t *a = op->args;
      int64_t constant;
      if (!defines_register(op->op) || !candidate[a[0]]) {
        continue;
      }
      if (!counter_constant(op, &constant) && op->op != ZX_OP_UNDEFINED &&
          !(op->op == ZX_OP_MOVE && candidate[a[1]]) &&
          !(op->op == ZX_OP_ARITH && (a[1] == 0 || a[1] == 1) && candidate[a[2]] &&
            candidate[a[3]])) {
        candidate[a[0]] = 0;
        changed = 1;
      }
    }
  }
  return candidate;
}

static CounterRange counter_value(const ZxInstruction *op, const CounterRange *range,
                                  const uint32_t *column) {
  const uint32_t *a = op->args;
  int64_t constant;
  if (counter_constant(op, &constant)) {
    return (CounterRange){constant, constant, 0};
  }
  if (op->op == ZX_OP_UNDEFINED) {
    return (CounterRange){1, 0, 1};
  }
  if (op->op == ZX_OP_MOVE) {
    return range[column[a[1]]];
  }
  CounterRange x = range[column[a[2]]], y = range[column[a[3]]];
  if (x.lo > x.hi || y.lo > y.hi) {
    return (CounterRange){1, 0, x.undefined || y.undefined};
  }
  return a[1] == 0
             ? (CounterRange){counter_clamp(x.lo + y.lo), counter_clamp(x.hi + y.hi),
                              x.undefined || y.undefined}
             : (CounterRange){counter_clamp(x.lo - y.hi), counter_clamp(x.hi - y.lo),
                              x.undefined || y.undefined};
}

/* The values of x that pass `x op y`, or fail it when truth is 0. */
static CounterRange counter_refine(CounterRange x, uint32_t selector, CounterRange y,
                                   int truth) {
  if (x.lo > x.hi || y.lo > y.hi || x.undefined || y.undefined) {
    return x;
  }
  if (!truth) {
    selector = selector == 8 ? 11 : selector == 9 ? 10 : selector == 10 ? 9 : 8;
  }
  if (selector == 8 && y.hi - 1 < x.hi) {
    x.hi = y.hi - 1;
  } else if (selector == 9 && y.hi < x.hi) {
    x.hi = y.hi;
  } else if (selector == 10 && y.lo + 1 > x.lo) {
    x.lo = y.lo + 1;
  } else if (selector == 11 && y.lo > x.lo) {
    x.lo = y.lo;
  }
  return x;
}

typedef struct {
  const ZxFunction *f;
  const uint32_t *blocks, *end, *start;
  uint32_t count;
  size_t width;
  const uint32_t *column, *reg;
} CounterFlow;

/* One pass over every reached block with the entry ranges `in`. It joins what
 * leaves each block into `out`, and records each defined value in `results`
 * when that is given. */
static void counter_pass(const CounterFlow *c, const CounterRange *in,
                         CounterRange *out, const unsigned char *reached,
                         unsigned char *reaches, CounterRange *results) {
  const ZxFunction *f = c->f;
  const uint32_t *column = c->column;
  size_t registers = (size_t)f->registers + 1;
  CounterRange *range = malloc(c->width * sizeof *range);
  /* copy[r] is the register r was copied from in this block, while neither
   * has been written again; version[r] counts the writes of r. */
  CounterRange *scratch = malloc(c->width * sizeof *scratch);
  uint32_t *copy = malloc(registers * sizeof *copy);
  uint32_t *copied = malloc(registers * sizeof *copied);
  uint32_t *version = calloc(registers, sizeof *version);
  if (!range || !scratch || !copy || !copied || !version) {
    zx_error("out of memory");
  }
  for (uint32_t b = 1; b <= c->count; b++) {
    if (!reached[b]) {
      continue;
    }
    memcpy(range, in + b * c->width, c->width * sizeof *range);
    for (size_t r = 0; r < registers; r++) {
      copy[r] = NONE;
    }
    uint32_t compare = NONE;
    for (uint32_t pc = c->start[b]; pc <= c->end[b]; pc++) {
      const ZxInstruction *op = &f->code[pc];
      if (op->op == ZX_OP_CLEAR) {
        for (uint32_t r = 0; r < op->args[1]; r++) {
          uint32_t i = column[op->args[0] + r];
          if (i != NONE) {
            range[i] = (CounterRange){1, 0, 1};
          }
        }
        compare = NONE;
        continue;
      }
      if (!defines_register(op->op)) {
        continue;
      }
      uint32_t target = op->args[0];
      if (compare != NONE) {
        const uint32_t *t = f->code[compare].args;
        if (target == t[0] || target == t[2] || target == t[3]) {
          compare = NONE;
        }
      }
      version[target]++;
      copy[target] = NONE;
      if (op->op == ZX_OP_MOVE && column[op->args[1]] != NONE) {
        copy[target] = op->args[1];
        copied[target] = version[op->args[1]];
      }
      if (column[target] != NONE) {
        range[column[target]] = counter_value(op, range, column);
        if (results) {
          results[pc] = range[column[target]];
        }
      }
      if (op->op == ZX_OP_ARITH && op->args[1] >= 8 && op->args[1] <= 11 &&
          column[op->args[2]] != NONE) {
        compare = pc;
      }
    }
    const ZxInstruction *last = &f->code[c->end[b]];
    uint32_t next[2] = {0, 0};
    if (last->op == ZX_OP_JUMP) {
      next[0] = c->blocks[last->args[0]];
    } else if (last->op == ZX_OP_BRANCH) {
      next[0] = c->blocks[c->end[b] + 1];
      next[1] = c->blocks[last->args[1]];
      if (compare != NONE && f->code[compare].args[0] != last->args[0]) {
        compare = NONE;
      }
    } else if (!ends_block(last->op)) {
      next[0] = c->blocks[c->end[b] + 1];
      compare = NONE;
    } else {
      compare = NONE;
    }
    for (int k = 0; k < 2; k++) {
      uint32_t t = next[k];
      if (!t || t == NONE) {
        continue;
      }
      reaches[t] = 1;
      CounterRange *target = out + t * c->width;
      CounterRange *edge = range;
      if (compare != NONE) {
        /* The tested register and every live copy of the same value. */
        const uint32_t *a = f->code[compare].args;
        uint32_t x = a[2];
        while (copy[x] != NONE && copied[x] == version[copy[x]]) {
          x = copy[x];
        }
        CounterRange bound = column[a[3]] != NONE ? range[column[a[3]]] : counter_none;
        edge = scratch;
        memcpy(edge, range, c->width * sizeof *edge);
        for (size_t r = 0; r < c->width; r++) {
          uint32_t y = c->reg[r];
          while (y != x && copy[y] != NONE && copied[y] == version[copy[y]]) {
            y = copy[y];
          }
          if (y == x) {
            edge[r] = counter_refine(range[r], a[1], bound, !k);
          }
        }
      }
      for (size_t r = 0; r < c->width; r++) {
        target[r] = counter_join(target[r], edge[r]);
      }
    }
  }
  free(range);
  free(scratch);
  free(copy);
  free(copied);
  free(version);
}

static unsigned char *counter_words(const ZxFunction *f, const uint32_t *blocks,
                                    uint32_t count, const uint32_t *end) {
  if (!f->length || !count) {
    return NULL;
  }
  unsigned char *candidate = counter_candidates(f);
  size_t width = (size_t)f->registers + 1, cells = (count + 1) * width;
  int any = 0;
  for (uint32_t pc = 0; pc < f->length; pc++) {
    any |= f->code[pc].op == ZX_OP_ARITH && candidate[f->code[pc].args[0]];
  }
  /* Module code can have many registers and blocks, but no loop to speed up. */
  if (!any || cells > COUNTER_CELLS) {
    free(candidate);
    return NULL;
  }
  /* Keep admission in original register units. Only candidates contribute to
   * joins, and their move and arithmetic inputs are candidates by closure.
   * Alias chains still use register numbers, including noncandidate writes. */
  uint32_t *column = malloc(2 * width * sizeof *column);
  if (!column) {
    zx_error("out of memory");
  }
  uint32_t *reg = column + width;
  width = 0;
  for (uint32_t r = 0; r < f->registers; r++) {
    column[r] = NONE;
    if (candidate[r]) {
      column[r] = width;
      reg[width++] = r;
    }
  }
  column[f->registers] = NONE;
  free(candidate);
  cells = (count + 1) * width;
  uint32_t *start = calloc(count + 1, sizeof *start);
  unsigned char *reached = calloc(count + 1, 1), *reaches = calloc(count + 1, 1);
  unsigned *grown = calloc(cells, sizeof *grown);
  CounterRange *in = malloc(cells * sizeof *in), *out = malloc(cells * sizeof *out);
  CounterRange *results = malloc((f->length + 1) * sizeof *results);
  if (!start || !reached || !reaches || !grown || !in || !out || !results) {
    zx_error("out of memory");
  }
  for (uint32_t i = 0; i < f->length; i++) {
    if (blocks[i] && blocks[i] != NONE) {
      start[blocks[i]] = i;
    }
  }
  for (size_t i = 0; i < cells; i++) {
    in[i] = counter_none;
  }
  for (uint32_t i = 0; i <= f->length; i++) {
    results[i] = counter_none;
  }
  CounterFlow flow = {f, blocks, end, start, count, width, column, reg};
  /* The entry block sees every register before its first write. */
  CounterRange *first = malloc(width * sizeof *first);
  if (!first) {
    zx_error("out of memory");
  }
  for (size_t r = 0; r < width; r++) {
    first[r] = (CounterRange){1, 0, 1};
  }
  memcpy(in + width, first, width * sizeof *first);
  reached[1] = 1;
  /* Only changed entries can add information. Keep synchronous rounds:
   * widening depends on how many times an entry grew, so propagating a
   * change immediately within the same round could change the image.
   * Contributions from unchanged predecessors are already joined into in. */
  unsigned char *active = calloc(count + 1, 1);
  if (!active) {
    zx_error("out of memory");
  }
  active[1] = 1;
  for (size_t i = 0; i < cells; i++) {
    out[i] = counter_none;
  }
  for (int changed = 1; changed;) {
    changed = 0;
    memset(reaches, 0, count + 1);
    counter_pass(&flow, in, out, active, reaches, NULL);
    memset(active, 0, count + 1);
    for (uint32_t b = 2; b <= count; b++) {
      if (!reaches[b]) {
        continue;
      }
      active[b] = !reached[b];
      reached[b] = 1;
      for (size_t r = 0; r < width; r++) {
        size_t i = b * width + r;
        CounterRange merged = counter_join(in[i], out[i]);
        out[i] = counter_none;
        if (merged.lo == in[i].lo && merged.hi == in[i].hi &&
            merged.undefined == in[i].undefined) {
          continue;
        }
        if (in[i].lo <= in[i].hi && ++grown[i] > 2) {
          if (merged.hi > in[i].hi) {
            merged.hi = COUNTER_INFINITY;
          }
          if (merged.lo < in[i].lo) {
            merged.lo = -COUNTER_INFINITY;
          }
        }
        in[i] = merged;
        active[b] = 1;
      }
      changed |= active[b];
    }
  }
  free(active);
  /* Descend: what the blocks give with sound entries is sound and no wider.
   * Each step can narrow one more block of a loop, so repeat a few times.
   * Then record every defined value under the narrowed entries. */
  for (int step = 0; step < 16; step++) {
    for (size_t i = 0; i < cells; i++) {
      out[i] = counter_none;
    }
    counter_pass(&flow, in, out, reached, reaches, NULL);
    memcpy(out + width, first, width * sizeof *first);
    int same = 1;
    for (size_t i = 0; i < cells && same; i++) {
      same = out[i].lo == in[i].lo && out[i].hi == in[i].hi &&
             out[i].undefined == in[i].undefined;
    }
    CounterRange *swap = in;
    in = out;
    out = swap;
    if (same) {
      break;
    }
  }
  for (size_t i = 0; i < cells; i++) {
    out[i] = counter_none;
  }
  counter_pass(&flow, in, out, reached, reaches, results);
  unsigned char *words = calloc(f->length + 1, 1);
  if (!words) {
    zx_error("out of memory");
  }
  for (uint32_t pc = 0; pc < f->length; pc++) {
    CounterRange v = results[pc];
    if (v.lo > v.hi || v.undefined) {
      continue;
    }
    words[pc] = v.lo >= 0 && v.hi <= INT32_MAX             ? FLOW_WORD
                : v.lo >= INT32_MIN && v.hi <= INT32_MAX   ? FLOW_SIGNED
                : v.lo >= 0 && v.hi <= (int64_t)UINT32_MAX ? FLOW_UNSIGNED
                                                           : 0;
  }
  free(first);
  free(column);
  free(start);
  free(reached);
  free(reaches);
  free(grown);
  free(in);
  free(out);
  free(results);
  return words;
}

#endif
