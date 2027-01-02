#ifndef ZIRAN_IR_REGISTERS_H
#define ZIRAN_IR_REGISTERS_H

/* Convert the linked frontend IR into the portable, explicitly typed graph.
 * Branches split blocks. Short-lived temporaries cross edges as explicit
 * arguments. Within a block moves are SSA aliases, never copies. */
#define ENTRY_BOTH 8u

/* Each analysis owns one buffer for the entire image. Reserve all its rows
 * before taking pointers, and clear only the current function's range. */
static uint32_t *analysis_rows(Graph *g, uint64_t words) {
  if (words > UINT32_MAX / 4) {
    zx_error("ZX01 analysis graph too large");
  }
  g->size = 0;
  uint32_t *rows = reserve(g, words);
  memset(rows, 0, words * sizeof *rows);
  return rows;
}

typedef struct {
  uint32_t offset, value, hash;
} Expression;

/* Entry definitions occupy a frame slot for the entire call. Bound the
 * extra slots even in functions with thousands of distinct literals. */
enum { ENTRY_CONSTANTS = 8 };

typedef struct {
  uint32_t type, low, high;
} Literal;

typedef struct {
  Graph *out;
  Linkage *link;
  uint32_t **imports;
  const ZxFunction *fn;
  uint32_t next, nil, *value, *spill, *locals, *captures, *blocks;
  uint32_t *numbers, *cell, *local_numbers, *dirty, *named;
  uint32_t *live, *flow, *uses, *word_inputs, *edge_words;
  uint32_t *flow_args, *argument_mask, *spill_mask, shared_count;
  uint32_t *unsigned_inputs;
  uint32_t *wire_block;
  unsigned char *bypass;
  const uint32_t *unsigned_entry;
  unsigned char *reads;
  const uint32_t *packs;
  size_t width;
  size_t instructions;
  int init, pack;
  Literal constants[ENTRY_CONSTANTS];
  uint32_t constant_base, constant_count;
  Expression *expressions;
  size_t expression_capacity, expression_count, expression_block;
  WordRanges ranges;
  Graph types;
  /* Portable type of the typed SSA value now held by each register, or 0.
     entry_types holds the agreed type of each register at each block entry. */
  unsigned char *typed, *entry_types;
  /* The typed Numbers that enter a block as i32: the conversion that reads each
     one, and its word on the edge being written. */
  unsigned char *entry_words;
  uint32_t *edge_raw;
  /* The word state each instruction's sum has in every round of a loop, or NULL. */
  unsigned char *counters;
  /* No typed register can be absent: every block entry state starts dynamic. */
  int precise;
  /* The line of the instruction being lowered, and that of every one written. */
  uint32_t line;
  Graph *lines;
} Lower;

/* Facts belong to immutable graph values, never mutable execution slots.
 * Missing entries remain unknown, including dynamic block parameters. */
static uint32_t value_type(const Lower *l, uint32_t id) {
  return id < l->types.size ? l->types.words[id] : 0;
}

static void record_type(Lower *l, uint32_t id, uint32_t type) {
  if (!type || type == ZX01_DYN) {
    return;
  }
  if (id >= l->types.size) {
    /* Only skipped value IDs need an unknown type. The current ID is written below. */
    size_t first = l->types.size;
    if (id < l->types.capacity) {
      l->types.size = (size_t)id + 1;
    } else {
      reserve(&l->types, (size_t)id - first + 1);
    }
    if (id > first) {
      memset(l->types.words + first, 0, (id - first) * sizeof(uint32_t));
    }
  }
  l->types.words[id] = type;
}

/* Only reuse immutable SSA operands. A text key is constant even when a call
 * changes its table, but the lookup, any cell reads and the call must run.
 * Compare literal words exactly, including the sign of zero and NaN bits. */
static int reusable(uint32_t op, uint32_t type) {
  switch (op) {
  case ZX01_CONST:
  case ZX01_STRING:
  case ZX01_BOX:
  case ZX01_BAND:
  case ZX01_BOR:
  case ZX01_XOR:
  case ZX01_SHL:
  case ZX01_LSHR:
  case ZX01_ASHR:
  case ZX01_COMPARE:
  case ZX01_CONVERT:
    return 1;
  case ZX01_ADD:
  case ZX01_SUB:
  case ZX01_MUL:
  case ZX01_NEG:
  case ZX01_FLOOR:
  case ZX01_CEIL:
  case ZX01_TRUNC:
  case ZX01_SQRT:
    return type == ZX01_F64 || type == ZX01_I32;
  default:
    return 0;
  }
}

static uint32_t lower_word(Lower *l, uint32_t selector, uint32_t left, uint32_t right);

/* Retain every immutable expression in the current block. Evicting hash
 * collisions makes the graph depend on unrelated global text/module IDs. */
static void grow_expressions(Lower *l) {
  if (l->expression_capacity > SIZE_MAX / 2 / sizeof *l->expressions) {
    zx_error("expression table size overflow");
  }
  size_t capacity = l->expression_capacity ? l->expression_capacity * 2 : 128;
  Expression *entries = calloc(capacity, sizeof *entries);
  if (!entries) {
    zx_error("out of memory");
  }
  for (size_t i = 0; i < l->expression_capacity; i++) {
    Expression entry = l->expressions[i];
    if (entry.offset > l->instructions) {
      size_t at = entry.hash & (capacity - 1);
      while (entries[at].offset) {
        at = (at + 1) & (capacity - 1);
      }
      entries[at] = entry;
    }
  }
  free(l->expressions);
  l->expressions = entries;
  l->expression_capacity = capacity;
}

static int literal_before(const Literal *a, const Literal *b) {
  if (a->type != b->type) {
    return a->type < b->type;
  }
  return a->low != b->low ? a->low < b->low : a->high < b->high;
}

static int same_literal(const Literal *a, uint32_t type, uint32_t low, uint32_t high) {
  return a->type == type && a->low == low && a->high == high;
}

static uint32_t instruction(Lower *l, uint32_t op, uint32_t type, size_t n,
                            const uint32_t *words) {
  Graph *g = l->out;
  if (op > UINT8_MAX || type > UINT8_MAX || n > UINT32_MAX / 4 - 2) {
    zx_error("ZX01 instruction too large");
  }
  if (op == ZX01_CONST) {
    for (uint32_t i = 0; i < l->constant_count; i++) {
      if (same_literal(&l->constants[i], type, words[0], n == 2 ? words[1] : 0)) {
        return l->constant_base + i;
      }
    }
  }
  uint32_t header = ir_header(op, type, (uint32_t)n);
  size_t prefix = 1 + (n >= UINT16_MAX);
  if (reusable(op, type)) {
    uint32_t hash = op * 31u + type;
    for (size_t i = 0; i < n; i++) {
      hash = (hash ^ words[i]) * 16777619u;
    }
    hash ^= hash >> 16;
    if (l->expression_block != l->instructions) {
      l->expression_block = l->instructions;
      l->expression_count = 0;
    }
    if (!l->expression_capacity || l->expression_count >= l->expression_capacity / 2) {
      grow_expressions(l);
    }
    size_t at = hash & (l->expression_capacity - 1);
    Expression *entry = &l->expressions[at];
    /* Offsets survive graph reallocations. An earlier block's entry is an
     * empty slot here: only this block's definitions dominate the use. */
    while (entry->offset > l->instructions) {
      const uint32_t *prev = g->words + entry->offset;
      if (entry->hash == hash && prev[0] == header && (prefix == 1 || prev[1] == n) &&
          !memcmp(prev + prefix, words, n * sizeof *words)) {
        return entry->value;
      }
      at = (at + 1) & (l->expression_capacity - 1);
      entry = &l->expressions[at];
    }
    *entry = (Expression){(uint32_t)g->size, l->next, hash};
    l->expression_count++;
  }
  if (type == ZX01_I32) {
    WordFact fact = {.id = l->next,
                     .flags = WORD_NUMBER | WORD_UNSIGNED,
                     .possible = UINT32_MAX,
                     .bits = l->next + 1};
    if (op == ZX01_CONST) {
      fact.flags |= WORD_CONSTANT | (words[0] <= INT32_MAX ? WORD_SIGNED : 0);
      fact.possible = words[0];
    }
    word_record(&l->ranges, fact);
  } else if (type == ZX01_F64) {
    word_number(&l->ranges, l->next, op, words);
    if (op == ZX01_CONVERT && words[0] >= 3 && words[0] <= 4 &&
        value_type(l, words[1]) == ZX01_I32) {
      WordFact fact = word_projection(word_fact(&l->ranges, words[1]), words[0] == 3);
      fact.id = l->next;
      fact.number = l->next + 1;
      word_record(&l->ranges, fact);
    }
  } else if (op == ZX01_BOX) {
    WordFact fact = word_fact(&l->ranges, words[0]);
    fact.id = l->next;
    word_record(&l->ranges, fact);
  } else if (op == ZX01_INTRINSIC && n == 2 && words[0] == ZX_OP_BUILTIN &&
             words[1] == ZX_BUILTIN_IMUL) {
    word_record(&l->ranges,
                (WordFact){.id = l->next, .flags = WORD_IMUL, .possible = UINT32_MAX});
  } else if (op == ZX01_INTRINSIC && n == 4 && words[0] == ZX_OP_ARITH &&
             words[1] >= 12 && words[1] <= 17) {
    uint32_t value = lower_word(l, words[1], words[2], words[3]);
    if (value != NONE) {
      return value;
    }
  }
  uint32_t known = type;
  if (op == ZX01_BOX) {
    known = value_type(l, words[0]);
  } else if (op == ZX01_INTRINSIC && n && type == ZX01_DYN) {
    known = zx01_intrinsic_type(words[0], n > 1 ? words[1] : 0);
  }
  if (type) {
    record_type(l, l->next, known);
  }
  push(l->lines, l->line);
  ir_emit(g, l->instructions, op, type, words, n);
  return type ? l->next++ : NONE;
}

#define EMIT(op, type, ...)                                                            \
  instruction(l, ZX01_##op, ZX01_##type, sizeof((uint32_t[]){__VA_ARGS__}) / 4,        \
              (uint32_t[]){__VA_ARGS__})

/* Word operations consume bit patterns. Materialize signed interpretation only
 * for a dynamic use. Neither a Number annotation nor a truncating conversion
 * proves a word: the latter may throw on nonfinite or out-of-range operands. */
static int has_bits(WordFact x) {
  return x.bits || (x.flags & WORD_CONSTANT);
}

/* Any Number has a word for an operation that converts its operands. */
static int has_word(WordFact x) {
  return has_bits(x) || x.number;
}

/* A register whose run-time value is a Number: the f64 pipeline tracks it, or
 * its word fact marks a boxed word (word arithmetic records WORD_NUMBER). */
static int number_operand(const Lower *l, uint32_t reg) {
  if (l->numbers[reg]) {
    return 1;
  }
  if (l->value[reg] == NONE) {
    return 0;
  }
  return word_fact(&l->ranges, l->value[reg]).flags & WORD_NUMBER;
}

static uint32_t word_bits(Lower *l, WordFact x);

static uint32_t low_word(Lower *l, WordFact x) {
  if (x.low && x.block == l->instructions) {
    return x.low - 1;
  }
  WordFact left = word_fact(&l->ranges, x.left), right = word_fact(&l->ranges, x.right);
  int sign = left.flags & right.flags & WORD_SIGNED;
  uint32_t op = x.op == ZX01_DIV    ? (sign ? ZX01_SDIV : ZX01_UDIV)
                : x.op == ZX01_FREM ? (sign ? ZX01_SREM : ZX01_UREM)
                                    : x.op;
  uint32_t a = word_bits(l, left), b = word_bits(l, right);
  x.low = instruction(l, op, ZX01_I32, 2, (uint32_t[]){a, b}) + 1;
  x.block = l->instructions;
  word_record(&l->ranges, x);
  return x.low - 1;
}

static uint32_t word_bits(Lower *l, WordFact x) {
  if (x.bits) {
    return x.bits - 1;
  }
  if (x.flags & WORD_CONSTANT) {
    return EMIT(CONST, I32, x.possible);
  }
  if (x.op) {
    return low_word(l, x);
  }
  if (x.number) {
    return EMIT(CONVERT, I32, 10, x.number - 1);
  }
  {
    char name[64] = {0};
    ZxValue text = l->link->program->strings[l->fn->name];
    for (size_t c = 0; text.type == ZX_STRING && c < text.heap->length && c < 63; c++) {
      name[c] = (char)text.heap->text[c];
    }
    zx_error("ZX01 missing word proof in %s", name);
  }
}

static uint32_t box_word(Lower *l, uint32_t raw, WordFact result) {
  uint32_t value = raw;
  if (!(result.flags & WORD_UNSIGNED)) {
    value = EMIT(CONVERT, F64, 3, raw);
    result.number = value + 1;
  }
  result.id = EMIT(BOX, DYN, value);
  result.bits = raw + 1;
  word_record(&l->ranges, result);
  return result.id;
}

static uint32_t lower_word(Lower *l, uint32_t selector, uint32_t left, uint32_t right) {
  WordFact x = word_fact(&l->ranges, left), y = word_fact(&l->ranges, right);
  uint32_t id = l->next;
  WordFact result = {.id = id, .possible = UINT32_MAX};
  uint32_t alias = word_binary(x, y, selector, &result);
  if (alias != id) {
    return alias;
  }
  if (!has_word(x) || !has_word(y)) {
    word_record(&l->ranges, result);
    return NONE;
  }
  const uint32_t operations[] = {ZX01_BAND, ZX01_BOR,  ZX01_XOR,
                                 ZX01_SHL,  ZX01_ASHR, ZX01_LSHR};
  uint32_t raw;
  if ((y.flags & WORD_CONSTANT) && (selector == 12   ? y.possible == UINT32_MAX
                                    : selector <= 14 ? !y.possible
                                                     : !(y.possible & 31))) {
    raw = word_bits(l, x);
  } else {
    uint32_t a = word_bits(l, x), b = word_bits(l, y);
    raw = instruction(l, operations[selector - 12], ZX01_I32, 2, (uint32_t[]){a, b});
  }
  return box_word(l, raw, result);
}

/* The f64 of a boxed Number whose word or f64 is already here, plus one. */
static uint32_t word_result(Lower *l, uint32_t value) {
  WordFact fact = word_fact(&l->ranges, value);
  if (fact.number || !fact.bits) {
    return fact.number;
  }
  return EMIT(CONVERT, F64, fact.flags & WORD_UNSIGNED ? 4 : 3, fact.bits - 1) + 1;
}

static int word_bit(const uint32_t *row, uint32_t reg) {
  return !!(row[reg / 32] & (1u << (reg % 32)));
}

/* Private spill loads and dynamic parameters get fresh SSA identities.
 * A proven unsigned Number can skip >>> 0 even without an i32 definition. */
static void unsigned_input(Lower *l, uint32_t reg) {
  if (l->unsigned_entry && word_bit(l->unsigned_entry, reg)) {
    word_record(&l->ranges, (WordFact){.id = l->value[reg],
                                       .flags = WORD_NUMBER | WORD_UNSIGNED,
                                       .possible = UINT32_MAX});
  }
}

static uint32_t read_value(Lower *l, uint32_t reg) {
  if (reg >= l->fn->registers) {
    zx_error("ZX01 bad input register");
  }
  if (l->typed[reg]) {
    if (l->typed[reg] != ZX01_F64 && l->typed[reg] != ZX01_BOOL &&
        l->typed[reg] != ZX01_I32) {
      zx_error("ZX01 typed register %u used as a dynamic value", reg);
    }
    return EMIT(BOX, DYN, l->value[reg]);
  }
  /* A Lua debug hook or a nested call can modify a named local. Its cell
   * remains authoritative even for two reads in the same basic block. */
  if (l->named[reg]) {
    return EMIT(GET, DYN, l->spill[reg]);
  }
  if (l->value[reg] == NONE && l->numbers[reg]) {
    l->value[reg] = EMIT(BOX, DYN, l->numbers[reg] - 1);
  }
  if (l->value[reg] == NONE) {
    if (l->spill[reg] == NONE) {
      zx_error("ZX01 missing incoming value");
    }
    l->value[reg] = EMIT(GET, DYN, l->spill[reg]);
    unsigned_input(l, reg);
  }
  return l->value[reg];
}

/* A proved f64 needs a dynamic alias only at a dynamic use. For registers
   that escape the block, create it at the definition so it dominates every
   successor. This also keeps cells and debug hooks fully materialized. */
static void write_value(Lower *l, uint32_t reg, uint32_t id) {
  l->typed[reg] = 0;
  if (id == NONE && (l->spill[reg] != NONE || l->flow[reg])) {
    id = EMIT(BOX, DYN, l->numbers[reg] - 1);
  }
  if (l->named[reg]) {
    /* The store supersedes any typed temporary that used this register.
     * A later edge must not flush that stale definition over the cell. */
    l->value[reg] = NONE;
    l->dirty[reg] = l->numbers[reg] = 0;
    EMIT(SET, VOID, l->spill[reg], id);
    return;
  }
  l->value[reg] = id;
  l->dirty[reg] = 1;
}

static uint32_t module_slot_type(const ZxProgram *p, uint32_t module, uint32_t slot) {
  const ZxModule *m = &p->modules[module];
  return m->types && m->types[slot] ? m->types[slot] : ZX01_DYN;
}

static uint32_t slot_type(const Lower *l, uint32_t module, uint32_t slot) {
  return module_slot_type(l->link->program, module, slot);
}

/* The typed type of a parameter, from a compiler tag or a decoded image's
   signature, else zero. */
static uint32_t typed_parameter(const ZxFunction *fn, uint32_t k) {
  if (zx01_typed_tag(fn->parameters[k])) {
    return fn->parameters[k] & ~ZX01_TYPED_TAG;
  }
  uint32_t type = fn->signature ? fn->signature[k] : 0;
  return type == ZX01_I32 || type == ZX01_I64 || type == ZX01_F32 ? type : 0;
}

static uint32_t typed_result(const ZxFunction *fn) {
  uint32_t type = fn->signature ? fn->signature[fn->arity] : 0;
  return zx01_typed_tag(fn->result) ? fn->result & ~ZX01_TYPED_TAG
         : type == ZX01_I32 || type == ZX01_I64 || type == ZX01_F32 ? type
                                                                    : ZX01_DYN;
}

/* A typed value is never boxed to cross a block. Only the operation that
   produced it may consume it, through an explicit conversion if needed. */
static uint32_t read_typed(Lower *l, uint32_t reg, uint32_t type) {
  if (reg >= l->fn->registers) {
    zx_error("ZX01 bad input register");
  }
  if (l->typed[reg] == type) {
    return l->value[reg];
  }
  if (type == ZX01_F64 && !l->typed[reg] && l->numbers[reg]) {
    return l->numbers[reg] - 1;
  }
  if (type == ZX01_I32 && l->typed[reg] == ZX01_F64 && l->fn->decoded) {
    /* An i32 that two paths of a decoded function agree on arrives as its
     * unsigned Number. */
    return EMIT(CONVERT, I32, 6, l->value[reg]);
  }
  if ((type == ZX01_BOOL || type == ZX01_F64) && !l->typed[reg]) {
    /* A decoded image carries booleans and Numbers as dynamic values. */
    uint32_t boxed = read_value(l, reg);
    return type == ZX01_BOOL ? EMIT(UNBOX, BOOL, boxed) : EMIT(UNBOX, F64, boxed);
  }
  if (type == ZX01_I32 && !l->typed[reg]) {
    /* A decoded image carries i32 values as proven words or constants. */
    WordFact x =
        l->numbers[reg] ? word_fact(&l->ranges, l->numbers[reg] - 1) : (WordFact){0};
    if (!has_bits(x)) {
      x = word_fact(&l->ranges, read_value(l, reg));
    }
    if (has_bits(x)) {
      return word_bits(l, x);
    }
    if (l->fn->decoded) {
      /* The validating reader checked this decoded operand as i32. Its
       * dynamic spill holds the exact unsigned Number of those bits. */
      uint32_t boxed = read_value(l, reg);
      uint32_t number = EMIT(UNBOX, F64, boxed);
      return EMIT(CONVERT, I32, 6, number);
    }
  }
  {
    char name[64] = {0};
    ZxValue text = l->link->program->strings[l->fn->name];
    for (size_t c = 0; text.type == ZX_STRING && c < text.heap->length && c < 63; c++) {
      name[c] = (char)text.heap->text[c];
    }
    zx_error("ZX01 register %u in %s holds type %u, not %u", reg, name, l->typed[reg],
             type);
  }
}

/* An i32 word operand: a typed register or a proven dynamic word. */
static uint32_t word_operand(Lower *l, uint32_t reg) {
  return l->typed[reg] == ZX01_I32 ? l->value[reg] : read_typed(l, reg, ZX01_I32);
}

static int word_proven(Lower *l, uint32_t reg) {
  if (l->typed[reg]) {
    return 0;
  }
  if (l->numbers[reg] && has_bits(word_fact(&l->ranges, l->numbers[reg] - 1))) {
    return 1;
  }
  return (l->value[reg] != NONE || l->spill[reg] != NONE) &&
         has_bits(word_fact(&l->ranges, read_value(l, reg)));
}

/* A typed f64 also serves dynamic Number operations without a box. */
static void write_typed(Lower *l, uint32_t reg, uint32_t id, uint32_t type) {
  l->value[reg] = id;
  l->typed[reg] = (unsigned char)type;
  l->numbers[reg] = type == ZX01_F64 ? id + 1 : 0;
  l->dirty[reg] = 1;
}

/* Index of the lowest set bit in a nonempty liveness word. The portable
   C frontend can use the five high bits of a de Bruijn product. */
static unsigned live_index(uint32_t mask) {
#if defined(__GNUC__) || defined(__clang__)
  return __builtin_ctz(mask);
#else
  static const unsigned char index[32] = {0,  1,  28, 2,  29, 14, 24, 3,  30, 22, 20,
                                          15, 25, 17, 4,  8,  31, 27, 13, 23, 21, 19,
                                          16, 7,  26, 12, 18, 6,  11, 5,  10, 9};
  return index[((mask & (0u - mask)) * 0x077cb531u) >> 27];
#endif
}

/* Only the last definition that actually reaches a successor needs a store.
 * Spill cells are private compiler temporaries and never escape to closures. */
static void flush_values(Lower *l, uint32_t first, uint32_t second) {
  const uint32_t *a = l->live + l->width * first, *b = l->live + l->width * second;
  for (size_t w = 0; w < l->width; ++w) {
    uint32_t mask = (a[w] | b[w]) & l->spill_mask[w];
    while (mask) {
      uint32_t i = w * 32 + live_index(mask);
      if (l->dirty[i]) {
        uint32_t value = l->typed[i] ? read_value(l, i) : l->value[i];
        EMIT(SET, VOID, l->spill[i], value);
      }
      mask &= mask - 1;
    }
  }
}

/* Shared by the data-flow passes. Unlisted opcodes write operand zero.
 * Keep the default for out-of-range internal codes until encoding diagnoses
 * them, without indexing outside the table. */
enum { NO_RESULT = 1, TERMINAL = 2 };

static const unsigned char effects[] = {
    [ZX_OP_BRANCH] = TERMINAL,       [ZX_OP_JUMP] = TERMINAL,
    [ZX_OP_THROW] = TERMINAL,        [ZX_OP_RETURN] = TERMINAL,
    [ZX_OP_SET] = NO_RESULT,         [ZX_OP_LINE] = NO_RESULT,
    [ZX_OP_TYPED_STORE] = NO_RESULT, [ZX_OP_LOCAL_SET] = NO_RESULT,
    [ZX_OP_LOCAL_NEW] = NO_RESULT,   [ZX_OP_CAPTURE_SET] = NO_RESULT,
    [ZX_OP_GLOBAL_SET] = NO_RESULT,  [ZX_OP_CLEAR] = NO_RESULT};

static int ends_block(uint32_t op) {
  return op < sizeof effects && effects[op] == TERMINAL;
}

static int defines_register(uint32_t op) {
  return op >= sizeof effects || !effects[op];
}

enum { FLOW_ARGUMENT = 1, FLOW_SHARED };

#include "word_flow.h"
#include "value_flow.h"

/* Row zero is the empty set for an absent successor. */
static void live_successors(const Lower *l, uint32_t last, const uint32_t **first,
                            const uint32_t **second) {
  const ZxInstruction *op = &l->fn->code[last];
  uint32_t next = 0, other = 0;
  if (op->op == ZX_OP_JUMP) {
    next = l->blocks[op->args[0]];
  } else if (op->op == ZX_OP_BRANCH) {
    next = l->blocks[last + 1];
    other = l->blocks[op->args[1]];
  } else if (!ends_block(op->op)) {
    next = l->blocks[last + 1];
  }
  *first = l->live + next * l->width;
  *second = l->live + other * l->width;
}

/* The portable type an instruction gives its destination register: ZX01_DYN
   for a dynamic value, or 0 where the register keeps no value. */
static uint32_t defined_type(const Lower *l, const ZxInstruction *op,
                             const unsigned char *state) {
  const ZxFunction *f = l->fn;
  const uint32_t *a = op->args;
  switch (op->op) {
  case ZX_OP_TYPED:
  case ZX_OP_TYPED_CONST:
  case ZX_OP_TYPED_UNBOX:
    return a[1];
  case ZX_OP_TYPED_COMPARE:
    return ZX01_BOOL;
  case ZX_OP_TYPED_CONVERT:
    return a[3];
  case ZX_OP_TYPED_LOAD:
    return zx01_load_type(a[1]);
  case ZX_OP_GLOBAL_GET:
    return slot_type(l, a[1], a[2]);
  case ZX_OP_TYPED_MEMORY: {
    uint32_t types[3], result;
    zx01_memory_shape(a[1], types, &result);
    return result;
  }
  case ZX_OP_TYPED_SELECT:
    return state[a[2]] == state[a[3]] ? state[a[2]] : ZX01_DYN;
  case ZX_OP_MOVE:
    return state[a[1]];
  case ZX_OP_LOCAL_GET:
  case ZX_OP_I32_ARGUMENT:
  case ZX_OP_TYPED_ARGUMENT:
  case ZX_OP_ARGUMENT:
    return !l->pack && a[1] < f->arity && typed_parameter(f, a[1])
               ? typed_parameter(f, a[1])
           : l->precise ? inferred_type(l, op, state)
                        : ZX01_DYN;
  case ZX_OP_DIRECT: {
    uint32_t type = typed_result(&l->link->program->functions[a[1]]);
    return type ? type : 0;
  }
  default:
    return l->precise ? inferred_type(l, op, state) : ZX01_DYN;
  }
}

/* The backward fixed point includes values carried through a block without
   a local read. Any other register is overwritten before it can affect a
   successor, so a difference there cannot require another visit. */
static int merge_row(unsigned char *target, const unsigned char *state,
                     const uint32_t *live, size_t width) {
  int changed = 0;
  for (size_t r = 0; r < width; r += 32) {
    uint32_t mask = live[r / 32];
#if defined(__SSE2__) && (defined(__GNUC__) || defined(__clang__))
    if (mask && width - r >= 32) {
      for (unsigned half = 0; half < 32; half += 16) {
        __m128i x, y;
        memcpy(&x, target + r + half, sizeof x);
        memcpy(&y, state + r + half, sizeof y);
        __m128i unchanged = _mm_or_si128(
            _mm_cmpeq_epi8(x, y), _mm_or_si128(_mm_cmpeq_epi8(x, _mm_set1_epi8(-1)),
                                               _mm_cmpeq_epi8(y, _mm_setzero_si128())));
        mask &= ~((uint32_t)_mm_movemask_epi8(unchanged) << half);
      }
    }
#endif
    while (mask) {
      size_t i = r + live_index(mask);
      unsigned char x = target[i], y = state[i];
      if (x != y && y && x != 0xff) {
        unsigned char merged = merge_states(x, y);
        changed |= merged != x;
        target[i] = merged;
      }
      mask &= mask - 1;
    }
  }
  return changed;
}

/* Agree on the type each register holds at every block entry. A register
   absent on one path takes the other path's type. A register typed on entry
   travels as a block parameter, never in a cell, so it is never boxed. */
static void typed_flow(Lower *l, uint32_t count, const uint32_t *end, int inputs) {
  const ZxFunction *f = l->fn;
  size_t width = f->registers;
  int any = 0, numbers = 0;
  l->precise = 1;
  for (uint32_t i = 0; i < f->length; ++i) {
    const ZxInstruction *op = &f->code[i];
    /* A declared unbox yields the same register a typed parameter starts
       with, so it keeps the function precise; word-level typed ops
       demote it. */
    int unbox = op->op == ZX_OP_TYPED_UNBOX &&
                (op->args[1] == ZX01_F64 || op->args[1] == ZX01_BOOL);
    int typed = (op->op >= ZX_OP_TYPED && op->op <= ZX_OP_TYPED_MEMORY && !unbox) ||
                op->op == ZX_OP_I32 || op->op == ZX_OP_I32_ARGUMENT ||
                op->op == ZX_OP_TYPED_ARGUMENT ||
                (op->op == ZX_OP_LOCAL_GET && zx01_scalar(defined_type(l, op, NULL))) ||
                (op->op == ZX_OP_GLOBAL_GET &&
                 zx01_scalar(slot_type(l, op->args[1], op->args[2])));
    if (typed) {
      l->precise = 0;
      any = 1;
      break;
    }
    any |= op->op == ZX_OP_DIRECT && zx01_scalar(defined_type(l, op, NULL));
    numbers |=
        op->op == ZX_OP_NUMBER || op->op == ZX_OP_BOOLEAN || op->op == ZX_OP_ARGUMENT;
  }
  /* Dynamic-language bodies prove f64 and bool values from their own
     operations. A register undefined on some path is dynamic there. */
  if (!any && !(l->precise && numbers)) {
    l->precise = 0;
    return;
  }
  /* Precision also controls local emission, but entry types only matter
     for values read before their first definition in a block. */
  if (!inputs) {
    return;
  }
  uint64_t rows = (uint64_t)count + 1;
  uint64_t cells = rows * width;
  /* Types only make such a function faster, and this table grows with its square. */
  if (l->precise && cells > UINT32_MAX / 16) {
    l->precise = 0;
    return;
  }
  uint64_t bytes = 2 * cells + width + rows;
  uint32_t *start = analysis_rows(&l->link->typed, 2 * rows + width + (bytes + 3) / 4);
  uint32_t *queue = start + rows;
  uint32_t *raw = queue + rows;
  unsigned char *in = (unsigned char *)(raw + width);
  unsigned char *words = in + cells, *state = words + cells, *seen = state + width;
  for (uint32_t i = 0; i < f->length; ++i) {
    if (l->blocks[i] && l->blocks[i] != NONE) {
      start[l->blocks[i]] = i;
    }
  }
  if (l->precise) {
    memset(in + width, 0xff, width);
  }
  uint32_t head = 0, tail = 0;
  queue[tail++] = 1;
  seen[1] = 2;
  int typed = 0;
  while (head != tail) {
    uint32_t b = queue[head];
    head = head + 1 == count + 1 ? 0 : head + 1;
    seen[b] = 1;
    memcpy(state, in + b * width, width);
    for (uint32_t pc = start[b]; pc <= end[b]; ++pc) {
      const ZxInstruction *op = &f->code[pc];
      if (op->op == ZX_OP_CLEAR) {
        memset(state + op->args[0], l->precise ? 0xff : 0, op->args[1]);
      } else if (defines_register(op->op)) {
        uint32_t type = l->named[op->args[0]] ? ZX01_DYN : defined_type(l, op, state);
        typed |= zx01_scalar(type) || flow_word(type);
        state[op->args[0]] = (unsigned char)type;
      }
    }
    const ZxInstruction *last = &f->code[end[b]];
    uint32_t next[2] = {0, 0};
    if (last->op == ZX_OP_JUMP) {
      next[0] = l->blocks[last->args[0]];
    } else if (last->op == ZX_OP_BRANCH) {
      next[0] = l->blocks[end[b] + 1];
      next[1] = l->blocks[last->args[1]];
    } else if (!ends_block(last->op)) {
      next[0] = l->blocks[end[b] + 1];
    }
    for (int k = 0; k < 2; ++k) {
      uint32_t t = next[k];
      if (!t) {
        continue;
      }
      unsigned char *target = in + t * width;
      int changed = !seen[t];
      if (changed) {
        memcpy(target, state, width);
      } else {
        changed = merge_row(target, state, l->live + t * l->width, width);
      }
      if (changed && seen[t] != 2) {
        seen[t] = 2;
        queue[tail] = t;
        tail = tail + 1 == count + 1 ? 0 : tail + 1;
      }
    }
  }
  if (!typed) {
    return;
  }
  int has_words = 0;
  for (uint32_t b = 1; b <= count; ++b) {
    const uint32_t *live = l->live + b * l->width;
    for (size_t w = 0; w < l->width; ++w) {
      for (uint32_t mask = live[w]; mask; mask &= mask - 1) {
        size_t r = w * 32 + live_index(mask);
        unsigned char *type = in + b * width + r;
        if (*type == 0xff) {
          *type = ZX01_DYN;
        } else if (flow_word(*type)) {
          has_words = 1;
          words[b * width + r] = *type == FLOW_UNSIGNED ? 4
                                 : *type == FLOW_WORD   ? 3 | ENTRY_BOTH
                                                        : 3;
          *type = ZX01_F64;
        }
        if (zx01_scalar(*type) && l->flow[r] != FLOW_SHARED) {
          l->flow[r] = FLOW_ARGUMENT;
          l->spill[r] = NONE;
        }
      }
    }
  }
  l->entry_types = in;
  l->entry_words = has_words ? words : NULL;
  l->edge_raw = raw;
}

static uint32_t typed_input(const Lower *l, uint32_t block, uint32_t reg) {
  if (!l->entry_types || !block) {
    return 0;
  }
  uint32_t type = l->entry_types[(size_t)block * l->fn->registers + reg];
  return zx01_scalar(type) ? type : 0;
}

/* The conversion that reads a typed Number entering this block as an i32. With
 * ENTRY_BOTH it is between 0 and INT32_MAX. */
static uint32_t entry_word(const Lower *l, uint32_t block, uint32_t reg) {
  /* Analysis zeroes the table, including row zero. Only a live scalar
     converted to F64 above can have a nonzero mode. */
  return l->entry_words ? l->entry_words[(size_t)block * l->fn->registers + reg] : 0;
}

static uint32_t typed_zero(Lower *l, uint32_t type) {
  uint32_t words[2] = {0, 0};
  return instruction(l, ZX01_CONST, type, type == ZX01_I64 || type == ZX01_F64 ? 2 : 1,
                     words);
}

/* Thread only empty transfers. The predecessor must already supply exactly
 * the successor's live registers, in order, with no intervening conversion.
 * In particular, a raw word parameter can require boxing on block entry. */
static int same_inputs(const Lower *l, uint32_t from, uint32_t to) {
  const uint32_t *live = l->live + from * l->width;
  if (memcmp(live, l->live + to * l->width, l->width * sizeof *live)) {
    return 0;
  }
  for (uint32_t i = 0; i < l->fn->registers; ++i) {
    if (l->flow[i] == FLOW_ARGUMENT && word_bit(live, i) &&
        (typed_input(l, from, i) != typed_input(l, to, i) || word_input(l, from, i) ||
         word_input(l, to, i) ||
         ((entry_word(l, from, i) ^ entry_word(l, to, i)) & ~ENTRY_BOTH))) {
      return 0;
    }
  }
  return 1;
}

/* Keep analysis IDs unchanged. Only forward targets are eligible, so a
 * reverse sweep resolves whole chains without folding a cycle. Two adjacent
 * scope exits can share the first exit only when no branch enters the second
 * and the second clears no visible cell or shared register. */
static void map_blocks(Lower *l, uint32_t count, const uint32_t *end) {
  const ZxFunction *f = l->fn;
  uint32_t *map = l->wire_block;
  /* Before numbering a block, use its map slot to mark explicit targets.
   * A clear can otherwise only be reached by falling through to it. */
  for (uint32_t b = 1; b <= count; ++b) {
    const ZxInstruction *op = &f->code[end[b]];
    if (op->op == ZX_OP_JUMP) {
      map[l->blocks[op->args[0]]] = NONE;
    } else if (op->op == ZX_OP_BRANCH) {
      map[l->blocks[op->args[1]]] = NONE;
    }
  }
  uint32_t kept = 0;
  for (uint32_t b = 1; b <= count; ++b) {
    uint32_t pc = end[b], target = 0;
    const ZxInstruction *op = &f->code[pc];
    /* The last PC must also start the block. Preserve the first body block. */
    if (b > 1 && l->blocks[pc] == b) {
      if (op->op == ZX_OP_JUMP) {
        target = l->blocks[op->args[0]];
      } else if (op->op == ZX_OP_CLEAR && !map[b] && l->blocks[pc - 1] &&
                 f->code[pc - 1].op == ZX_OP_CLEAR) {
        target = l->blocks[pc + 1];
        for (uint32_t j = 0; j < op->args[1]; ++j) {
          uint32_t reg = op->args[0] + j;
          if (l->spill[reg] != NONE || l->flow[reg] == FLOW_SHARED) {
            target = 0;
            break;
          }
        }
      }
    }
    if (target > b && same_inputs(l, b, target)) {
      l->bypass[pc] = 1;
      map[b] = target;
    } else {
      map[b] = ++kept;
    }
  }
  for (uint32_t b = count; b; --b) {
    if (l->bypass[end[b]]) {
      map[b] = map[map[b]];
    }
  }
  push(l->out, kept + 1);
}

/* Walk fallthroughs in place. Only a conditional branch needs a pending
 * path. Until visited, its leader slot links to the previous pending PC
 * plus one. PC zero is already the entry, so it can end the list. NONE
 * marks an interior instruction, which a later edge can promote once. */
static uint32_t mark_blocks(const ZxFunction *f, uint32_t *blocks) {
  uint32_t pc = 0, pending = 0, count = 1;
  blocks[0] = 1;
  for (;;) {
    const ZxInstruction *op = &f->code[pc];
    uint32_t code = op->op;
    if (code != ZX_OP_RETURN && code != ZX_OP_THROW) {
      if (code == ZX_OP_BRANCH) {
        uint32_t target = op->args[1];
        if (target >= f->length) {
          zx_error("ZX01 invalid branch");
        }
        if (!blocks[target]) {
          blocks[target] = pending + 1;
          pending = target;
          count++;
        } else if (blocks[target] == NONE) {
          blocks[target] = 1;
          count++;
        }
      }
      uint32_t next = code == ZX_OP_JUMP ? op->args[0] : pc + 1;
      if (next >= f->length) {
        zx_error("ZX01 invalid branch");
      }
      int split = code == ZX_OP_BRANCH || code == ZX_OP_JUMP || code == ZX_OP_CLEAR;
      if (!blocks[next]) {
        blocks[next] = split ? 1 : NONE;
        count += split;
        pc = next;
        continue;
      }
      if (split && blocks[next] == NONE) {
        blocks[next] = 1;
        count++;
      }
    }
    if (!pending) {
      return count;
    }
    pc = pending;
    pending = blocks[pc] - 1;
    blocks[pc] = 1;
  }
}

/* Mark reads preceding a definition and return the final PC of each block. */
static uint32_t *analyze(Lower *l) {
  const ZxFunction *f = l->fn;
  uint32_t *seen = l->flow_args;
  uint32_t count = mark_blocks(f, l->blocks);
  l->width = ((size_t)f->registers + 31) / 32;
  uint64_t rows = (uint64_t)count + 1, cells = rows * l->width;
  uint64_t words = 2 * cells + 2 * rows + ((uint64_t)f->length + 3) / 4;
  l->live = analysis_rows(&l->link->control, words);
  uint32_t *defined = l->live + cells, *end = defined + cells;
  l->wire_block = end + rows;
  l->bypass = (unsigned char *)(l->wire_block + rows);
  uint32_t block = 0;
  int inputs = 0, arithmetic = 0;
  for (uint32_t i = 0; i < f->length; i++) {
    if (!l->blocks[i]) {
      continue;
    }
    if (l->blocks[i] != NONE) {
      l->blocks[i] = ++block;
    }
    end[block] = i;
    uint32_t *live = l->live + block * l->width, *defs = defined + block * l->width;
    const ZxInstruction *op = &f->code[i];
    uint32_t *a = op->args, code = op->op;
    arithmetic |= code == ZX_OP_ARITH && a[1] <= 1;
    /* Track the last defining block in locals[] until emission. A private
       local can use its latest SSA value when every read follows a write
       in the same block. A value set only in the first block also dominates
       all later blocks. Captures and debugger bindings require real cells. */
    if (code == ZX_OP_LOCAL_SET || code == ZX_OP_LOCAL_NEW) {
      uint32_t slot = a[0];
      if (slot >= f->locals) {
        zx_error("ZX01 invalid local write");
      }
      if (slot < f->arity || (l->locals[slot] == 1 && block != 1)) {
        l->cell[slot] = 1;
      }
      l->locals[slot] = block;
    } else if (code == ZX_OP_CELL_LOCAL || code == ZX_OP_LOCAL_GET) {
      uint32_t slot = a[1];
      if (slot >= f->locals) {
        zx_error("ZX01 invalid local read");
      }
      if (code == ZX_OP_CELL_LOCAL ||
          (slot >= f->arity && l->locals[slot] != block && l->locals[slot] != 1)) {
        l->cell[slot] = 1;
      }
    }
    /* Most instructions here are typed register operations. Index the
       compatibility schema directly, keeping non-byte IR tags out. */
#define COMPAT_ROLES(name, id, count, roles) [id] = roles,
    static const char *const layouts[256] = {ZX01_COMPATIBILITY(COMPAT_ROLES)};
#undef COMPAT_ROLES
    const char *roles = code < 256 ? layouts[code] : NULL;
    int dest = 1;
#define READ(r)                                                                        \
  do {                                                                                 \
    uint32_t reg = (r);                                                                \
    if (reg >= f->registers)                                                           \
      zx_error("ZX01 invalid register");                                               \
    if (l->uses[reg] < 2)                                                              \
      l->uses[reg]++;                                                                  \
    if (seen[reg] == block && l->reads[l->dirty[reg]] < 2) {                           \
      l->reads[l->dirty[reg]]++;                                                       \
    }                                                                                  \
    if (seen[reg] != block) {                                                          \
      inputs = 1;                                                                      \
      live[reg / 32] |= 1u << (reg % 32);                                              \
      l->spill[reg] = 0;                                                               \
    }                                                                                  \
  } while (0)
    if (roles) {
      dest = !zx01_setter(code);
      for (uint32_t k = dest; k < op->count; k++) {
        if (zx01_role(code, roles, k - dest) == 'v') {
          READ(a[k]);
        }
      }
    } else {
      switch (code) {
      case ZX_OP_RETURN:
      case ZX_OP_THROW:
      case ZX_OP_BRANCH:
        READ(a[0]);
        dest = 0;
        break;
      case ZX_OP_LOCAL_NEW:
      case ZX_OP_LOCAL_SET:
      case ZX_OP_CAPTURE_SET:
        READ(a[1]);
        dest = 0;
        break;
      case ZX_OP_GLOBAL_SET:
        READ(a[2]);
        dest = 0;
        break;
      case ZX_OP_CLOSURE:
      case ZX_OP_DIRECT:
        for (uint32_t k = 2; k < op->count; k++) {
          READ(a[k]);
        }
        break;
      case ZX_OP_I32:
      case ZX_OP_TYPED:
      case ZX_OP_TYPED_COMPARE:
        READ(a[3]);
        READ(a[4]);
        break;
      case ZX_OP_TYPED_CONVERT:
        READ(a[4]);
        break;
      case ZX_OP_TYPED_SELECT:
        READ(a[1]);
        READ(a[2]);
        READ(a[3]);
        break;
      case ZX_OP_TYPED_UNBOX:
      case ZX_OP_TYPED_LOAD:
        READ(a[2]);
        break;
      case ZX_OP_TYPED_STORE:
        READ(a[1]);
        READ(a[2]);
        dest = 0;
        break;
      case ZX_OP_TYPED_MEMORY:
        READ(a[2]);
        READ(a[3]);
        READ(a[4]);
        break;
      case ZX_OP_TYPED_CONST:
        break;
      case ZX_OP_MOVE:
        READ(a[1]);
        break;
      case ZX_OP_CLEAR:
        if (a[0] > f->registers || a[1] > f->registers - a[0]) {
          zx_error("ZX01 invalid clear range");
        }
        for (uint32_t j = 0; j < a[1]; j++) {
          uint32_t reg = a[0] + j;
          seen[reg] = block;
          l->dirty[reg] = i;
          defs[reg / 32] |= 1u << (reg % 32);
        }
        dest = 0;
        break;
      case ZX_OP_LINE:
        dest = 0;
        break;
      case ZX_OP_JUMP:
        dest = 0;
        break;
      }
    }
#undef READ
    if (dest && op->count && a[0] < f->registers) {
      seen[a[0]] = block;
      l->dirty[a[0]] = i;
      defs[a[0] / 32] |= 1u << (a[0] % 32);
    }
  }
  /* Backward fixed point, including loop-carried values. Row zero represents
   * an absent successor and is always empty. */
  int changed = inputs;
  while (changed) {
    changed = 0;
    for (uint32_t b = count; b > 0; b--) {
      const uint32_t *first, *second;
      live_successors(l, end[b], &first, &second);
      for (size_t w = 0; w < l->width; w++) {
        size_t at = b * l->width + w;
        uint32_t incoming = (first[w] | second[w]) & ~defined[at];
        if (incoming & ~l->live[at]) {
          l->live[at] |= incoming;
          changed = 1;
        }
      }
    }
  }
  /* Repeating a long-lived value on every edge can dwarf the program.
     Keep those in promoted frame slots. A debugger-visible binding always
     retains its cell, even when only one successor reads it. */
  for (size_t w = 0; inputs && w < l->width; w++) {
    /* Count live entries for 32 registers together. Each mask records
       which registers have reached that threshold, saturating at five. */
    uint32_t once = 0, twice = 0, three = 0, four = 0, many = 0;
    uint32_t written = 0, repeated = 0, early = 0;
    for (uint32_t b = 1; b <= count; b++) {
      size_t at = b * l->width + w;
      uint32_t in = l->live[at], out = defined[at];
      many |= four & in;
      four |= three & in;
      three |= twice & in;
      twice |= once & in;
      once |= in;
      /* An entry read in the defining block also precedes its write. */
      early |= in & ~written;
      repeated |= written & out;
      written |= out;
    }
    /* A single definition preceding every live entry can be shared
       directly. Other short live ranges travel as block arguments. */
    uint32_t shared = twice & written & ~repeated & ~early;
    uint32_t promote = shared | (once & ~many);
    for (; promote; promote &= promote - 1) {
      unsigned bit = live_index(promote);
      uint32_t i = w * 32 + bit;
      if (!l->named[i] && l->spill[i] != NONE) {
        l->flow[i] = (shared & (1u << bit)) ? FLOW_SHARED : FLOW_ARGUMENT;
        l->spill[i] = NONE;
      }
    }
  }
  if (arithmetic && !l->fn->debug_scope) {
    ENCODE_BEGIN(counter);
    l->counters = counter_words(l->fn, l->blocks, count, end);
    ENCODE_END(counter);
  }
  ENCODE_BEGIN(typed);
  typed_flow(l, count, end, inputs);
  ENCODE_END(typed);
  ENCODE_BEGIN(words);
  if (inputs && count > 1) {
    word_flow(l, count, end);
  }
  ENCODE_END(words);
  /* Type analysis can promote spills to block arguments. Reuse two rows
     of the finished definition table, including the absent successor. */
  l->argument_mask = defined;
  l->spill_mask = defined + l->width;
  memset(defined, 0, 2 * l->width * sizeof *defined);
  l->shared_count = 0;
  for (uint32_t i = 0; i < f->registers; ++i) {
    if (l->flow[i] == FLOW_ARGUMENT) {
      l->argument_mask[i / 32] |= 1u << (i % 32);
    } else if (l->flow[i] == FLOW_SHARED) {
      /* Shared registers never become arguments. Store their indices at
         the opposite end of the same array, outside every argument list. */
      l->flow_args[f->registers - ++l->shared_count] = i;
    } else {
      l->spill_mask[i / 32] |= 1u << (i % 32);
    }
  }
  map_blocks(l, count, end);
  return end;
}

static uint32_t parameter(const ZxFunction *fn, uint32_t k) {
  if (fn->result == ZX_RESULT_PACK || !fn->arity) {
    return ZX01_DYN;
  }
  uint32_t type = typed_parameter(fn, k);
  if (type) {
    return type;
  }
  switch (fn->parameters[k]) {
  case ZX_NUMBER:
    return ZX01_F64;
  case ZX_BOOLEAN:
    return ZX01_BOOL;
  case ZX_STRING:
    return ZX01_TEXT;
  case ZX_FUNCTION:
    return ZX01_FN;
  case ZX_ARRAY:
    return ZX01_ARRAY;
  case ZX_OBJECT:
    return ZX01_OBJECT;
  case ZX_NULL:
    return ZX01_NULL_VALUE;
  case 255:
    return ZX01_DYN;
  default:
    zx_error("ZX01 unsupported argument type %u", fn->parameters[k]);
    return 0;
  }
}

static void start_block(Lower *l, uint32_t params) {
  l->instructions = ir_block(l->out, params);
  uint32_t *block = l->out->words + l->instructions - params - 1;
  for (uint32_t i = 0; i < params; i++) {
    uint32_t type = parameter(l->fn, i);
    block[i + 1] = type;
    if (!l->pack) {
      record_type(l, i, type);
      if (type == ZX01_F64) {
        word_number(&l->ranges, i, ZX01_VOID, NULL);
      }
    }
  }
}

static int live_argument(const Lower *l, uint32_t block, uint32_t reg) {
  return (l->live[block * l->width + reg / 32] & (1u << (reg % 32))) != 0;
}

static void flow_block(Lower *l, uint32_t block) {
  if (l->unsigned_inputs) {
    l->unsigned_entry = l->unsigned_inputs + block * l->width;
  }
  Graph *g = l->out;
  size_t count = g->size;
  push(g, 0);
  uint32_t arguments = 0;
  const uint32_t *live = l->live + block * l->width;
  /* Reset whole spans between shared values. On entry even shared
     registers have yet to be defined, so clear them as well. */
  uint32_t start = 0, n = l->fn->registers;
  const unsigned char *modes =
      l->entry_words ? l->entry_words + (size_t)block * n : NULL;
  int convert = 0;
  uint32_t shared = block > 1 ? l->shared_count : 0;
  for (uint32_t k = 0; k <= shared; ++k) {
    uint32_t end = k < shared ? l->flow_args[n - 1 - k] : n;
    if (start < end) {
      size_t bytes = (end - start) * sizeof *l->value;
      memset(l->value + start, 0xff, bytes);
      memset(l->dirty + start, 0, bytes);
      memset(l->numbers + start, 0, bytes);
      memset(l->typed + start, 0, end - start);
    }
    start = end + 1;
  }
  for (size_t w = 0; w < l->width; ++w) {
    for (uint32_t mask = live[w] & l->argument_mask[w]; mask; mask &= mask - 1) {
      uint32_t i = w * 32 + live_index(mask);
      l->flow_args[arguments++] = i;
      uint32_t type = typed_input(l, block, i);
      g->words[count]++;
      uint32_t mode = modes ? modes[i] : 0;
      push(g, mode                      ? ZX01_I32
              : type                    ? type
              : word_input(l, block, i) ? ZX01_I32
                                        : ZX01_DYN);
      l->value[i] = l->next++;
      if (type) {
        l->typed[i] = (unsigned char)type;
        if (mode) {
          convert = 1;
          record_type(l, l->value[i], ZX01_I32);
          continue;
        }
        record_type(l, l->value[i], type);
        if (type == ZX01_F64) {
          l->numbers[i] = l->value[i] + 1;
          word_number(&l->ranges, l->value[i], ZX01_VOID, NULL);
        }
      }
    }
  }
  l->instructions = g->size;
  push(g, 0);
  for (uint32_t arg = 0; convert && arg < arguments; arg++) {
    uint32_t i = l->flow_args[arg];
    uint32_t mode = modes[i];
    if (mode) {
      uint32_t raw = l->value[i];
      word_record(&l->ranges,
                  (WordFact){.id = raw,
                             .flags = WORD_NUMBER | WORD_UNSIGNED,
                             .possible = mode & ENTRY_BOTH ? INT32_MAX : UINT32_MAX,
                             .bits = raw + 1});
      l->value[i] = EMIT(CONVERT, F64, mode & 7, raw);
      l->numbers[i] = l->value[i] + 1;
    }
  }
  if (l->word_inputs) {
    for (uint32_t arg = 0; arg < arguments; arg++) {
      uint32_t i = l->flow_args[arg];
      if (l->typed[i]) {
        continue;
      }
      if (word_input(l, block, i)) {
        uint32_t raw = l->value[i];
        l->value[i] = box_word(
            l, raw,
            (WordFact){.flags = WORD_NUMBER | WORD_UNSIGNED, .possible = UINT32_MAX});
      } else {
        unsigned_input(l, i);
      }
    }
  }
}

static void flow_edge(Lower *l, uint32_t target, int entry, uint32_t arguments,
                      int branch) {
  Graph *g = l->out;
  push(g, l->wire_block[target]);
  size_t count = g->size;
  push(g, 0);
  for (uint32_t arg = 0; arg < arguments; arg++) {
    uint32_t i = l->flow_args[arg];
    /* A single successor supplied the entire argument mask. Only a branch
       needs to filter the union back down to the current edge. */
    if (!branch || live_argument(l, target, i)) {
      uint32_t type = typed_input(l, target, i), id;
      if (entry_word(l, target, i)) {
        id = l->edge_raw[i];
      } else if (type) {
        id = !entry && l->typed[i] == type ? l->value[i] : l->edge_words[i];
      } else {
        id = entry                                     ? l->nil
             : l->typed[i] || word_input(l, target, i) ? l->edge_words[i]
                                                       : l->value[i];
      }
      if (id == NONE) {
        zx_error("ZX01 missing outgoing value");
      }
      g->words[count]++;
      push(g, id);
    }
  }
}

static void transfer(Lower *l, uint32_t op, uint32_t cond, uint32_t first,
                     uint32_t second, int entry) {
  /* Gather the union in register order once. Both edge vectors and all
     conversions must use that same order, including shared arguments. */
  const uint32_t *a = l->live + first * l->width, *b = l->live + second * l->width;
  uint32_t arguments = 0;
  for (size_t w = 0; w < l->width; ++w) {
    uint32_t mask = (a[w] | b[w]) & l->argument_mask[w];
    while (mask) {
      l->flow_args[arguments++] = w * 32 + live_index(mask);
      mask &= mask - 1;
    }
  }
  /* Materialize constants before opening the terminator operand vector. */
  if (l->word_inputs && !entry) {
    for (uint32_t arg = 0; arg < arguments; arg++) {
      uint32_t i = l->flow_args[arg];
      if (!l->typed[i] && ((!typed_input(l, first, i) && word_input(l, first, i)) ||
                           (!typed_input(l, second, i) && word_input(l, second, i)))) {
        l->edge_words[i] = word_bits(l, word_fact(&l->ranges, l->value[i]));
      }
    }
  }
  /* A typed parameter absent on this path starts at zero. A typed value
     reaching a dynamic parameter boxes once, before the edge vectors. */
  for (uint32_t arg = 0; arg < arguments; arg++) {
    uint32_t i = l->flow_args[arg];
    const uint32_t targets[2] = {first, second};
    for (int k = 0; k < (second ? 2 : 1); ++k) {
      if (second && !live_argument(l, targets[k], i)) {
        continue;
      }
      uint32_t type = typed_input(l, targets[k], i);
      if (entry_word(l, targets[k], i)) {
        uint32_t number = l->typed[i] == ZX01_F64 ? l->value[i] + 1 : l->numbers[i];
        if (!entry && !number) {
          zx_error("ZX01 register %u enters a block as a word without that value", i);
        }
        l->edge_raw[i] = entry ? typed_zero(l, ZX01_I32)
                               : word_bits(l, word_fact(&l->ranges, number - 1));
        continue;
      }
      if (type && !entry && l->typed[i] && l->typed[i] != type) {
        zx_error("ZX01 register %u enters a block as %u and %u", i, l->typed[i], type);
      }
      if (type == ZX01_F64 && !entry && !l->typed[i] && l->numbers[i]) {
        l->edge_words[i] = l->numbers[i] - 1;
      } else if (type && (entry || l->typed[i] != type)) {
        if (l->precise && !entry) {
          zx_error("ZX01 register %u enters a block as %u without that value", i, type);
        }
        l->edge_words[i] = typed_zero(l, type);
      } else if (!type && !entry && l->typed[i]) {
        l->edge_words[i] = read_value(l, i);
      }
    }
  }
  Graph *g = l->out;
  g->words[l->instructions]++;
  push(l->lines, 0);
  size_t count = g->size;
  push(g, 0);
  if (op == ZX01_BRANCH) {
    push(g, cond);
  }
  flow_edge(l, first, entry, arguments, op == ZX01_BRANCH);
  if (op == ZX01_BRANCH) {
    flow_edge(l, second, entry, arguments, 1);
  }
  uint32_t n = (uint32_t)(g->size - count - 1);
  if (n >= UINT16_MAX) {
    reserve(g, 1);
    memmove(g->words + count + 2, g->words + count + 1, n * sizeof(uint32_t));
    g->words[count + 1] = n;
  }
  g->words[count] = ir_header(op, ZX01_VOID, n);
}

/* read_value may emit loads and relocate the output graph while assembling
 * an instruction. Keep its operands in a separate reusable buffer. */
static uint32_t *operands(Lower *l, size_t n) {
  Graph *args = &l->link->operands;
  args->size = 0;
  return reserve(args, n);
}

/* A decoded DIRECT already names its target. A single-use closure followed
 * by a call can use the same typed operation without allocating a closure. */
/* The i32 or f32 type of a register that converts exactly to a Number. */
static uint32_t number_source(const Lower *l, uint32_t reg) {
  uint32_t type = l->typed[reg]           ? l->typed[reg]
                  : l->value[reg] == NONE ? 0
                                          : value_type(l, l->value[reg]);
  return type == ZX01_I32 || type == ZX01_F32 ? type : 0;
}

static uint32_t direct_call(Lower *l, uint32_t id, const ZxInstruction *call) {
  const ZxProgram *p = l->link->program;
  if (id >= p->function_count || l->packs[id]) {
    return NONE;
  }
  const ZxFunction *target = &p->functions[id];
  if (target->captures || target->result == ZX_RESULT_ASYNC ||
      p->modules[target->module].init == id || call->count != target->arity + 2) {
    return NONE;
  }
  for (uint32_t k = 0; k < target->arity; k++) {
    uint32_t type = parameter(target, k);
    uint32_t reg = call->args[k + 2];
    /* A validated decoded DIRECT can carry its Number through a dynamic
     * spill. Restore the target's f64 with the explicit unbox below. A
     * source closure-call optimization still requires a numeric proof. */
    if (typed_parameter(target, k)
            ? l->typed[reg] != type &&
                  !(type == ZX01_I32 &&
                    (word_proven(l, reg) ||
                     (call->op == ZX_OP_DIRECT && l->fn->decoded && !l->typed[reg])))
            : type != ZX01_DYN && (type != ZX01_F64 || !l->numbers[reg]) &&
                  value_type(l, l->value[reg]) != type &&
                  !(type == ZX01_F64 &&
                    (number_source(l, reg) ||
                     (call->op == ZX_OP_DIRECT && !l->typed[reg])))) {
      return NONE;
    }
  }
  uint32_t *args = operands(l, (size_t)target->arity + 1);
  args[0] = id;
  for (uint32_t k = 0; k < target->arity; k++) {
    uint32_t arg = call->args[k + 2];
    uint32_t type = parameter(target, k);
    if (typed_parameter(target, k)) {
      args[k + 1] = read_typed(l, arg, type);
    } else if (type == ZX01_DYN) {
      args[k + 1] = read_value(l, arg);
    } else if (type == ZX01_F64 && l->numbers[arg]) {
      args[k + 1] = l->numbers[arg] - 1;
    } else if (type == ZX01_F64 && number_source(l, arg)) {
      /* A decoded parameter takes i32 and f32 values as their Numbers. */
      uint32_t source = number_source(l, arg);
      uint32_t words[2] = {source == ZX01_F32 ? 7 : 4, l->value[arg]};
      args[k + 1] = instruction(l, ZX01_CONVERT, ZX01_F64, 2, words);
    } else {
      uint32_t boxed = read_value(l, arg);
      args[k + 1] = instruction(l, ZX01_UNBOX, type, 1, &boxed);
    }
  }
  uint32_t result = typed_result(target);
  uint32_t value = instruction(l, ZX01_CALL, result, target->arity + 1, args);
  return result ? value : l->nil;
}

static uint32_t numeric_binary(Lower *l, uint32_t op, uint32_t x, uint32_t y) {
  const uint32_t ops[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV, ZX01_FREM};
  return instruction(l, ops[op], ZX01_F64, 2, (uint32_t[]){x - 1, y - 1});
}

#include "numeric.h"

static uint32_t comparison_predicate(uint32_t op) {
  const uint32_t predicates[] = {0, 1, 10, 11, 12, 13};
  return predicates[op - 6];
}

#include "inline_number.h"

/* The entry dominates every use. Count distinct reachable blocks because
 * instruction() already shares exact literals inside a block. Compare the
 * wire words, preserving signed zero, NaN payloads and scalar widths. */
static void share_constants(Lower *l) {
  const ZxFunction *f = l->fn;
  size_t count = 0;
  for (uint32_t i = 0; i < f->length; ++i) {
    uint32_t op = f->code[i].op;
    count += l->blocks[i] && (op == ZX_OP_TYPED_CONST || op == ZX_OP_NUMBER);
  }
  if (count < 3) {
    return;
  }

  /* Each row stores one distinct literal and also serves as a bucket head.
     One-based chains leave zero as the empty link. */
  typedef struct {
    Literal key;
    uint32_t last, blocks, next, head;
  } Occurrence;

  Occurrence *items = calloc(count, sizeof *items);
  if (!items) {
    zx_error("out of memory");
  }
  uint32_t block = 0;
  size_t used = 0;
  for (uint32_t i = 0; i < f->length; ++i) {
    if (!l->blocks[i]) {
      continue;
    }
    if (l->blocks[i] != NONE) {
      block = l->blocks[i];
    }
    const ZxInstruction *op = &f->code[i];
    const uint32_t *a = op->args;
    uint32_t type, low, high;
    if (op->op == ZX_OP_NUMBER) {
      type = ZX01_F64;
      low = a[1];
      high = a[2];
    } else if (op->op == ZX_OP_TYPED_CONST) {
      type = a[1];
      low = a[2];
      high = type == ZX01_I64 || type == ZX01_F64 ? a[3] : 0;
    } else {
      continue;
    }
    uint32_t hash = (low * 0x9e3779b9u) ^ high ^ type;
    Occurrence *bucket = &items[(hash ^ (hash >> 16)) % count];
    uint32_t id = bucket->head;
    while (id && !same_literal(&items[id - 1].key, type, low, high)) {
      id = items[id - 1].next;
    }
    /* Each block is contiguous, so only the last block seen matters. */
    if (!id) {
      Occurrence *item = &items[used++];
      item->key = (Literal){type, low, high};
      item->last = block;
      item->blocks = 1;
      item->next = bucket->head;
      bucket->head = used;
    } else if (items[id - 1].last != block) {
      items[id - 1].last = block;
      ++items[id - 1].blocks;
    }
  }
  /* Require three blocks to amortize the unconditional load. Rank by wire
   * words saved, breaking ties in the sorted literal order. */
  uint32_t scores[ENTRY_CONSTANTS] = {0}, selected = 0;
  for (size_t i = 0; i < used; ++i) {
    Literal item = items[i].key;
    uint32_t blocks = items[i].blocks;
    if (blocks < 3) {
      continue;
    }
    uint32_t score =
        (blocks - 1) * (item.type == ZX01_I64 || item.type == ZX01_F64 ? 3 : 2);
    uint32_t at = 0;
    while (at < selected &&
           (scores[at] > score ||
            (scores[at] == score && literal_before(&l->constants[at], &item)))) {
      ++at;
    }
    if (at < ENTRY_CONSTANTS) {
      if (selected < ENTRY_CONSTANTS) {
        ++selected;
      }
      for (uint32_t j = selected - 1; j > at; --j) {
        scores[j] = scores[j - 1];
        l->constants[j] = l->constants[j - 1];
      }
      scores[at] = score;
      l->constants[at] = item;
    }
  }
  free(items);
  l->constant_base = l->next;
  for (uint32_t i = 0; i < selected; ++i) {
    Literal item = l->constants[i];
    uint32_t words[] = {item.low, item.high};
    instruction(l, ZX01_CONST, item.type,
                item.type == ZX01_I64 || item.type == ZX01_F64 ? 2 : 1, words);
  }
  l->constant_count = selected;
}

/* The entry value must dominate every use. Omit it only when the function
 * cannot read an uninitialized slot, clear a register or observe a void
 * result. This keeps straight-line arithmetic close to its inputs. */
static int needs_undefined(const Lower *l) {
  const ZxFunction *f = l->fn;
  if (f->locals > f->arity || (l->pack && l->init)) {
    return 1;
  }
  for (uint32_t i = 0; i < f->registers; i++) {
    if (l->spill[i] != NONE ||
        (l->flow[i] == FLOW_ARGUMENT && live_argument(l, 1, i))) {
      return 1;
    }
  }
  for (uint32_t i = 0; i < f->length; i++) {
    switch (f->code[i].op) {
    case ZX_OP_CLEAR:
    case ZX_OP_UNDEFINED:
    case ZX_OP_CALL:
    case ZX_OP_DIRECT:
    case ZX_OP_TYPED_MEMORY:
      return 1;
    }
  }
  return 0;
}

static void lower_function(Lower *l) {
  uint32_t inline_budget = INLINE_BUDGET;
  const ZxFunction *source = l->fn;
  Promoted promoted = {0};
  ENCODE_BEGIN(promote);
  l->fn = promote_locals(source, l->pack, &promoted);
  ENCODE_END(promote);
  const ZxFunction *f = l->fn;
  if (f->locals < f->arity) {
    zx_error("ZX01 invalid local count");
  }
  if (!f->length) {
    zx_error("ZX01 requires function bodies");
  }
  /* Every table below has function lifetime. Reserve their combined size
     once and reset only the part in use. Liveness matrices depend on the
     reachable block count and are sized separately during analysis. */
  uint64_t words = (uint64_t)f->length + 9ULL * f->registers + 3ULL * f->locals +
                   f->captures + ((uint64_t)f->length + f->registers + 3) / 4;
  if (words > UINT32_MAX / 4) {
    zx_error("ZX01 function too large");
  }
  Graph *scratch = &l->link->scratch;
  scratch->size = 0;
  l->blocks = reserve(scratch, words);
  memset(l->blocks, 0, words * sizeof *l->blocks);
  l->value = l->blocks + f->length;
  l->spill = l->value + f->registers;
  l->dirty = l->spill + f->registers;
  l->named = l->dirty + f->registers;
  l->numbers = l->named + f->registers;
  l->uses = l->numbers + f->registers;
  l->flow = l->uses + f->registers;
  l->locals = l->flow + f->registers;
  l->cell = l->locals + f->locals;
  l->local_numbers = l->cell + f->locals;
  l->captures = l->local_numbers + f->locals;
  for (uint32_t i = 0; i < f->registers; i++) {
    l->spill[i] = NONE;
  }
  l->flow_args = l->captures + f->captures;
  l->edge_words = l->flow_args + f->registers;
  l->typed = (unsigned char *)(l->edge_words + f->registers);
  l->reads = l->typed + f->registers;
  /* Debug-visible locals and registers must resolve to cells: captured
     locals already are, and named registers spill below, before analysis
     lets any of their uses take typed fast paths. Analysis must see the
     marks, so this runs before it, exactly where the inline scope records
     used to register themselves. */
  if (f->debug_scope) {
    for (uint32_t k = 2; k + 1 < f->debug_scope_len; k += 2) {
      uint32_t encoding = f->debug_scope[k + 1];
      uint32_t slot = encoding >> 1;
      if (encoding & 1) {
        if (slot >= f->locals) {
          zx_error("ZX01 invalid debug local");
        }
        l->cell[slot] = 1;
      } else {
        if (slot >= f->registers) {
          zx_error("ZX01 invalid debug register");
        }
        l->named[slot] = 1;
        l->spill[slot] = 0;
      }
    }
  }
  l->entry_types = l->entry_words = NULL;
  ENCODE_BEGIN(analysis);
  uint32_t *end = analyze(l);
  ENCODE_END(analysis);
  const uint32_t *first = l->live, *second = l->live;
  l->next = l->pack && !l->init ? 1 : f->arity;
  start_block(l, l->next);
  if (f->debug_info) {
    instruction(l, ZX01_DEBUG_INFO, ZX01_VOID, f->debug_info_count, f->debug_info);
  }
  ENCODE_BEGIN(constants);
  share_constants(l);
  ENCODE_END(constants);
  l->nil =
      needs_undefined(l) ? instruction(l, ZX01_UNDEFINED, ZX01_DYN, 0, NULL) : NONE;
  for (uint32_t i = 0; i < f->locals; i++) {
    uint32_t arg = i < f->arity ? i : l->nil;
    int typed = !l->pack && i < f->arity && typed_parameter(f, i);
    if (typed && l->cell[i]) {
      zx_error("ZX01 typed parameter %u cannot be a shared cell", i);
    }
    if (!typed && i < f->arity && parameter(f, i) != ZX01_DYN) {
      arg = EMIT(BOX, DYN, i);
    }
    l->locals[i] = l->cell[i] ? EMIT(NEW, CELL, arg) : arg;
    if (i < f->arity && parameter(f, i) == ZX01_F64) {
      l->local_numbers[i] = i + 1;
    }
  }
  for (uint32_t i = 0; i < f->captures; i++) {
    l->captures[i] = l->init ? instruction(l, ZX01_ENV_CELL, ZX01_CELL, 0, NULL)
                             : EMIT(CAPTURE, CELL, i);
  }
  /* Debug-visible registers spill to cells the entry block defines. */
  for (uint32_t i = 0; i < f->registers; i++) {
    if (l->spill[i] != NONE) {
      l->spill[i] = EMIT(NEW, CELL, l->nil);
    }
  }
  /* The entry scope rides inside the entry block, after its cells exist and
     before the terminator: every pair names a cell this block defines. */
  if (f->debug_scope) {
    uint32_t *scope = operands(l, f->debug_scope_len);
    scope[0] = f->debug_scope[0];
    scope[1] = f->debug_scope[1];
    for (uint32_t k = 2; k + 1 < f->debug_scope_len; k += 2) {
      uint32_t encoding = f->debug_scope[k + 1];
      uint32_t slot = encoding >> 1;
      scope[k] = f->debug_scope[k];
      scope[k + 1] = (encoding & 1) ? l->locals[slot] : l->spill[slot];
    }
    instruction(l, ZX01_DEBUG_SCOPE, ZX01_VOID, f->debug_scope_len, scope);
  }
  transfer(l, ZX01_JUMP, 0, 1, 0, 1);
  for (uint32_t i = 0; i < f->length; i++) {
    if (!l->blocks[i]) {
      continue;
    }
    if (l->blocks[i] != NONE) {
      if (i && l->blocks[i - 1] && !l->bypass[i - 1] &&
          !ends_block(f->code[i - 1].op)) {
        flush_values(l, l->blocks[i], 0);
        if (f->code[i - 1].op == ZX_OP_CLEAR) {
          transfer(l, ZX01_SCOPE_EXIT, 0, l->blocks[i], 0, 0);
        } else {
          transfer(l, ZX01_JUMP, 0, l->blocks[i], 0, 0);
        }
      }
      if (l->bypass[i]) {
        continue;
      }
      flow_block(l, l->blocks[i]);
      live_successors(l, end[l->blocks[i]], &first, &second);
    }
    const ZxInstruction *op = &f->code[i];
    const uint32_t *a = op->args;
    l->line = f->code_lines ? f->code_lines[i] : 0;
    uint32_t v = 0, raw = 0, code = op->op, number = 0;
    /* Literal fields have already been evaluated. A recycled register may
     * escape in another block. Check this definition and both outgoing edges
     * before dropping the allocation, and keep debugger-visible bindings. */
    if (code == ZX_OP_OBJECT && !l->reads[i] && !l->named[a[0]] &&
        !word_bit(first, a[0]) && !word_bit(second, a[0])) {
      continue;
    }
    if ((code == ZX_OP_ARITH && a[1] <= 1 && normalized_sum(l, i)) ||
        (code == ZX_OP_CALL && op->count == 4 && !l->named[a[1]] &&
         (word_fact(&l->ranges, l->value[a[1]]).flags & WORD_IMUL))) {
      WordFact x = word_fact(&l->ranges,
                             l->numbers[a[2]] ? l->numbers[a[2]] - 1 : l->value[a[2]]);
      WordFact y = word_fact(&l->ranges,
                             l->numbers[a[3]] ? l->numbers[a[3]] - 1 : l->value[a[3]]);
      int mul = code == ZX_OP_CALL;
      if ((mul ? has_word(x) && has_word(y) : has_bits(x) && has_bits(y)) &&
          (mul || ((x.flags & (WORD_UNSIGNED | WORD_SIGNED)) &&
                   (y.flags & (WORD_UNSIGNED | WORD_SIGNED))))) {
        uint32_t left = word_bits(l, x), right = word_bits(l, y);
        uint32_t kind = mul ? ZX01_MUL : a[1] ? ZX01_SUB : ZX01_ADD;
        raw = instruction(l, kind, ZX01_I32, 2, (uint32_t[]){left, right});
        v = box_word(
            l, raw,
            (WordFact){.flags = WORD_NUMBER | (mul ? WORD_SIGNED : WORD_UNSIGNED),
                       .possible = UINT32_MAX});
        l->numbers[a[0]] = word_result(l, v);
        write_value(l, a[0], v);
        continue;
      }
    }
    /* Raw IDs come from checked parameters or a local or dominating
       definition. Never infer types from source names. */
    if (code == ZX_OP_ARITH && a[1] <= 4 && l->numbers[a[2]] && l->numbers[a[3]]) {
      raw = number_arithmetic(l, a[1], l->numbers[a[2]] - 1, l->numbers[a[3]] - 1,
                              l->counters ? l->counters[i] : 0);
      l->numbers[a[0]] = raw + 1;
      write_value(l, a[0], NONE);
      continue;
    }
    /* The function an operator names converts other values. Two Numbers never
       call it. */
    if (code == ZX_OP_ARITH && a[1] >= 12 && a[1] <= 17 && l->numbers[a[2]] &&
        l->numbers[a[3]]) {
      uint32_t left = l->numbers[a[2]] - 1, right = l->numbers[a[3]] - 1;
      v = lower_word(l, a[1], left, right);
      l->numbers[a[0]] = v == left || v == right ? v + 1 : word_result(l, v);
      write_value(l, a[0], NONE);
      continue;
    }
    if ((code == ZX_OP_ARITH || code == ZX_OP_UNARY) && a[1] >= NUMERIC) {
      uint32_t x = read_typed(l, a[2], ZX01_F64);
      uint32_t y = code == ZX_OP_ARITH ? read_typed(l, a[3], ZX01_F64) : x;
      l->numbers[a[0]] = numeric_operation(l, a[1], x, y) + 1;
      write_value(l, a[0], NONE);
      continue;
    }
    if (code == ZX_OP_UNARY && a[1] == 1 && l->numbers[a[2]]) {
      raw = EMIT(NEG, F64, l->numbers[a[2]] - 1);
      l->numbers[a[0]] = raw + 1;
      write_value(l, a[0], NONE);
      continue;
    }
    if (code == ZX_OP_ARITH && a[1] >= 6 && a[1] <= 11 && l->numbers[a[2]] &&
        l->numbers[a[3]]) {
      uint32_t predicate = comparison_predicate(a[1]);
      raw = number_compare(l, predicate, l->numbers[a[2]] - 1, l->numbers[a[3]] - 1);
      uint32_t reg = a[0];
      l->numbers[reg] = 0;
      /* A sole adjacent branch can consume the bool directly. The frontend
         branches on false, whereas the wire format lists the true edge first. */
      if (i + 1 < f->length && l->blocks[i + 1] == NONE && op[1].op == ZX_OP_BRANCH &&
          op[1].args[0] == reg && l->uses[reg] == 1 && !l->flow[reg] &&
          l->spill[reg] == NONE) {
        uint32_t yes = l->blocks[i + 2], no = l->blocks[op[1].args[1]];
        flush_values(l, yes, no);
        transfer(l, ZX01_BRANCH, raw, yes, no, 0);
        ++i;
      } else if (l->named[reg]) {
        write_value(l, reg, EMIT(BOX, DYN, raw));
      } else {
        write_typed(l, reg, raw, ZX01_BOOL);
      }
      continue;
    }
    /* Logical negation of a proved bool stays typed. */
    if (code == ZX_OP_UNARY && a[1] == 0 && !l->named[a[0]] &&
        l->typed[a[2]] == ZX01_BOOL) {
      write_typed(l, a[0], EMIT(NOT, BOOL, l->value[a[2]]), ZX01_BOOL);
      continue;
    }
    if (code == ZX_OP_UNARY && a[1] == 3 && l->numbers[a[2]]) {
      uint32_t bits = word_bits(l, word_fact(&l->ranges, l->numbers[a[2]] - 1));
      raw = EMIT(XOR, I32, bits, EMIT(CONST, I32, UINT32_MAX));
      l->numbers[a[0]] = EMIT(CONVERT, F64, 3, raw) + 1;
      write_value(l, a[0], NONE);
      continue;
    }
    if (code == ZX_OP_UNARY && a[1] == 2 && l->numbers[a[2]]) {
      l->numbers[a[0]] = l->numbers[a[2]];
      write_value(l, a[0], NONE);
      continue;
    }
    switch (code) {
    case ZX_OP_CLEAR:
      for (uint32_t j = 0; j < a[1]; j++) {
        uint32_t reg = a[0] + j;
        if (l->spill[reg] != NONE) {
          EMIT(SET, VOID, l->spill[reg], l->nil);
        }
        l->value[reg] = l->nil;
        l->numbers[reg] = l->dirty[reg] = l->typed[reg] = 0;
      }
      continue;
    case ZX_OP_LINE:
      EMIT(LINE, VOID, a[0]);
      continue;
    case ZX_OP_UNDEFINED:
      v = l->nil;
      break;
    case ZX_OP_NULL:
      v = instruction(l, ZX01_NULL, ZX01_DYN, 0, NULL);
      break;
    case ZX_OP_I32: {
      /* A binary dependency is decoded to register operations before linking.
       * Restore its typed operands rather than encoding an opaque intrinsic. */
      if (a[1] == ZX01_CONVERT && a[2] >= 5) {
        if (!l->numbers[a[3]]) {
          zx_error("ZX01 missing conversion input");
        }
        raw = EMIT(CONVERT, I32, a[2], l->numbers[a[3]] - 1);
      } else {
        uint32_t x = word_operand(l, a[3]);
        if (a[1] == ZX01_CONVERT) {
          raw = EMIT(CONVERT, F64, a[2], x);
          number = raw + 1;
          v = NONE;
          break;
        }
        uint32_t y = word_operand(l, a[4]);
        raw = a[1] == ZX01_COMPARE
                  ? EMIT(COMPARE, BOOL, a[2], x, y)
                  : instruction(l, a[1], ZX01_I32, a[1] == ZX01_NEG ? 1 : 2,
                                (uint32_t[]){x, y});
      }
      v = EMIT(BOX, DYN, raw);
      break;
    }
    case ZX_OP_NUMBER:
      raw = EMIT(CONST, F64, a[1], a[2]);
      number = raw + 1;
      v = NONE;
      break;
    case ZX_OP_BOOLEAN:
      raw = EMIT(CONST, BOOL, a[1]);
      if (!l->named[a[0]]) {
        write_typed(l, a[0], raw, ZX01_BOOL);
        continue;
      }
      v = EMIT(BOX, DYN, raw);
      break;
    case ZX_OP_STRING:
      raw = EMIT(STRING, TEXT, a[1]);
      v = EMIT(BOX, DYN, raw);
      break;
    case ZX_OP_NATIVE:
    case ZX_OP_SERVICE:
    case ZX_OP_VALUE_SERVICE:
      raw = EMIT(HOST_BIND, FN, l->imports[zx01_interface(code)][a[1]] - 1);
      v = EMIT(BOX, DYN, raw);
      break;
    case ZX_OP_RESOURCE:
      raw = EMIT(RESOURCE, BYTES, a[1]);
      v = EMIT(BOX, DYN, raw);
      break;
    case ZX_OP_MOVE:
      if (l->typed[a[1]] && !l->named[a[0]]) {
        write_typed(l, a[0], l->value[a[1]], l->typed[a[1]]);
        continue;
      }
      v = read_value(l, a[1]);
      number = l->numbers[a[1]];
      break;
    case ZX_OP_GLOBAL_GET: {
      uint32_t type = slot_type(l, a[1], a[2]);
      if (type != ZX01_DYN) {
        uint32_t get = accessor(l->link, f->module, a[1], a[2], 0);
        uint32_t words[2] = {a[1], a[2]};
        write_typed(l, a[0],
                    get == NONE ? instruction(l, ZX01_GLOBAL_GET, type, 2, words)
                                : instruction(l, ZX01_CALL, type, 1, &get),
                    type);
        continue;
      }
      int boxed;
      uint32_t result = inline_leaf(l, &i, &inline_budget, &boxed);
      if (result) {
        a = f->code[i].args;
        number = boxed ? 0 : result;
        v = boxed ? result - 1 : NONE;
        break;
      }
      uint32_t id = accessor(l->link, f->module, a[1], a[2], 0);
      v = id == NONE ? EMIT(GLOBAL_GET, DYN, a[1], a[2]) : EMIT(CALL, DYN, id);
      break;
    }
    case ZX_OP_GLOBAL_SET: {
      uint32_t type = slot_type(l, a[0], a[1]);
      if (type != ZX01_DYN) {
        uint32_t set = accessor(l->link, f->module, a[0], a[1], 1);
        uint32_t words[3] = {a[0], a[1], read_typed(l, a[2], type)};
        if (set == NONE) {
          instruction(l, ZX01_GLOBAL_SET, ZX01_VOID, 3, words);
        } else {
          EMIT(CALL, VOID, set, words[2]);
        }
        continue;
      }
      uint32_t id = accessor(l->link, f->module, a[0], a[1], 1);
      v = read_value(l, a[2]);
      if (id == NONE) {
        EMIT(GLOBAL_SET, VOID, a[0], a[1], v);
      } else {
        EMIT(CALL, VOID, id, v);
      }
      continue;
    }
    case ZX_OP_I32_ARGUMENT:
    case ZX_OP_TYPED_ARGUMENT:
      /* A decoded image reads its typed parameters with these. */
      if (l->pack || a[1] >= f->arity || !typed_parameter(f, a[1])) {
        zx_error("ZX01 untyped parameter %u read as a typed argument", a[1]);
      }
      write_typed(l, a[0], l->locals[a[1]], typed_parameter(f, a[1]));
      continue;
    case ZX_OP_LOCAL_GET:
      if (!l->pack && a[1] < f->arity && typed_parameter(f, a[1])) {
        write_typed(l, a[0], l->locals[a[1]], parameter(f, a[1]));
        continue;
      }
      if (!l->cell[a[1]]) {
        v = l->locals[a[1]];
        number = l->local_numbers[a[1]];
      } else {
        v = EMIT(GET, DYN, l->locals[a[1]]);
      }
      break;
    case ZX_OP_CAPTURE_GET:
      v = EMIT(GET, DYN, l->captures[a[1]]);
      break;
    case ZX_OP_CELL_LOCAL:
    case ZX_OP_CELL_CAPTURE:
      /* The frontends assemble captures immediately before CLOSURE. A
         temporary can share a register number with a named Lua local in
         another scope. Keep its cell identity in SSA, outside the local's
         dynamic spill slot, until the closure consumes it. */
      l->value[a[0]] = code == ZX_OP_CELL_LOCAL ? l->locals[a[1]] : l->captures[a[1]];
      l->dirty[a[0]] = l->numbers[a[0]] = 0;
      continue;
    case ZX_OP_LOCAL_NEW:
    case ZX_OP_LOCAL_SET:
      v = read_value(l, a[1]);
      if (!l->cell[a[0]]) {
        l->locals[a[0]] = v;
        l->local_numbers[a[0]] = l->numbers[a[1]];
      } else if (code == ZX_OP_LOCAL_NEW) {
        EMIT(RENEW, VOID, l->locals[a[0]], v);
      } else {
        EMIT(SET, VOID, l->locals[a[0]], v);
      }
      continue;
    case ZX_OP_CAPTURE_SET:
      v = read_value(l, a[1]);
      EMIT(SET, VOID, l->captures[a[0]], v);
      continue;
    case ZX_OP_DIRECT: {
      int boxed;
      uint32_t result = inline_direct_leaf(l, op, &inline_budget, &boxed);
      if (result) {
        number = boxed ? 0 : result;
        v = boxed ? result - 1 : NONE;
        break;
      }
      v = direct_call(l, a[1], op);
      if (v == NONE) {
        const ZxFunction *target = &l->link->program->functions[a[1]];
        uint32_t k = 0;
        while (k < target->arity && k + 2 < op->count &&
               (!typed_parameter(target, k) ||
                l->typed[a[k + 2]] == parameter(target, k))) {
          k++;
        }
        char name[64] = {0};
        ZxValue text = l->link->program->strings[target->name];
        for (size_t c = 0; text.type == ZX_STRING && c < text.heap->length && c < 63;
             c++) {
          name[c] = (char)text.heap->text[c];
        }
        zx_error(
            "ZX01 invalid linked direct call to function %u %s (arity %u, %u operands, "
            "module %u, init %u, parameter %u tag %u holds %u, tags %u %u, packs %u, "
            "from module %u)",
            a[1], name, target->arity, op->count - 2, target->module,
            l->link->program->modules[target->module].init == a[1], k,
            k < target->arity ? target->parameters[k] : 0,
            k + 2 < op->count ? l->typed[a[k + 2]] : 0,
            target->arity > 0 ? target->parameters[0] : 0,
            target->arity > 1 ? target->parameters[1] : 0, l->packs[a[1]], f->module);
      }
      uint32_t type = typed_result(&l->link->program->functions[a[1]]);
      if (zx01_scalar(type)) {
        write_typed(l, a[0], v, type);
        continue;
      }
      break;
    }
    case ZX_OP_CLOSURE: {
      uint32_t reg = a[0];
      const ZxInstruction *call = op + 1;
      v = NONE;
      if (op->count == 2 && i + 1 < f->length && l->blocks[i + 1] == NONE &&
          !l->named[reg] && l->uses[reg] == 1 && call->op == ZX_OP_CALL &&
          call->args[1] == reg) {
        v = direct_call(l, a[1], call);
      }
      if (v != NONE) {
        l->numbers[a[0]] = 0;
        a = f->code[++i].args;
        uint32_t type = typed_result(&l->link->program->functions[op->args[1]]);
        if (zx01_scalar(type)) {
          write_typed(l, a[0], v, type);
          continue;
        }
        break;
      }
      uint32_t *args = operands(l, op->count - 1);
      args[0] = a[1];
      for (uint32_t k = 2; k < op->count; k++) {
        if (l->value[a[k]] == NONE) {
          zx_error("ZX01 missing closure cell");
        }
        args[k - 1] = l->value[a[k]];
      }
      raw = instruction(l, ZX01_CLOSURE, ZX01_FN, op->count - 1, args);
      v = EMIT(BOX, DYN, raw);
      break;
    }
    case ZX_OP_ARGUMENT:
    case ZX_OP_VARARGS:
      /* The reader projects fixed parameters into registers as ARGUMENT too.
         When linking a decoded image, reuse the immutable entry value, even
         if the corresponding mutable local has since been assigned. */
      if (!l->pack && code == ZX_OP_ARGUMENT && a[1] < f->arity) {
        uint32_t type = parameter(f, a[1]);
        uint32_t typed = typed_parameter(f, a[1]);
        if (typed) {
          /* A decoded image materializes a typed parameter as ARGUMENT too.
             Keep the raw exact-typed value so later typed reads and the
             MOVEs that carry it preserve the type. */
          write_typed(l, a[0], a[1], typed);
          continue;
        }
        if (l->precise && !l->named[a[0]] && type == ZX01_BOOL) {
          write_typed(l, a[0], a[1], ZX01_BOOL);
          continue;
        }
        v = type == ZX01_DYN ? a[1] : EMIT(BOX, DYN, a[1]);
        if (type == ZX01_F64) {
          number = a[1] + 1;
        }
        break;
      }
      if (l->pack && l->init) {
        /* A module initializer always receives zero arguments. */
        v = code == ZX_OP_ARGUMENT ? l->nil : EMIT(INTRINSIC, DYN, ZX_OP_VARARGS, 0);
        break;
      }
      if (!l->pack) {
        zx_error(
            "ZX01 unexpected argument pack in module %u (result %u, arity %u, op %u)",
            f->module, f->result, f->arity, code);
      }
      v = code == ZX_OP_ARGUMENT ? EMIT(ARGUMENT, DYN, 0, a[1])
                                 : EMIT(REST, DYN, 0, a[1]);
      break;
    case ZX_OP_TYPED: {
      int unary = a[2] == ZX01_NEG || ZX01_FLOAT_UNARY(a[2]);
      uint32_t x = read_typed(l, a[3], a[1]);
      uint32_t y = unary ? x : read_typed(l, a[4], a[1]);
      uint32_t words[2] = {x, y};
      write_typed(l, a[0], instruction(l, a[2], a[1], unary ? 1 : 2, words), a[1]);
      continue;
    }
    case ZX_OP_TYPED_COMPARE: {
      uint32_t x = read_typed(l, a[3], a[1]), y = read_typed(l, a[4], a[1]);
      write_typed(l, a[0], EMIT(COMPARE, BOOL, a[2], x, y), ZX01_BOOL);
      continue;
    }
    case ZX_OP_TYPED_CONVERT: {
      uint32_t words[2] = {a[1], read_typed(l, a[4], a[2])};
      uint32_t id = a[1] == 9 ? instruction(l, ZX01_BITS, a[3], 1, words + 1)
                              : instruction(l, ZX01_CONVERT, a[3], 2, words);
      write_typed(l, a[0], id, a[3]);
      continue;
    }
    case ZX_OP_TYPED_CONST: {
      uint32_t n = a[1] == ZX01_I64 || a[1] == ZX01_F64 ? 2 : 1;
      write_typed(l, a[0], instruction(l, ZX01_CONST, a[1], n, a + 2), a[1]);
      continue;
    }
    case ZX_OP_TYPED_SELECT: {
      uint32_t type = l->typed[a[2]];
      if (!type || type != l->typed[a[3]]) {
        /* Decoded Number and boolean values may live in dynamic spills.
         * Select those aliases without inventing a raw operand type. */
        uint32_t words[3] = {read_typed(l, a[1], ZX01_BOOL), read_value(l, a[2]),
                             read_value(l, a[3])};
        v = instruction(l, ZX01_SELECT, ZX01_DYN, 3, words);
        break;
      }
      uint32_t words[3] = {read_typed(l, a[1], ZX01_BOOL), read_typed(l, a[2], type),
                           read_typed(l, a[3], type)};
      write_typed(l, a[0], instruction(l, ZX01_SELECT, type, 3, words), type);
      continue;
    }
    case ZX_OP_TYPED_UNBOX: {
      if (l->typed[a[2]] == a[1] || (a[1] == ZX01_F64 && l->numbers[a[2]])) {
        write_typed(l, a[0], read_typed(l, a[2], a[1]), a[1]);
        continue;
      }
      uint32_t x = read_value(l, a[2]);
      write_typed(l, a[0], instruction(l, ZX01_UNBOX, a[1], 1, &x), a[1]);
      continue;
    }
    case ZX_OP_TYPED_LOAD: {
      uint32_t type = zx01_load_type(a[1]);
      uint32_t words[2] = {a[1], read_typed(l, a[2], ZX01_I32)};
      uint32_t id = instruction(l, ZX01_LOAD, type, 2, words);
      if (type == ZX01_DYN) {
        v = id;
        break;
      }
      write_typed(l, a[0], id, type);
      continue;
    }
    case ZX_OP_TYPED_STORE: {
      uint32_t type = zx01_store_type(a[0]);
      uint32_t words[3] = {a[0], read_typed(l, a[1], ZX01_I32), 0};
      words[2] = type == ZX01_DYN ? read_value(l, a[2]) : read_typed(l, a[2], type);
      instruction(l, ZX01_STORE, ZX01_VOID, 3, words);
      continue;
    }
    case ZX_OP_TYPED_MEMORY: {
      uint32_t types[3], result, words[4] = {a[1]};
      uint32_t count = zx01_memory_shape(a[1], types, &result);
      for (uint32_t k = 0; k < count; k++) {
        words[k + 1] = types[k] == ZX01_DYN ? read_value(l, a[k + 2])
                                            : read_typed(l, a[k + 2], types[k]);
      }
      uint32_t id = instruction(l, ZX01_MEMORY, result, count + 1, words);
      if (result == ZX01_DYN) {
        v = id;
        break;
      }
      if (result) {
        write_typed(l, a[0], id, result);
      } else {
        write_value(l, a[0], l->nil);
      }
      continue;
    }
    case ZX_OP_JUMP:
      flush_values(l, l->blocks[a[0]], 0);
      transfer(l, ZX01_JUMP, 0, l->blocks[a[0]], 0, 0);
      continue;
    case ZX_OP_BRANCH:
      /* The frontend branches on false; the wire lists the true edge first. */
      if (l->typed[a[0]] == ZX01_BOOL) {
        v = l->value[a[0]];
        flush_values(l, l->blocks[a[1]], l->blocks[i + 1]);
        transfer(l, ZX01_BRANCH, v, l->blocks[i + 1], l->blocks[a[1]], 0);
        continue;
      }
      v = read_value(l, a[0]);
      flush_values(l, l->blocks[a[1]], l->blocks[i + 1]);
      raw = EMIT(INTRINSIC, DYN, ZX_OP_UNARY, 0, v);
      v = EMIT(UNBOX, BOOL, raw);
      transfer(l, ZX01_BRANCH, v, l->blocks[a[1]], l->blocks[i + 1], 0);
      continue;
    case ZX_OP_THROW:
      v = read_value(l, a[0]);
      EMIT(THROW, VOID, v);
      continue;
    case ZX_OP_RETURN:
      if (l->init || typed_result(f) == ZX01_VOID) {
        instruction(l, ZX01_RETURN, ZX01_VOID, 0, NULL);
      } else if (typed_result(f) != ZX01_DYN) {
        v = read_typed(l, a[0], typed_result(f));
        EMIT(RETURN, VOID, v);
      } else {
        v = read_value(l, a[0]);
        EMIT(RETURN, VOID, v);
      }
      continue;
    default: {
      const char *roles = zx01_roles(code);
      if (!roles) {
        zx_error("ZX01 unsupported operation %u in module %u at instruction %u", code,
                 f->module, i);
      }
      int setter = zx01_setter(code);
      size_t n = (size_t)op->count + setter;
      uint32_t *args = operands(l, n);
      args[0] = code;
      for (uint32_t k = 1; k < n; k++) {
        uint32_t x = a[k - setter];
        args[k] = zx01_role(code, roles, k - 1) == 'v' ? read_value(l, x) : x;
      }
      v = instruction(l, ZX01_INTRINSIC, setter ? ZX01_VOID : ZX01_DYN, n, args);
      if (setter) {
        continue;
      }
      /* An operation that names no function proves some results even with
       * dynamic operands: comparisons return bool, not is a plain truth check,
       * and plus takes only numbers. A bitwise operation or complement with
       * one Number operand cannot return BigInt, because mixing throws, so
       * its result is a Number too. Joins, the other arithmetic and minus can
       * produce strings or BigInt, so only the fast paths above type those.
       * A named function returns what it likes; a frontend that knows its
       * result adds the check. The intrinsic still ran, so the unbox
       * keeps behavior bit-identical while the next operation stays typed
       * instead of re-boxing through the dynamic value. */
      uint32_t proof = 0;
      switch (code) {
      case ZX_OP_UNARY:
        proof = a[1] == 0                              ? ZX01_BOOL
                : op->count > 3                        ? 0
                : a[1] == 2                            ? ZX01_F64
                : a[1] == 3 && number_operand(l, a[2]) ? ZX01_F64
                                                       : 0;
        break;
      case ZX_OP_ARITH:
        proof = a[1] == 6 || a[1] == 7    ? ZX01_BOOL
                : op->count > 4           ? 0
                : a[1] >= 8 && a[1] <= 11 ? ZX01_BOOL
                : a[1] >= 12 && a[1] <= 17 &&
                        (number_operand(l, a[2]) || number_operand(l, a[3]))
                    ? ZX01_F64
                    : 0;
        break;
      default:
        break;
      }
      if (proof == ZX01_BOOL) {
        uint32_t bool_id = EMIT(UNBOX, BOOL, v);
        if (l->named[a[0]]) {
          write_value(l, a[0], EMIT(BOX, DYN, bool_id));
        } else {
          write_typed(l, a[0], bool_id, ZX01_BOOL);
        }
        continue;
      }
      if (proof == ZX01_F64) {
        number = word_result(l, v);
        if (!number) {
          number = EMIT(UNBOX, F64, v) + 1;
        }
      }
    }
    }
    l->numbers[a[0]] = number;
    write_value(l, a[0], v);
  }
  free(promoted.code);
  free(promoted.words);
  free(promoted.lines);
  l->fn = source;
  free(l->counters);
  l->typed = l->entry_types = l->entry_words = l->counters = NULL;
  l->edge_raw = NULL;
  l->link->types = l->types;
  l->link->types.size = 0;
  free(l->expressions);
  free(l->ranges.values);
}

#undef EMIT

/* A short sequence of scalar definitions already gives an SSA block once
   register reads are replaced by their defining IDs. Keep the same constant
   folding, dead-code elimination and source-line handling as larger graphs.
   The caller discards partial output when the general importer is needed. */
static int lower_scalar_block(const ZxFunction *f, const ZxProgram *p,
                              const uint32_t *packs, Graph *graph, Graph *locations,
                              Graph *value_types, int *clean, uint32_t *values) {

  enum { LIMIT = 32 };

  if (f->decoded || f->captures || f->debug_info || f->debug_scope ||
      f->locals != f->arity || f->arity > LIMIT || !f->length || f->registers > LIMIT ||
      f->length > LIMIT - f->arity || !zx01_scalar(typed_result(f))) {
    return 0;
  }
  uint32_t ids[LIMIT], types[LIMIT] = {0}, parameters[LIMIT], out[LIMIT + 1];
  for (uint32_t i = 0; i < f->arity; i++) {
    parameters[i] = typed_parameter(f, i);
    if (!zx01_scalar(parameters[i])) {
      return 0;
    }
  }
  IrSignature entry = {parameters, f->arity};
  IrBuilder builder = ir_begin(graph, value_types, typed_result(f), &entry, 1);
  ir_position(&builder, 0);
  uint32_t *lines = reserve(locations, f->length);
  /* One bit per SSA value, including arguments. In a straight block every
     definition is live if every result has a later use. Defer possible
     folds to ir_optimize, which may expose further dead definitions. */
  uint32_t made = 0, unused = 0, constants = 0, seen = 0;
  int fold = 0;
  for (uint32_t i = 0; i < f->length; i++) {
    const ZxInstruction *op = &f->code[i];
    const uint32_t *a = op->args;
    if (!op->count || a[0] >= f->registers) {
      return 0;
    }
    uint32_t dst = a[0], type, code, n;
    switch (op->op) {
    case ZX_OP_LOCAL_GET:
      if (op->count != 2 || a[1] >= f->arity) {
        return 0;
      }
      ids[dst] = a[1];
      types[dst] = parameters[a[1]];
      continue;
    case ZX_OP_MOVE:
      if (op->count != 2 || a[1] >= f->registers || !types[a[1]]) {
        return 0;
      }
      ids[dst] = ids[a[1]];
      types[dst] = types[a[1]];
      continue;
    case ZX_OP_TYPED_CONST:
      if (op->count != 4 || !zx01_scalar(a[1])) {
        return 0;
      }
      code = ZX01_CONST;
      type = a[1];
      n = type == ZX01_F64 || type == ZX01_I64 ? 2 : 1;
      out[0] = a[2];
      fold |= type == ZX01_I32 && (a[2] <= 1 || a[2] == UINT32_MAX);
      if (n == 2) {
        out[1] = a[3];
      }
      break;
    case ZX_OP_TYPED:
      if (op->count != 5 || a[2] < ZX01_ADD || a[2] > ZX01_ASHR || !zx01_scalar(a[1]) ||
          a[3] >= f->registers || a[4] >= f->registers || types[a[3]] != a[1] ||
          types[a[4]] != a[1]) {
        return 0;
      }
      code = a[2];
      type = a[1];
      n = 2;
      out[0] = ids[a[3]];
      out[1] = ids[a[4]];
      fold |= out[0] == out[1] || code >= ZX01_SHL ||
              ((constants & (1u << out[0])) && (constants & (1u << out[1])));
      unused &= ~((1u << out[0]) | (1u << out[1]));
      break;
    case ZX_OP_TYPED_CONVERT:
      if (op->count != 5 || a[1] == 9 || !zx01_scalar(a[3]) || !a[2] ||
          a[4] >= f->registers || types[a[4]] != a[2]) {
        return 0;
      }
      code = ZX01_CONVERT;
      type = a[3];
      n = 2;
      out[0] = a[1];
      out[1] = ids[a[4]];
      fold |= (constants & (1u << out[1])) != 0;
      unused &= ~(1u << out[1]);
      break;
    case ZX_OP_DIRECT: {
      if (op->count < 2 || op->count > f->arity + 2 || a[1] >= p->function_count ||
          packs[a[1]]) {
        return 0;
      }
      const ZxFunction *target = &p->functions[a[1]];
      type = typed_result(target);
      if (target->captures || !zx01_scalar(type) || target->result == ZX_RESULT_ASYNC ||
          p->modules[target->module].init == a[1] || target->arity != op->count - 2) {
        return 0;
      }
      code = ZX01_CALL;
      n = target->arity + 1;
      out[0] = a[1];
      for (uint32_t k = 0; k < target->arity; k++) {
        uint32_t reg = a[k + 2];
        if (reg >= f->registers || !types[reg] ||
            types[reg] != typed_parameter(target, k)) {
          return 0;
        }
        out[k + 1] = ids[reg];
        unused &= ~(1u << ids[reg]);
      }
      break;
    }
    case ZX_OP_RETURN:
      if (op->count != 1 || types[dst] != typed_result(f)) {
        return 0;
      }
      ir_return(&builder, ids[dst]);
      lines[made] = 0;
      *values = ir_finish(&builder);
      *clean = !fold && !(unused & ~(1u << ids[dst]));
      /* The shared verifier checks one line slot per instruction. */
      locations->size = made + 1;
      return 1;
    default:
      return 0;
    }
    types[dst] = type;
    /* An exact match needs the same opcode and first operand. A bit
     * collision only costs a search, always followed by the full check. */
    uint32_t bit = 1u << ((code + out[0]) & 31);
    if ((seen & bit) && reusable(code, type)) {
      const uint32_t *prev = graph->words + builder.current + 1;
      const uint32_t *start = graph->words + graph->size;
      uint32_t header = ir_header(code, type, n);
      uint32_t j = 0;
      while (prev < start &&
             (*prev != header || prev[1] != out[0] || (n == 2 && prev[2] != out[1]))) {
        prev += 1 + (*prev >> 16);
        j++;
      }
      if (prev < start) {
        ids[dst] = f->arity + j;
        continue;
      }
    }
    seen |= bit;
    ids[dst] = ir_append(&builder, code, type, out, n);
    unused |= 1u << ids[dst];
    if (code == ZX01_CONST) {
      constants |= 1u << ids[dst];
    }
    /* Only scalar computations and calls reach here. Retain the source
     * line for calls and trapping operations without building a CleanOp. */
    uint32_t line = f->code_lines ? f->code_lines[i] : 0;
    if (line && !ir_pure(code, type, out)) {
      lines[made++] = line;
    } else {
      lines[made++] = 0;
    }
  }
  return 0;
}

/* Both register paths fill one borrowed body and line table. Only the
 * straight-line path can prove that optimization would be redundant.
 * Every result still passes the shared verifier before packing. */
static uint32_t ir_import_registers(Linkage *link, uint32_t id, int init,
                                    uint32_t **imports, const uint32_t *packs,
                                    Graph *body, Graph *lines, int *clean) {
  const ZxFunction *fn = &link->program->functions[id];
  uint32_t values;
  if (!init && !packs[id] &&
      lower_scalar_block(fn, link->program, packs, body, lines, &link->operands, clean,
                         &values)) {
    return values;
  }
  body->size = lines->size = 0;
  *clean = 0;
  Lower lower = {.fn = fn,
                 .out = body,
                 .link = link,
                 .types = link->types,
                 .imports = imports,
                 .init = init,
                 .packs = packs,
                 .pack = packs[id],
                 .lines = lines};
  lower_function(&lower);
  return lower.next;
}

#undef ENTRY_BOTH
#endif
