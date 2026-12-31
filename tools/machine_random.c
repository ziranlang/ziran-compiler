/* Programs to test machine code with, see machine_random.h. */
#include "machine_random.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { POOL = 6, OBJECTS = 4, OBJECT_SIZE = 64, FUNCTIONS = 9, GLOBAL_SIZE = 128 };

/* Small structs that the program only uses by their fields or as a whole, as most of
 * the structs in C programs are. The first ones begin with the same 16 bytes. */
enum { SMALL = 6, PAIRS = 5 };

static const unsigned char small_sizes[SMALL] = {16, 16, 16, 24, 24, 8};

/* What a function of the program takes and gives. */
typedef struct {
  uint32_t symbol;
  MachineValue parameters[8], result;
  uint32_t count;
} Shape;

typedef struct {
  MachineUnit *u;
  MachineFunction *f;
  uint64_t state;
  uint32_t print, format, fuel, bytes, zeroes, constants, thread, table, sum, jump;
  uint32_t known, set_jump, long_jump, environment, arrays[2];
  Shape shapes[FUNCTIONS];
  unsigned level; /* the index of the function being made; it calls only later ones */
  unsigned calls, depth;
  uint32_t pool[MT_TYPES][POOL]; /* registers with values that may be printed */
  uint32_t pointers[OBJECTS + 4], pointer_count; /* to OBJECT_SIZE bytes each */
  uint32_t small[SMALL];                         /* addresses */
} Maker;

static uint32_t pick(Maker *m, uint32_t below) {
  m->state ^= m->state << 13;
  m->state ^= m->state >> 7;
  m->state ^= m->state << 17;
  return (uint32_t)((m->state * 0x9e3779b97f4a7c15u >> 33) % below);
}

static uint64_t bits(Maker *m) {
  static const uint64_t special[] = {0,
                                     1,
                                     2,
                                     7,
                                     8,
                                     31,
                                     32,
                                     63,
                                     0x7f,
                                     0x80,
                                     0xff,
                                     0x7fff,
                                     0x8000,
                                     0xffff,
                                     0x7fffffff,
                                     0x80000000,
                                     0xffffffff,
                                     0x100000000,
                                     0x7fffffffffffffff,
                                     0x8000000000000000,
                                     ~(uint64_t)0};
  if (pick(m, 3)) {
    return special[pick(m, sizeof special / sizeof *special)];
  }
  uint64_t high = pick(m, 0x7fffffff);
  return (high << 33 ^ (uint64_t)pick(m, 0x7fffffff) << 11 ^ pick(m, 4096)) >>
         pick(m, 64);
}

/* ---------- operations ---------- */

static uint32_t new_register(Maker *m, unsigned type) {
  return machine_register(m->f, type);
}

static uint32_t operate(Maker *m, unsigned op, unsigned type, uint32_t a, uint32_t b) {
  uint32_t to = new_register(m, op == MO_COMPARE ? MT_I32 : type);
  machine_op(m->f, op, type, to, a, b);
  return to;
}

static uint32_t constant(Maker *m, unsigned type, uint64_t value) {
  uint32_t to = new_register(m, type);
  machine_op(m->f, MO_CONST, type, to, MACHINE_NONE, MACHINE_NONE)->value =
      (int64_t)value;
  return to;
}

static uint32_t compare(Maker *m, unsigned kind, unsigned type, uint32_t a,
                        uint32_t b) {
  uint32_t to = operate(m, MO_COMPARE, type, a, b);
  m->f->code[m->f->count - 1].kind = (unsigned char)kind;
  return to;
}

static uint32_t convert(Maker *m, unsigned kind, unsigned from, unsigned to,
                        uint32_t a) {
  uint32_t result = new_register(m, to);
  MachineOp *op = machine_op(m->f, MO_CONVERT, from, result, a, MACHINE_NONE);
  op->kind = (unsigned char)kind;
  op->result = (unsigned char)to;
  return result;
}

static uint32_t choose(Maker *m, unsigned type, uint32_t condition, uint32_t b,
                       uint32_t c) {
  uint32_t to = operate(m, MO_SELECT, type, condition, b);
  m->f->code[m->f->count - 1].c = c;
  return to;
}

static uint32_t address(Maker *m, unsigned op, uint32_t which, int64_t value) {
  uint32_t to = new_register(m, MT_I64);
  machine_op(m->f, op, MT_I64, to, which, MACHINE_NONE)->value = value;
  return to;
}

static uint32_t load(Maker *m, unsigned kind, uint32_t from, int64_t value) {
  static const unsigned char types[ML_KINDS] = {MT_I32, MT_I32, MT_I32, MT_I32, MT_I32,
                                                MT_I64, MT_F32, MT_F64, MT_V128};
  uint32_t to = new_register(m, types[kind]);
  MachineOp *op = machine_op(m->f, MO_LOAD, types[kind], to, from, MACHINE_NONE);
  op->aliases = 1;
  op->kind = (unsigned char)kind;
  op->value = value;
  op->is_volatile = !pick(m, 12);
  return to;
}

static void store(Maker *m, unsigned kind, uint32_t at, int64_t value, uint32_t from) {
  static const unsigned char types[MS_KINDS] = {MT_I32, MT_I32, MT_I32, MT_I64,
                                                MT_F32, MT_F64, MT_V128};
  MachineOp *op = machine_op(m->f, MO_STORE, types[kind], MACHINE_NONE, at, from);
  op->aliases = 1;
  op->kind = (unsigned char)kind;
  op->value = value;
  op->is_volatile = !pick(m, 12);
}

static void jump(Maker *m, uint32_t label) {
  machine_op(m->f, MO_JUMP, 0, MACHINE_NONE, label, MACHINE_NONE);
}

static void branch(Maker *m, uint32_t condition, uint32_t yes, uint32_t no) {
  machine_op(m->f, MO_BRANCH, m->f->types[condition], MACHINE_NONE, condition, yes)->c =
      no;
}

static uint32_t place_new(Maker *m) {
  uint32_t label = machine_label(m->f);
  machine_place(m->f, label);
  return label;
}

/* The value of A, or 0 if it is a NaN, whose bits differ between compilers. */
static uint32_t number(Maker *m, unsigned type, uint32_t a) {
  return choose(m, type, compare(m, MC_EQ, type, a, a), a, constant(m, type, 0));
}

static uint32_t any(Maker *m, unsigned type) {
  return m->pool[type][pick(m, POOL)];
}

/* Gives a register of the pool a new value: often one that other blocks write too. */
static void put(Maker *m, unsigned type, uint32_t value) {
  if (type == MT_F32 || type == MT_F64) {
    value = number(m, type, value);
  }
  machine_op(m->f, MO_COPY, type, any(m, type), value, MACHINE_NONE);
}

/* ---------- statements ---------- */

static void integer_statement(Maker *m) {
  static const unsigned char plain[] = {MO_ADD, MO_SUB, MO_MUL, MO_AND,  MO_OR,
                                        MO_XOR, MO_ADD, MO_SUB, MO_HIGH, MO_UHIGH};
  unsigned type = pick(m, 2) ? MT_I32 : MT_I64;
  uint32_t a = any(m, type), b = pick(m, 3) ? any(m, type) : constant(m, type, bits(m));
  switch (pick(m, 10)) {
  case 8: {
    /* x << n | x >> (width - n), and nearly that */
    uint32_t width = constant(m, MT_I32, (type == MT_I64 ? 64 : 32) - !pick(m, 8));
    uint32_t n = any(m, MT_I32), back;
    if (pick(m, 2)) {
      uint32_t count = pick(m, 64);
      n = constant(m, MT_I32, count);
      back = constant(m, MT_I32, (type == MT_I64 ? 64 : 32) - count + !pick(m, 8));
    } else if (pick(m, 2)) {
      back = operate(m, MO_SUB, MT_I32, width, n);
    } else {
      uint32_t least = constant(m, MT_I32, (type == MT_I64 ? 63 : 31) >> !pick(m, 8));
      back = operate(m, MO_AND, MT_I32, operate(m, MO_NEG, MT_I32, n, MACHINE_NONE),
                     least);
      n = operate(m, MO_AND, MT_I32, n, least);
    }
    uint32_t high = operate(m, MO_SHL, type, a, pick(m, 4) ? n : back);
    uint32_t low = operate(m, MO_SHR, type, pick(m, 8) ? a : b, pick(m, 4) ? back : n);
    unsigned op = pick(m, 2) ? MO_OR : pick(m, 2) ? MO_XOR : MO_ADD;
    put(m, type,
        pick(m, 2) ? operate(m, op, type, high, low) : operate(m, op, type, low, high));
    break;
  }
  case 0: {
    /* A divisor from 1 to 32768 */
    uint32_t low = operate(m, MO_AND, type, b, constant(m, type, 0x7fff));
    uint32_t by = operate(m, MO_ADD, type, low, constant(m, type, 1));
    put(m, type, operate(m, MO_DIV + pick(m, 4), type, a, by));
    break;
  }
  case 1:
    put(m, type,
        operate(m, MO_SHL + pick(m, 3), type, a,
                pick(m, 2) ? any(m, MT_I32) : constant(m, MT_I32, pick(m, 80))));
    break;
  case 2:
    put(m, type, operate(m, pick(m, 2) ? MO_NEG : MO_NOT, type, a, MACHINE_NONE));
    break;
  case 3: {
    uint32_t to = new_register(m, MT_I32);
    unsigned op = MO_CLZ + pick(m, 3);
    uint32_t odd =
        op == MO_POPCOUNT ? a : operate(m, MO_OR, type, a, constant(m, type, 16));
    machine_op(m->f, op, type, to, odd, MACHINE_NONE);
    put(m, MT_I32, to);
    break;
  }
  case 4: {
    uint32_t over = new_register(m, MT_I32), to = new_register(m, type);
    MachineOp *op = machine_op(m->f, MO_OVERFLOW, type, to, a, b);
    op->kind = (unsigned char)pick(m, 6);
    op->c = over;
    put(m, type, to);
    put(m, MT_I32, over);
    break;
  }
  case 5: {
    unsigned size = type == MT_I64 ? 8 : 2 + 2 * pick(m, 2);
    if (size == 2) {
      a = operate(m, MO_AND, type, a, constant(m, type, 0xffff));
    }
    uint32_t to = operate(m, MO_BSWAP, type, a, MACHINE_NONE);
    m->f->code[m->f->count - 1].kind = (unsigned char)size;
    put(m, type, to);
    break;
  }
  default:
    put(m, type, operate(m, plain[pick(m, sizeof plain)], type, a, b));
  }
}

static uint32_t condition(Maker *m) {
  unsigned type = MT_I32 + pick(m, 4);
  if (type == MT_I32 && !pick(m, 3)) {
    return any(m, MT_I32);
  }
  unsigned kinds = type >= MT_F32 ? MC_ULT : MC_KINDS;
  uint32_t b =
      pick(m, 2) ? any(m, type) : constant(m, type, type >= MT_F32 ? 0 : bits(m));
  return compare(m, pick(m, kinds), type, any(m, type), b);
}

static void float_statement(Maker *m) {
  unsigned type = pick(m, 3) ? MT_F64 : MT_F32, other = MT_F32 + MT_F64 - type;
  uint32_t a = any(m, type), b = any(m, type);
  switch (pick(m, 7)) {
  case 0:
    put(m, type, operate(m, pick(m, 2) ? MO_SQRT : MO_ABS, type, a, MACHINE_NONE));
    break;
  case 1:
    put(m, type, operate(m, MO_COPYSIGN, type, a, b));
    break;
  case 2:
    put(m, other, convert(m, MV_FLOAT, type, other, a));
    break;
  case 3:
    put(m, type, operate(m, MO_NEG, type, a, MACHINE_NONE));
    break;
  default:
    put(m, type, operate(m, pick(m, 4) ? MO_ADD + pick(m, 3) : MO_DIV, type, a, b));
  }
}

static void convert_statement(Maker *m) {
  unsigned whole = MT_I32 + pick(m, 2), type = MT_F32 + pick(m, 2);
  switch (pick(m, 7)) {
  case 0:
    put(m, MT_I64,
        convert(m, pick(m, 2) ? MV_SIGN : MV_ZERO, MT_I32, MT_I64, any(m, MT_I32)));
    break;
  case 1:
    put(m, MT_I32, convert(m, MV_WRAP, MT_I64, MT_I32, any(m, MT_I64)));
    break;
  case 2:
    put(m, whole,
        convert(m, MV_S8 + pick(m, 2 + (whole == MT_I64)), whole, whole,
                any(m, whole)));
    break;
  case 3:
    put(m, type,
        convert(m, pick(m, 2) ? MV_SIGNED : MV_UNSIGNED, whole, type, any(m, whole)));
    break;
  case 4: {
    /* Only numbers that every integer type holds: 0 to 1e6 */
    uint32_t size = operate(m, MO_ABS, type, any(m, type), MACHINE_NONE);
    float small = 1e6f;
    double large = 1e6;
    uint64_t limit = 0;
    memcpy(&limit, type == MT_F32 ? (void *)&small : (void *)&large,
           type == MT_F32 ? 4 : 8);
    uint32_t most = constant(m, type, limit);
    uint32_t safe = choose(m, type, compare(m, MC_LT, type, size, most), size, most);
    int negative = pick(m, 2);
    safe = negative ? operate(m, MO_NEG, type, safe, MACHINE_NONE) : safe;
    put(m, whole,
        convert(m, negative || pick(m, 2) ? MV_TO_SIGNED : MV_TO_UNSIGNED, type, whole,
                safe));
    break;
  }
  case 5:
    whole = type == MT_F32 ? MT_I32 : MT_I64;
    put(m, whole, convert(m, MV_BITS, type, whole, any(m, type)));
    break;
  default:
    whole = type == MT_F32 ? MT_I32 : MT_I64;
    put(m, type, convert(m, MV_BITS, whole, type, any(m, whole)));
  }
}

/* An address with SIZE bytes behind it, and the constant that belongs to it. */
static uint32_t place(Maker *m, unsigned size, int64_t *value) {
  uint32_t base;
  uint32_t room = OBJECT_SIZE;
  switch (pick(m, 8)) {
  case 0:
    base = address(m, MO_SYMBOL, m->bytes, 0);
    room = GLOBAL_SIZE;
    break;
  case 1:
    base = address(m, MO_SYMBOL, m->zeroes, 0);
    room = GLOBAL_SIZE;
    break;
  case 2:
    base = address(m, MO_SYMBOL, m->thread, 0);
    break;
  default:
    base = m->pointers[pick(m, m->pointer_count)];
  }
  *value = pick(m, room - size + 1);
  if (pick(m, 3)) {
    *value -= *value % size;
  }
  if (!pick(m, 3)) {
    /* An index from 0 to 3, times a power of two */
    uint32_t shift = pick(m, 4);
    while (size + (3u << shift) > room) {
      shift--;
    }
    uint32_t most = 3u << shift;
    uint32_t index = operate(m, MO_AND, MT_I64, any(m, MT_I64), constant(m, MT_I64, 3));
    index = operate(m, MO_SHL, MT_I64, index, constant(m, MT_I32, shift));
    base = operate(m, MO_ADD, MT_I64, base, index);
    *value = *value > (int64_t)(room - size - most) ? room - size - most : *value;
  }
  return base;
}

static void memory_statement(Maker *m) {
  static const unsigned char sizes[ML_KINDS] = {1, 1, 2, 2, 4, 8, 4, 8, 16};
  static const unsigned char stored[MS_KINDS] = {1, 2, 4, 8, 4, 8, 16};
  int64_t value, other;
  switch (pick(m, 9)) {
  case 0:
  case 1:
  case 2: {
    unsigned kind = pick(m, ML_V128);
    uint32_t at = place(m, sizes[kind], &value);
    uint32_t to = load(m, kind, at, value);
    put(m, m->f->types[to], to);
    break;
  }
  case 3:
  case 4:
  case 5: {
    unsigned kind = pick(m, MS_V128);
    uint32_t at = place(m, stored[kind], &value);
    static const unsigned char types[] = {MT_I32, MT_I32, MT_I32,
                                          MT_I64, MT_F32, MT_F64};
    store(m, kind, at, value, any(m, types[kind]));
    break;
  }
  case 6: {
    /* Whole objects are equal or apart. */
    uint32_t to = m->pointers[pick(m, m->pointer_count)];
    uint32_t from = m->pointers[pick(m, m->pointer_count)];
    MachineOp *op = machine_op(m->f, MO_MOVE, 0, MACHINE_NONE, to, from);
    op->value = 1 + pick(m, OBJECT_SIZE);
    op->kind = (unsigned char)pick(m, 4);
    break;
  }
  case 7: {
    unsigned size = 1 + pick(m, 48);
    uint32_t at = place(m, size, &other);
    at = operate(m, MO_ADD, MT_I64, at, constant(m, MT_I64, (uint64_t)other));
    MachineOp *op = machine_op(m->f, MO_FILL, 0, MACHINE_NONE, at, MACHINE_NONE);
    op->value = size;
    op->kind = (unsigned char)pick(m, 256);
    break;
  }
  default: {
    unsigned size = 1u << pick(m, 4), type = size == 8 ? MT_I64 : MT_I32;
    unsigned kind = pick(m, MA_KINDS);
    uint32_t to =
        kind == MA_STORE || !pick(m, 3) ? MACHINE_NONE : new_register(m, type);
    if (kind == MA_LOAD && to == MACHINE_NONE) {
      to = new_register(m, type);
    }
    uint32_t b = kind == MA_LOAD ? MACHINE_NONE : any(m, type);
    uint32_t c = kind == MA_COMPARE ? any(m, type) : MACHINE_NONE;
    MachineOp *op = machine_op(m->f, MO_ATOMIC, type, to,
                               m->pointers[pick(m, m->pointer_count)], b);
    op->kind = (unsigned char)kind;
    op->size = (unsigned char)size;
    op->value = size * pick(m, OBJECT_SIZE / size);
    op->c = c;
    if (to != MACHINE_NONE) {
      put(m, type, to);
    }
  }
  }
}

static void vector_statement(Maker *m) {
  static const unsigned char pairs[] = {
      MX_EQUAL_8, MX_OR,     MX_AND,       MX_XOR,        MX_ADD_32,
      MX_ADD_64,  MX_LOW_64, MX_HIGH_64,   MX_SUB_32,     MX_SUB_64,
      MX_ADD_8,   MX_SUB_8,  MX_GREATER_8, MX_DISTANCE_8, MX_HIGH_F64};
  static const unsigned char sizes[ML_V128] = {1, 1, 2, 2, 4, 8, 4, 8};
  int64_t value, from;
  unsigned part;
  uint32_t at, a = any(m, MT_V128), b = any(m, MT_V128), to;
  MachineOp *op;
  switch (pick(m, 8)) {
  case 6: {
    /* Two lanes from the pool and two others, with no NaN in them */
    unsigned type = MT_F32 + pick(m, 2), wide = type == MT_F64;
    for (int k = 0; k < 2; k++) {
      uint32_t low = new_register(m, MT_V128), high = new_register(m, MT_V128);
      to = new_register(m, MT_V128);
      machine_op(m->f, MO_VECTOR, MT_V128, low, any(m, type), MACHINE_NONE)->kind =
          (unsigned char)(MX_SET1_F32 + wide);
      machine_op(m->f, MO_VECTOR, MT_V128, high, any(m, type), MACHINE_NONE)->kind =
          (unsigned char)(MX_SET1_F32 + wide);
      machine_op(m->f, MO_VECTOR, MT_V128, to, low, high)->kind = MX_LOW_64;
      if (wide && pick(m, 2)) {
        op = m->f->code + m->f->count - 1;
        op->kind = MX_PAIR_F64;
        op->a = any(m, type);
        op->b = any(m, type);
      }
      a = k ? a : to;
      b = to;
    }
    to = new_register(m, MT_V128);
    machine_op(m->f, MO_VECTOR, MT_V128, to, a, b)->kind =
        (unsigned char)((wide ? MX_ADD_F64 : MX_ADD_F32) + pick(m, 4));
    if (wide && !pick(m, 4)) {
      op = m->f->code + m->f->count - 1;
      op->kind = MX_SQRT_F64;
      op->b = MACHINE_NONE;
    }
    /* What is equal to itself is no NaN. Two lanes at once would do, but not here. */
    store(m, MS_V128, address(m, MO_SYMBOL, m->arrays[0], 0), 0, to);
    for (unsigned k = 0; k < 2; k++) {
      put(m, type,
          load(m, ML_F32 + wide, address(m, MO_SYMBOL, m->arrays[0], 0), 8 * k));
    }
    break;
  }
  case 7:
    to = new_register(m, MT_V128);
    machine_op(m->f, MO_VECTOR, MT_V128, to, any(m, MT_I64), MACHINE_NONE)->kind =
        MX_SET1_64;
    put(m, MT_V128, to);
    break;
  case 0:
    at = place(m, 16, &value);
    put(m, MT_V128, load(m, ML_V128, at, value));
    break;
  case 1:
    at = place(m, 16, &value);
    part = pick(m, ML_V128);
    from = value + sizes[part] * pick(m, 16 / sizes[part]);
    if (pick(m, 2)) {
      to = load(m, part, at, from);
      put(m, m->f->types[to], to);
    }
    store(m, MS_V128, at, value, a);
    if (pick(m, 2)) {
      to = load(m, part, at, from);
      put(m, m->f->types[to], to);
    }
    break;
  case 2:
    if (pick(m, 2)) {
      unsigned type = MT_F32 + pick(m, 2);
      to = new_register(m, type);
      machine_op(m->f, MO_VECTOR, MT_V128, to, a, MACHINE_NONE)->kind =
          type == MT_F32 ? MX_FIRST_F32 : MX_FIRST_F64;
      put(m, type, to);
      break;
    }
    to = new_register(m, MT_I32);
    machine_op(m->f, MO_VECTOR, MT_V128, to, a, MACHINE_NONE)->kind =
        pick(m, 2) ? MX_MASK_8 : MX_FIRST_32;
    put(m, MT_I32, to);
    break;
  case 3:
    to = new_register(m, MT_V128);
    machine_op(m->f, MO_VECTOR, MT_V128, to, any(m, MT_I32), MACHINE_NONE)->kind =
        pick(m, 2) ? MX_SET1_8 : MX_SET1_32;
    put(m, MT_V128, to);
    break;
  case 4:
    to = new_register(m, MT_V128);
    op = machine_op(m->f, MO_VECTOR, MT_V128, to, a, MACHINE_NONE);
    op->kind = MX_SHUFFLE_32;
    op->value = pick(m, 256);
    if (pick(m, 2)) {
      op->kind = MX_COMPARE_F64;
      op->b = b;
      op->value = pick(m, 8);
    }
    put(m, MT_V128, to);
    break;
  default:
    to = new_register(m, MT_V128);
    machine_op(m->f, MO_VECTOR, MT_V128, to, a, b)->kind = pairs[pick(m, sizeof pairs)];
    put(m, MT_V128, to);
  }
}

static MachineValue argument(uint32_t reg, unsigned type) {
  return (MachineValue){.reg = reg, .type = (unsigned char)type};
}

static uint32_t some_object(Maker *m) {
  return m->pointers[pick(m, m->pointer_count)];
}

/* A struct of SIZE bytes, often one of the small ones. */
static uint32_t some_struct(Maker *m, uint32_t size) {
  uint32_t first = pick(m, SMALL);
  for (uint32_t k = 0; k < SMALL && pick(m, 8); k++) {
    uint32_t one = (first + k) % SMALL;
    if (small_sizes[one] == size) {
      return m->small[one];
    }
  }
  return some_object(m);
}

static void small_field(Maker *m, uint32_t k) {
  static const struct {
    unsigned char at, loads[2], stores[2], types[2];
  } fields[] = {{0, {ML_I32, ML_I32}, {MS_I32, MS_I32}, {MT_I32, MT_I32}},
                {8, {ML_I64, ML_F64}, {MS_I64, MS_F64}, {MT_I64, MT_F64}},
                {16, {ML_I32, ML_F32}, {MS_I32, MS_F32}, {MT_I32, MT_F32}},
                {0, {ML_I32, ML_F32}, {MS_I32, MS_F32}, {MT_I32, MT_F32}},
                {4, {ML_U8, ML_S8}, {MS_I8, MS_I8}, {MT_I32, MT_I32}},
                {6, {ML_U16, ML_S16}, {MS_I16, MS_I16}, {MT_I32, MT_I32}}};

  uint32_t field = small_sizes[k] == 8 ? 3 + pick(m, 3) : pick(m, small_sizes[k] / 8);
  uint32_t way = pick(m, 2), at = m->small[k];
  int64_t place = fields[field].at;
  int one_type = fields[field].types[0] == fields[field].types[1] &&
                 fields[field].stores[0] != MS_I8;
  if (!pick(m, 4)) {
    at = operate(m, MO_ADD, MT_I64, at, constant(m, MT_I64, (uint64_t)place));
    place = 0;
  }
  if (pick(m, 2)) {
    uint32_t value = any(m, fields[field].types[way]);
    store(m, fields[field].stores[way], at, place, value);
    m->f->code[m->f->count - 1].aliases = !one_type;
  } else {
    uint32_t to = load(m, fields[field].loads[way], at, place);
    m->f->code[m->f->count - 1].aliases = !one_type;
    put(m, m->f->types[to], to);
  }
}

static void small_statement(Maker *m) {
  uint32_t k = pick(m, SMALL), other = pick(m, PAIRS);
  MachineOp *op;
  switch (pick(m, 8)) {
  case 0:
  case 1: {
    /* All of two structs of one size, or the 16 bytes that they have in common. */
    uint32_t to = m->small[k % PAIRS], from = m->small[other];
    int all = small_sizes[k % PAIRS] == small_sizes[other] && pick(m, 2);
    op = machine_op(m->f, MO_MOVE, 0, MACHINE_NONE, to, from);
    op->value = all ? small_sizes[other] : 16;
    op->kind = 3;
    break;
  }
  case 2: {
    uint32_t object = some_object(m);
    int out = (int)pick(m, 2);
    op = machine_op(m->f, MO_MOVE, 0, MACHINE_NONE, out ? object : m->small[k],
                    out ? m->small[k] : object);
    op->value = small_sizes[k];
    op->kind = (unsigned char)pick(m, 4);
    break;
  }
  case 3:
    op = machine_op(m->f, MO_FILL, 0, MACHINE_NONE, m->small[k], MACHINE_NONE);
    op->value = small_sizes[k];
    op->kind = (unsigned char)(pick(m, 2) ? 0 : pick(m, 256));
    break;
  default:
    small_field(m, k);
  }
}

static void call_statement(Maker *m) {
  if (m->level + 1 >= FUNCTIONS || m->calls >= 4) {
    integer_statement(m);
    return;
  }
  m->calls++;
  uint32_t index = m->level + 1 + pick(m, FUNCTIONS - m->level - 1);
  const Shape *shape = &m->shapes[index];
  MachineValue arguments[8];
  for (uint32_t k = 0; k < shape->count; k++) {
    arguments[k] = shape->parameters[k];
    unsigned type = arguments[k].type;
    /* A pointer is a struct's address or a parameter that points to an object. */
    int points = !type || shape->parameters[k].narrow;
    arguments[k].narrow = 0;
    arguments[k].reg = !type    ? some_struct(m, arguments[k].size)
                       : points ? some_object(m)
                                : any(m, type);
  }
  MachineCall call = {
      .result = shape->result, .count = shape->count, .fixed = shape->count};
  uint32_t to = MACHINE_NONE;
  if (shape->result.type) {
    to = pick(m, 5) ? new_register(m, shape->result.type) : MACHINE_NONE;
  } else if (shape->result.size) {
    call.result.reg = some_struct(m, shape->result.size);
  }
  int by_value = !pick(m, 4);
  uint32_t target = MACHINE_NONE;
  if (by_value) {
    uint32_t table = address(m, MO_SYMBOL, m->table, 0);
    target = load(m, ML_I64, table, 8 * (int64_t)index);
  }
  uint32_t record = machine_call(m->f, call, arguments);
  machine_op(m->f, by_value ? MO_CALL_VALUE : MO_CALL, 0, to,
             by_value ? target : shape->symbol, record);
  if (to != MACHINE_NONE) {
    put(m, shape->result.type, to);
  }
}

static void statements(Maker *m, unsigned count);

static uint32_t allocate(Maker *m, uint32_t below) {
  uint32_t size = operate(m, MO_AND, MT_I32, any(m, MT_I32), constant(m, MT_I32, 127));
  size = operate(m, MO_ADD, MT_I32, size, constant(m, MT_I32, 8));
  uint32_t to = new_register(m, MT_I64);
  machine_op(m->f, MO_ALLOCATE, 0, to, convert(m, MV_ZERO, MT_I32, MT_I64, size),
             below);
  return to;
}

/* Two arrays with lengths from the program, and a call that uses the stack below. */
static void allocate_statement(Maker *m) {
  uint32_t first = allocate(m, MACHINE_NONE);
  store(m, MS_I64, first, 0, any(m, MT_I64));
  uint32_t second = allocate(m, pick(m, 4) ? first : MACHINE_NONE);
  store(m, MS_I64, second, 0, any(m, MT_I64));
  second = pick(m, 2) ? second : allocate(m, second);
  store(m, MS_I32, second, 4, any(m, MT_I32));
  call_statement(m);
  put(m, MT_I32, load(m, ML_I32, second, 4));
}

static void branch_statement(Maker *m, unsigned count) {
  uint32_t yes = machine_label(m->f), no = machine_label(m->f),
           end = machine_label(m->f);
  branch(m, condition(m), yes, no);
  machine_place(m->f, yes);
  statements(m, count);
  jump(m, end);
  machine_place(m->f, no);
  if (pick(m, 2)) {
    statements(m, count);
  }
  jump(m, end);
  machine_place(m->f, end);
}

static void loop_statement(Maker *m, unsigned count) {
  uint32_t left = new_register(m, MT_I32), end = machine_label(m->f),
           body = machine_label(m->f);
  machine_op(m->f, MO_CONST, MT_I32, left, MACHINE_NONE, MACHINE_NONE)->value =
      1 + pick(m, 9);
  jump(m, body);
  machine_place(m->f, body);
  statements(m, count);
  if (!pick(m, 3)) {
    uint32_t next = machine_label(m->f);
    branch(m, condition(m), end, next);
    machine_place(m->f, next);
  }
  uint32_t one = constant(m, MT_I32, 1);
  machine_op(m->f, MO_SUB, MT_I32, left, left, one);
  branch(m, left, body, end);
  machine_place(m->f, end);
}

/* ---------- loops over arrays ---------- */

enum {
  ARRAY = 640,   /* bytes, */
  ELEMENTS = 80, /* that many of 8 bytes */
  TURNS = 24,    /* of a loop at most */
  MARGIN = 4     /* elements in front of the first one of a loop */
};

/* An element without a volatile access, which a loop on vectors must keep. */
static MachineOp *plain(Maker *m) {
  MachineOp *op = &m->f->code[m->f->count - 1];
  op->is_volatile = 0;
  op->aliases = (unsigned char)pick(m, 2);
  return op;
}

/* An array for elements of TYPE with small numbers in it. Often nothing tells the
 * compiler which one it is. */
static uint32_t some_array(Maker *m, unsigned type) {
  uint32_t size = type == MT_I32 || type == MT_F32 ? 4 : 8, which = pick(m, 4);
  uint32_t base = which < 2 ? address(m, MO_SYMBOL, m->arrays[which], 0)
                            : address(m, MO_STACK, machine_object(m->f, ARRAY, 16), 0);
  uint32_t i = constant(m, MT_I32, 0), body = machine_label(m->f),
           end = machine_label(m->f);
  jump(m, body);
  machine_place(m->f, body);
  uint32_t value =
      operate(m, MO_MUL, MT_I32, i, constant(m, MT_I32, 2 * pick(m, 99) + 1));
  if (type >= MT_F32) {
    value = operate(m, MO_AND, MT_I32,
                    operate(m, MO_SHR, MT_I32, value, constant(m, MT_I32, 2)),
                    constant(m, MT_I32, 3));
    value = operate(m, MO_ADD, MT_I32, value, constant(m, MT_I32, 1));
    value = convert(m, MV_SIGNED, MT_I32, type, value);
  } else if (type == MT_I64) {
    value = operate(m, MO_MUL, MT_I64, convert(m, MV_SIGN, MT_I32, MT_I64, value),
                    constant(m, MT_I64, 0x1000100010001));
  }
  uint32_t at = operate(m, MO_MUL, MT_I64, convert(m, MV_ZERO, MT_I32, MT_I64, i),
                        constant(m, MT_I64, size));
  store(m, (unsigned)(MS_I32 + type - MT_I32), operate(m, MO_ADD, MT_I64, base, at), 0,
        value);
  machine_op(m->f, MO_ADD, MT_I32, i, i, constant(m, MT_I32, 1));
  branch(m, compare(m, MC_LT, MT_I32, i, constant(m, MT_I32, ARRAY / size)), body, end);
  machine_place(m->f, end);
  return base;
}

static uint32_t hidden(Maker *m, uint32_t at) {
  store(m, MS_I64, m->small[SMALL - 1], 0, at);
  uint32_t to = load(m, ML_I64, m->small[SMALL - 1], 0);
  m->f->code[m->f->count - 1].is_volatile = 1;
  /* An address is another one in each program and must not be printed. */
  store(m, MS_I64, m->small[SMALL - 1], 0, constant(m, MT_I64, 0));
  return to;
}

/* The address of an element for the turn I. */
static uint32_t element(Maker *m, uint32_t base, uint32_t i, int is_unsigned,
                        uint32_t size) {
  unsigned type = m->f->types[i];
  if (pick(m, 2)) {
    int64_t more = (int64_t)pick(m, 3) - (is_unsigned ? 0 : 1);
    i = operate(m, MO_ADD, type, i, constant(m, type, (uint64_t)more));
  }
  if (type == MT_I32) {
    i = convert(m, is_unsigned ? MV_ZERO : MV_SIGN, MT_I32, MT_I64, i);
  }
  i = pick(m, 2)
          ? operate(m, MO_MUL, MT_I64, i, constant(m, MT_I64, size))
          : operate(m, MO_SHL, MT_I64, i, constant(m, MT_I32, size == 4 ? 2 : 3));
  return operate(m, MO_ADD, MT_I64, base, i);
}

/* for (i = first; i < last; i++) c[i + 1] = a[i] * b[i] + d; and the like. The arrays
 * may overlap, by less than a vector too. Floats stay so small that none becomes a NaN.
 */
static void array_statement(Maker *m) {
  static const unsigned char integers[] = {MO_ADD, MO_SUB, MO_AND,
                                           MO_OR,  MO_XOR, MO_MUL};
  unsigned type = MT_I32 + pick(m, 4), counter = pick(m, 2) ? MT_I32 : MT_I64;
  unsigned kind = type - MT_I32;
  uint32_t size = type == MT_I32 || type == MT_F32 ? 4 : 8;
  int is_unsigned = !pick(m, 3);
  uint32_t written = some_array(m, type), read = some_array(m, type);
  uint32_t bases[4]; /* b is never written, the others are in one array. */
  uint32_t first = MARGIN + pick(m, ELEMENTS - TURNS - 3 * MARGIN);
  for (unsigned k = 0; k < 4; k++) {
    uint32_t start = pick(m, 3) ? first + pick(m, 5)
                                : MARGIN + pick(m, ELEMENTS - TURNS - 3 * MARGIN);
    uint32_t base = k == 1 ? read : written;
    base = operate(m, MO_ADD, MT_I64, base,
                   constant(m, MT_I64, (uint64_t)(start * size + !pick(m, 9))));
    bases[k] = pick(m, 2) ? hidden(m, base) : base;
  }
  uint32_t same = pick(m, 2) ? load(m, ML_I32 + kind, read, size * pick(m, 9))
                  : type >= MT_F32
                      ? convert(m, MV_SIGNED, MT_I32, type, constant(m, MT_I32, 3))
                      : constant(m, type, bits(m));
  uint32_t i = new_register(m, counter), last = new_register(m, type);
  machine_op(m->f, MO_CONST, counter, i, MACHINE_NONE, MACHINE_NONE)->value =
      pick(m, 3);
  machine_op(m->f, MO_COPY, type, last, same, MACHINE_NONE);
  uint32_t bound = constant(m, counter, pick(m, TURNS + 1));
  if (pick(m, 2)) {
    bound = operate(m, MO_AND, counter, any(m, counter), constant(m, counter, 15));
  }
  /* As the C reader writes a loop: the test comes last. */
  uint32_t body = machine_label(m->f), next = machine_label(m->f),
           end = machine_label(m->f);
  jump(m, pick(m, 3) ? next : body);
  machine_place(m->f, body);
  uint32_t value = same;
  if (pick(m, 6)) {
    value = load(m, ML_I32 + kind, element(m, bases[0], i, is_unsigned, size), 0);
    plain(m);
    for (unsigned k = pick(m, 4); k > 0; k--) {
      uint32_t with = same;
      if (pick(m, 2)) {
        with = load(m, ML_I32 + kind, element(m, bases[1], i, is_unsigned, size), 0);
        plain(m);
      }
      unsigned op = type >= MT_F32 ? MO_ADD + pick(m, 4) : integers[pick(m, 6)];
      op = type < MT_F32 && op == MO_MUL && pick(m, 6) ? MO_SUB : op;
      int turned = op != MO_DIV && pick(m, 2);
      value = operate(m, op, type, turned ? with : value, turned ? value : with);
    }
  }
  store(m, MS_I32 + kind, element(m, bases[2], i, is_unsigned, size), 0, value);
  plain(m);
  if (!pick(m, 3)) {
    store(m, MS_I32 + kind, element(m, bases[3], i, is_unsigned, size), 0,
          pick(m, 2) ? value : same);
    plain(m);
  }
  if (!pick(m, 3)) {
    machine_op(m->f, MO_COPY, type, last, value, MACHINE_NONE);
  }
  if (!pick(m, 3)) {
    place_new(m); /* a label that nothing goes to */
  }
  machine_op(m->f, MO_ADD, counter, i, i, constant(m, counter, pick(m, 9) ? 1 : 2));
  machine_place(m->f, next);
  if (!pick(m, 4)) {
    bound = operate(m, MO_ADD, counter, bound, constant(m, counter, 0));
  }
  int swaps = !pick(m, 3);
  unsigned less = swaps ? (is_unsigned ? MC_UGT : MC_GT) : is_unsigned ? MC_ULT : MC_LT;
  branch(m, compare(m, less, counter, swaps ? bound : i, swaps ? i : bound), body, end);
  machine_place(m->f, end);
  put(m, counter, i);
  put(m, type, last);
  uint32_t sum = constant(m, MT_I64, 0), left = constant(m, MT_I32, ELEMENTS),
           again = machine_label(m->f), done = machine_label(m->f);
  uint32_t at = operate(m, MO_ADD, MT_I64, written, constant(m, MT_I64, 0));
  jump(m, again);
  machine_place(m->f, again);
  machine_op(m->f, MO_MUL, MT_I64, sum, sum, constant(m, MT_I64, 0x100000001b3));
  machine_op(m->f, MO_XOR, MT_I64, sum, sum, load(m, ML_I64, at, 0));
  machine_op(m->f, MO_ADD, MT_I64, at, at, constant(m, MT_I64, 8));
  machine_op(m->f, MO_SUB, MT_I32, left, left, constant(m, MT_I32, 1));
  branch(m, left, again, done);
  machine_place(m->f, done);
  put(m, MT_I64, sum);
}

static void switch_statement(Maker *m, unsigned count) {
  MachineCase cases[8];
  unsigned type = pick(m, 3) ? MT_I32 : MT_I64, used = 1 + pick(m, 7);
  uint32_t end = machine_label(m->f), other = pick(m, 2) ? end : machine_label(m->f);
  int dense = (int)pick(m, 2);
  uint32_t value = any(m, type);
  if (dense) {
    value = operate(m, MO_AND, type, value, constant(m, type, 7));
  }
  for (unsigned k = 0; k < used; k++) {
    cases[k].value = dense ? k : (int64_t)k * 1000003 - 1;
    cases[k].label = k && !pick(m, 3) ? cases[k - 1].label : machine_label(m->f);
  }
  uint32_t record = machine_switch(m->f, other, cases, used);
  machine_op(m->f, MO_SWITCH, type, MACHINE_NONE, value, record);
  for (unsigned k = 0; k < used; k++) {
    if (k && cases[k].label == cases[k - 1].label) {
      continue;
    }
    machine_place(m->f, cases[k].label);
    statements(m, count);
    int falls = k + 1 < used && cases[k + 1].label != cases[k].label && !pick(m, 3);
    jump(m, falls ? cases[k + 1].label : end);
  }
  if (other != end) {
    machine_place(m->f, other);
    statements(m, count);
    jump(m, end);
  }
  machine_place(m->f, end);
}

static void statements(Maker *m, unsigned count) {
  m->depth++;
  for (unsigned i = 0; i < count; i++) {
    m->f->line++;
    unsigned kind = pick(m, 32), inner = 1 + pick(m, count / 2 + 1);
    if (kind >= 30) {
      array_statement(m);
    } else if (kind == 29) {
      allocate_statement(m);
    } else if (kind >= 24) {
      small_statement(m);
    } else if (kind < 7) {
      integer_statement(m);
    } else if (kind < 11) {
      memory_statement(m);
    } else if (kind < 13) {
      float_statement(m);
    } else if (kind < 15) {
      convert_statement(m);
    } else if (kind < 16) {
      vector_statement(m);
    } else if (kind < 18) {
      call_statement(m);
    } else if (kind < 19) {
      unsigned type = MT_I32 + pick(m, 4);
      put(m, type, choose(m, type, condition(m), any(m, type), any(m, type)));
    } else if (m->depth > 3) {
      integer_statement(m);
    } else if (kind < 21) {
      branch_statement(m, inner);
    } else if (kind < 23) {
      loop_statement(m, inner);
    } else {
      switch_statement(m, inner);
    }
  }
  m->depth--;
}

/* ---------- functions ---------- */

static MachineValue random_struct(Maker *m) {
  static const unsigned char sizes[] = {1,  2,  3,  4,  7,  8,  12, 16, 9,
                                        13, 24, 40, 64, 16, 16, 16, 24, 8};
  MachineValue v = {.size = sizes[pick(m, sizeof sizes)], .alignment = 1};
  if (v.size > 16) {
    v.halves[0] = MP_MEMORY;
    v.alignment = (unsigned char)(8 << pick(m, 2));
    v.alignment = v.size % v.alignment ? 8 : v.alignment;
    return v;
  }
  uint32_t half = v.size > 8 ? 8 : v.size, rest = v.size - half;
  v.halves[0] =
      (unsigned char)((half == 8 || half == 4) && pick(m, 2) ? MP_FLOAT : MP_INTEGER);
  if (rest) {
    v.halves[1] =
        (unsigned char)((rest == 8 || rest == 4) && pick(m, 2) ? MP_FLOAT : MP_INTEGER);
  }
  return v;
}

static void shape_function(Maker *m, uint32_t index) {
  Shape *s = &m->shapes[index];
  s->count = pick(m, 9);
  for (uint32_t k = 0; k < s->count; k++) {
    unsigned kind = pick(m, 8);
    MachineValue *v = &s->parameters[k];
    if (kind < 4) {
      *v = (MachineValue){.type = (unsigned char)(MT_I32 + kind)};
    } else if (kind < 6) {
      *v = (MachineValue){.type = MT_I64,
                          .narrow = 1}; /* here: it points to an object */
    } else {
      *v = random_struct(m);
    }
  }
  unsigned kind = pick(m, 7);
  s->result = kind < 5 ? (MachineValue){.type = (unsigned char)kind} : random_struct(m);
}

static MachineFunction *start(Maker *m, const char *name, unsigned binding,
                              uint32_t *symbol) {
  *symbol = machine_symbol(m->u, (MachineSymbol){.name = name,
                                                 .binding = (unsigned char)binding,
                                                 .place = MD_CODE,
                                                 .is_function = 1});
  m->f = machine_function(m->u, *symbol);
  return m->f;
}

static void parameters(MachineFunction *f, const MachineValue *values, uint32_t count) {
  f->parameters = calloc(count + 1, sizeof *f->parameters);
  if (!f->parameters) {
    abort();
  }
  f->parameter_count = count;
  for (uint32_t k = 0; k < count; k++) {
    f->parameters[k] = values[k];
    f->parameters[k].narrow = 0;
    machine_register(f, values[k].type ? values[k].type : MT_I64);
  }
}

/* Mixes the values of the pool into one i64. */
static uint32_t mix(Maker *m, unsigned every) {
  uint32_t sum = constant(m, MT_I64, 0x1234567),
           by = constant(m, MT_I64, 0x100000001b3);
  for (unsigned type = MT_I32; type <= MT_F64; type++) {
    for (unsigned k = 0; k < POOL; k += every) {
      uint32_t value = m->pool[type][k];
      if (type == MT_F32) {
        value = convert(m, MV_BITS, MT_F32, MT_I32, value);
      }
      value = type == MT_F64   ? convert(m, MV_BITS, MT_F64, MT_I64, value)
              : type == MT_I64 ? value
                               : convert(m, MV_ZERO, MT_I32, MT_I64, value);
      machine_op(m->f, MO_XOR, MT_I64, sum, sum, value);
      machine_op(m->f, MO_MUL, MT_I64, sum, sum, by);
    }
  }
  return sum;
}

static int is_small(const Maker *m, uint32_t address) {
  int found = 0;
  for (unsigned k = 0; k < SMALL; k++) {
    found |= m->small[k] == address;
  }
  return found;
}

static void give_result(Maker *m, const MachineValue *result) {
  if (!result->type && !result->size) {
    /* Its work shows in the global bytes. */
    store(m, MS_I64, address(m, MO_SYMBOL, m->bytes, 0), 8 * pick(m, 8), mix(m, 2));
    machine_op(m->f, MO_RETURN, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE);
    return;
  }
  uint32_t value = result->type ? any(m, result->type) : some_struct(m, result->size);
  if (result->type == MT_I64) {
    value = mix(m, 1);
  } else if (!result->type && !is_small(m, value)) {
    uint32_t object = machine_object(m->f, OBJECT_SIZE, 16);
    uint32_t copy = address(m, MO_STACK, object, 0);
    machine_op(m->f, MO_MOVE, 0, MACHINE_NONE, copy, value)->value = OBJECT_SIZE;
    value = copy;
  }
  machine_op(m->f, MO_RETURN, m->f->types[value], MACHINE_NONE, value, MACHINE_NONE);
}

/* Fills the pools from parameters and constants, and makes the stack objects. */
static void set_up(Maker *m, const MachineValue *values, uint32_t count) {
  m->pointer_count = 0;
  for (unsigned type = MT_I32; type <= MT_V128; type++) {
    for (unsigned k = 0; k < POOL; k++) {
      m->pool[type][k] = new_register(m, type);
    }
  }
  for (unsigned k = 0; k < OBJECTS; k++) {
    uint32_t object = machine_object(m->f, OBJECT_SIZE, 16);
    uint32_t at = address(m, MO_STACK, object, 0);
    MachineOp *op = machine_op(m->f, MO_FILL, 0, MACHINE_NONE, at, MACHINE_NONE);
    op->value = OBJECT_SIZE;
    op->kind = (unsigned char)pick(m, 256);
    m->pointers[m->pointer_count++] = at;
  }
  for (unsigned k = 0; k < SMALL; k++) {
    uint32_t object = machine_object(m->f, small_sizes[k], 8);
    m->small[k] = address(m, MO_STACK, object, 0);
    machine_op(m->f, MO_FILL, 0, MACHINE_NONE, m->small[k], MACHINE_NONE)->value =
        small_sizes[k];
  }
  for (unsigned type = MT_I32; type <= MT_V128; type++) {
    for (unsigned k = 0; k < POOL; k++) {
      uint32_t to = m->pool[type][k];
      if (type == MT_V128) {
        machine_op(m->f, MO_VECTOR, MT_V128, to, m->pool[MT_I32][k], MACHINE_NONE)
            ->kind = MX_SET1_32;
      } else if (type >= MT_F32) {
        double small = (double)pick(m, 2000) / 8 - 100;
        float half = (float)small;
        uint64_t value = 0;
        memcpy(&value, type == MT_F64 ? (void *)&small : (void *)&half,
               type == MT_F64 ? 8 : 4);
        machine_op(m->f, MO_CONST, type, to, MACHINE_NONE, MACHINE_NONE)->value =
            (int64_t)value;
      } else {
        uint64_t value = bits(m);
        machine_op(m->f, MO_CONST, type, to, MACHINE_NONE, MACHINE_NONE)->value =
            type == MT_I32 ? (int32_t)value : (int64_t)value;
      }
    }
  }
  for (uint32_t k = 0; k < count; k++) {
    if (values[k].type && !values[k].narrow) {
      put(m, values[k].type, k);
    } else if (values[k].type) {
      if (m->pointer_count < sizeof m->pointers / sizeof *m->pointers) {
        m->pointers[m->pointer_count++] = k;
      }
    } else {
      /* The bytes of a struct go to a small one or to one of the objects. */
      MachineOp *op =
          machine_op(m->f, MO_MOVE, 0, MACHINE_NONE, some_struct(m, values[k].size), k);
      op->value = values[k].size;
    }
  }
}

static void random_function(Maker *m, uint32_t index, unsigned size) {
  static const char *const names[FUNCTIONS] = {
      "work0", "work1", "work2", "work3", "work4", "work5", "work6", "work7", "work8"};
  Shape *s = &m->shapes[index];
  MachineFunction *f =
      start(m, names[index], pick(m, 4) ? MB_LOCAL : MB_GLOBAL, &s->symbol);
  m->level = index;
  m->calls = m->depth = 0;
  parameters(f, s->parameters, s->count);
  f->result = s->result;
  f->is_inline = !pick(m, 3);
  f->never_inline = !pick(m, 6);
  f->always_inline = !f->never_inline && !pick(m, 6);
  set_up(m, s->parameters, s->count);
  /* The program ends in time: only so many calls do their work. */
  uint32_t fuel = address(m, MO_SYMBOL, m->fuel, 0), left = load(m, ML_I32, fuel, 0);
  uint32_t go = machine_label(f), stop = machine_label(f);
  branch(m, left, go, stop);
  machine_place(f, stop);
  give_result(m, &s->result);
  machine_place(f, go);
  store(m, MS_I32, fuel, 0, operate(m, MO_SUB, MT_I32, left, constant(m, MT_I32, 1)));
  statements(m, size / 2 + pick(m, size + 1));
  give_result(m, &s->result);
}

/* i64 sum(i32 count, ...): count pairs of an i64 and an f64, read as va_arg does. */
static void sum_function(Maker *m) {
  MachineValue count = {.type = MT_I32};
  MachineFunction *f = start(m, "sum", MB_LOCAL, &m->sum);
  parameters(f, &count, 1);
  f->variadic = 1;
  f->result = (MachineValue){.type = MT_I64};
  uint32_t list = address(m, MO_STACK, machine_object(f, 24, 8), 0);
  uint32_t total = constant(m, MT_I64, 0);
  machine_op(f, MO_VA_START, 0, MACHINE_NONE, list, MACHINE_NONE);
  uint32_t loop = machine_label(f), body = machine_label(f), end = machine_label(f);
  jump(m, loop);
  machine_place(f, loop);
  branch(m, 0, body, end);
  machine_place(f, body);
  for (unsigned kind = 0; kind < 2; kind++) {
    uint32_t in = machine_label(f), out = machine_label(f), done = machine_label(f);
    uint32_t at = new_register(m, MT_I64),
             offset = load(m, ML_I32, list, 4 * (int64_t)kind);
    branch(m, compare(m, MC_ULT, MT_I32, offset, constant(m, MT_I32, kind ? 176 : 48)),
           in, out);
    machine_place(f, in);
    uint32_t wide = convert(m, MV_ZERO, MT_I32, MT_I64, offset);
    machine_op(f, MO_ADD, MT_I64, at, load(m, ML_I64, list, 16), wide);
    store(m, MS_I32, list, 4 * (int64_t)kind,
          operate(m, MO_ADD, MT_I32, offset, constant(m, MT_I32, kind ? 16 : 8)));
    jump(m, done);
    machine_place(f, out);
    machine_op(f, MO_COPY, MT_I64, at, load(m, ML_I64, list, 8), MACHINE_NONE);
    store(m, MS_I64, list, 8, operate(m, MO_ADD, MT_I64, at, constant(m, MT_I64, 8)));
    jump(m, done);
    machine_place(f, done);
    uint32_t value =
        kind ? convert(m, MV_TO_SIGNED, MT_F64, MT_I64, load(m, ML_F64, at, 0))
             : load(m, ML_I64, at, 0);
    machine_op(f, MO_MUL, MT_I64, total, total, constant(m, MT_I64, 31));
    machine_op(f, MO_ADD, MT_I64, total, total, value);
  }
  machine_op(f, MO_SUB, MT_I32, 0, 0, constant(m, MT_I32, 1));
  jump(m, loop);
  machine_place(f, end);
  machine_op(f, MO_RETURN, MT_I64, MACHINE_NONE, total, MACHINE_NONE);
}

/* i32 jump(i32 times): setjmp returns that often again, and registers keep their
 * values. */
static void jump_function(Maker *m) {
  MachineValue times = {.type = MT_I32};
  MachineFunction *f = start(m, "again", MB_LOCAL, &m->jump);
  parameters(f, &times, 1);
  f->result = (MachineValue){.type = MT_I32};
  uint32_t count = constant(m, MT_I32, 0), before = constant(m, MT_I32, 77);
  uint32_t kept = operate(m, MO_MUL, MT_I32, 0, before);
  uint32_t where = address(m, MO_SYMBOL, m->environment, 0);
  MachineValue arguments[] = {argument(where, MT_I64), argument(count, MT_I32)};
  MachineCall set = {.result = {.type = MT_I32}, .count = 1, .fixed = 1, .twice = 1};
  MachineCall back = {.count = 2, .fixed = 2, .never = 1};
  uint32_t got = new_register(m, MT_I32);
  machine_op(f, MO_CALL, 0, got, m->set_jump, machine_call(f, set, arguments));
  machine_op(f, MO_ADD, MT_I32, count, count, constant(m, MT_I32, 1));
  uint32_t more = machine_label(f), end = machine_label(f);
  branch(m, compare(m, MC_LE, MT_I32, count, 0), more, end);
  machine_place(f, more);
  machine_op(f, MO_CALL, 0, MACHINE_NONE, m->long_jump,
             machine_call(f, back, arguments));
  machine_place(f, end);
  uint32_t sum =
      operate(m, MO_ADD, MT_I32, operate(m, MO_MUL, MT_I32, count, kept), got);
  machine_op(f, MO_RETURN, MT_I32, MACHINE_NONE, sum, MACHINE_NONE);
}

/* The bits of an i32 as the number of an operation: both forms are allowed. */
static uint64_t written(Maker *m, uint32_t value) {
  return pick(m, 2) ? (uint64_t)(int32_t)value : value;
}

/* i64 known(): calculates with numbers that are all known, and compares them with what
 * they are and with others. */
static void known_function(Maker *m) {
  enum { NUMBERS = 4, TIMES = 24 };

  static const unsigned char operations[] = {MO_ADD, MO_SUB, MO_AND, MO_OR, MO_XOR};
  uint64_t state = m->state;
  MachineFunction *f = start(m, "known", MB_LOCAL, &m->known);
  f->result = (MachineValue){.type = MT_I64};
  uint32_t now[NUMBERS], registers[NUMBERS], total = constant(m, MT_I64, 0);
  for (unsigned k = 0; k < NUMBERS; k++) {
    now[k] = (uint32_t)bits(m);
    registers[k] = constant(m, MT_I32, written(m, now[k]));
  }
  for (unsigned k = 0; k < TIMES; k++) {
    unsigned to = pick(m, NUMBERS), a = pick(m, NUMBERS), b = pick(m, NUMBERS),
             op = operations[pick(m, sizeof operations)];
    uint32_t x = now[a], y = now[b];
    machine_op(f, op, MT_I32, registers[to], registers[a], registers[b]);
    now[to] = op == MO_ADD   ? x + y
              : op == MO_SUB ? x - y
              : op == MO_AND ? x & y
              : op == MO_OR  ? x | y
                             : x ^ y;
    uint32_t other = pick(m, 3) ? now[to] : (uint32_t)bits(m), yes = machine_label(f),
             end = machine_label(f);
    branch(m,
           compare(m, pick(m, MC_UGE + 1), MT_I32, registers[to],
                   constant(m, MT_I32, written(m, other))),
           yes, end);
    machine_place(f, yes);
    machine_op(f, MO_ADD, MT_I64, total, total, constant(m, MT_I64, 1u << k));
    jump(m, end);
    machine_place(f, end);
  }
  machine_op(f, MO_RETURN, MT_I64, MACHINE_NONE, total, MACHINE_NONE);
  m->state = state; /* The other functions of a seed stay as they were. */
}

static void print(Maker *m, uint32_t value) {
  MachineValue arguments[2] = {argument(address(m, MO_SYMBOL, m->format, 0), MT_I64),
                               argument(value, MT_I64)};
  MachineCall call = {
      .result = {.type = MT_I32}, .count = 2, .fixed = 1, .variadic = 1};
  machine_op(m->f, MO_CALL, 0, MACHINE_NONE, m->print,
             machine_call(m->f, call, arguments));
}

static uint32_t symbol(Maker *m, const char *name, unsigned place, uint64_t size,
                       uint32_t alignment, const void *data) {
  MachineSymbol s = {.name = name,
                     .place = (unsigned char)place,
                     .alignment = alignment,
                     .size = size,
                     .bytes = data};
  s.binding = place == MD_UNDEFINED ? MB_GLOBAL : MB_LOCAL;
  s.is_function = place == MD_UNDEFINED;
  s.is_thread_local = place == MD_TLS_DATA || place == MD_TLS_ZERO;
  return machine_symbol(m->u, s);
}

static Maker *begin(uint64_t seed) {
  static const unsigned char pattern[GLOBAL_SIZE] =
      "Ziran builds its own compiler. \377\376\200\1";
  static const unsigned char many[4] = {200, 0, 0, 0};
  static const unsigned char pointers[8 * FUNCTIONS];
  Maker *m = calloc(1, sizeof *m);
  if (!m || !(m->u = calloc(1, sizeof *m->u))) {
    abort();
  }
  m->state = seed * 0x9e3779b97f4a7c15u + 0x2545f4914f6cdd1du;
  m->state = m->state ? m->state : 1;
  m->u->file = "random";
  m->print = symbol(m, "printf", MD_UNDEFINED, 0, 0, NULL);
  m->set_jump = symbol(m, "_setjmp", MD_UNDEFINED, 0, 0, NULL);
  m->long_jump = symbol(m, "longjmp", MD_UNDEFINED, 0, 0, NULL);
  m->format = symbol(m, NULL, MD_CONST, 5, 1, "%lx\n");
  m->fuel = symbol(m, "fuel", MD_DATA, 4, 4, many);
  m->bytes = symbol(m, "bytes", MD_DATA, GLOBAL_SIZE, 16, pattern);
  m->zeroes = symbol(m, "zeroes", MD_ZERO, GLOBAL_SIZE, 32, NULL);
  m->arrays[0] = symbol(m, "array0", MD_ZERO, ARRAY, 16, NULL);
  m->arrays[1] = symbol(m, "array1", MD_ZERO, ARRAY, 16, NULL);
  m->thread = symbol(m, "thread", MD_TLS_DATA, OBJECT_SIZE, 16, pattern);
  m->environment = symbol(m, "environment", MD_ZERO, 200, 16, NULL);
  m->table = symbol(m, "table", MD_CONST, sizeof pointers, 8, pointers);
  return m;
}

static MachineUnit *finish(Maker *m, uint32_t result) {
  machine_op(m->f, MO_RETURN, MT_I32, MACHINE_NONE, result, MACHINE_NONE);
  MachineUnit *u = m->u;
  free(m);
  return u;
}

static void print_memory(Maker *m, uint32_t which, uint32_t size) {
  uint32_t at = address(m, MO_SYMBOL, which, 0), sum = constant(m, MT_I64, 0);
  uint32_t left = constant(m, MT_I32, size / 8);
  uint32_t body = machine_label(m->f), end = machine_label(m->f);
  jump(m, body);
  machine_place(m->f, body);
  machine_op(m->f, MO_MUL, MT_I64, sum, sum, constant(m, MT_I64, 0x100000001b3));
  machine_op(m->f, MO_XOR, MT_I64, sum, sum, load(m, ML_I64, at, 0));
  machine_op(m->f, MO_ADD, MT_I64, at, at, constant(m, MT_I64, 8));
  machine_op(m->f, MO_SUB, MT_I32, left, left, constant(m, MT_I32, 1));
  branch(m, left, body, end);
  machine_place(m->f, end);
  print(m, sum);
}

MachineUnit *machine_random(uint64_t seed, unsigned size) {
  Maker *m = begin(seed);
  uint32_t main_symbol;
  sum_function(m);
  jump_function(m);
  known_function(m);
  for (uint32_t i = 0; i < FUNCTIONS; i++) {
    shape_function(m, i);
  }
  /* The later functions come first, so that a call finds the symbol. */
  for (uint32_t i = FUNCTIONS; i--;) {
    random_function(m, i, size);
  }
  uint32_t first = (uint32_t)m->u->address_count;
  for (uint32_t i = 0; i < FUNCTIONS; i++) {
    machine_address(m->u, (MachineAddress){8 * (uint64_t)i, m->shapes[i].symbol, 0});
  }
  m->u->symbols[m->table].first_address = first;
  m->u->symbols[m->table].address_count = FUNCTIONS;

  MachineFunction *f = start(m, "main", MB_GLOBAL, &main_symbol);
  f->result = (MachineValue){.type = MT_I32};
  m->level = 0;
  m->calls = m->depth = 0;
  set_up(m, NULL, 0);
  uint32_t times = constant(m, MT_I32, 3), again = place_new(m), end = machine_label(f);
  m->level = (unsigned)-1; /* It may call them all. */
  for (unsigned i = 0; i < 4; i++) {
    m->calls = 0;
    call_statement(m);
  }
  machine_op(f, MO_SUB, MT_I32, times, times, constant(m, MT_I32, 1));
  branch(m, times, again, end);
  machine_place(f, end);
  print(m, mix(m, 1));
  print_memory(m, m->bytes, GLOBAL_SIZE);
  print_memory(m, m->zeroes, GLOBAL_SIZE);
  print_memory(m, m->thread, OBJECT_SIZE);

  MachineValue arguments[2 * 9 + 1];
  uint32_t pairs = 1 + pick(m, 9);
  arguments[0] = argument(constant(m, MT_I32, pairs), MT_I32);
  for (uint32_t k = 0; k < pairs; k++) {
    double value = (double)pick(m, 100000) - 5000;
    uint64_t raw;
    memcpy(&raw, &value, sizeof raw);
    arguments[2 * k + 1] = argument(constant(m, MT_I64, bits(m)), MT_I64);
    arguments[2 * k + 2] = argument(constant(m, MT_F64, raw), MT_F64);
  }
  MachineCall call = {
      .result = {.type = MT_I64}, .count = 2 * pairs + 1, .fixed = 1, .variadic = 1};
  uint32_t total = new_register(m, MT_I64);
  machine_op(f, MO_CALL, 0, total, m->sum, machine_call(f, call, arguments));
  print(m, total);
  arguments[0] = argument(constant(m, MT_I32, 1 + pick(m, 5)), MT_I32);
  MachineCall jumps = {.result = {.type = MT_I32}, .count = 1, .fixed = 1};
  uint32_t jumped = new_register(m, MT_I32);
  machine_op(f, MO_CALL, 0, jumped, m->jump, machine_call(f, jumps, arguments));
  print(m, convert(m, MV_ZERO, MT_I32, MT_I64, jumped));
  MachineCall simple = {.result = {.type = MT_I64}};
  uint32_t known = new_register(m, MT_I64);
  machine_op(f, MO_CALL, 0, known, m->known, machine_call(f, simple, NULL));
  print(m, known);
  return finish(m, constant(m, MT_I32, 0));
}

/* ---------- each operation once, with known results ---------- */

typedef struct {
  unsigned op, type, result, kind;
  uint64_t a, b, c, expected, second; /* `second` of an operation that gives two */
} Known;

typedef union {
  uint64_t bits;
  uint32_t low;
  float f;
  double d;
} Number;

static uint64_t whole_result(unsigned op, unsigned kind, int wide, uint64_t a,
                             uint64_t b) {
  int width = wide ? 64 : 32;
  int64_t x = wide ? (int64_t)a : (int32_t)a, y = wide ? (int64_t)b : (int32_t)b;
  uint64_t value = 0;
  switch (op) {
  case MO_ADD:
    value = a + b;
    break;
  case MO_SUB:
    value = a - b;
    break;
  case MO_MUL:
    value = a * b;
    break;
  case MO_DIV:
    value = (uint64_t)(x / y);
    break;
  case MO_REM:
    value = (uint64_t)(x % y);
    break;
  case MO_UDIV:
    value = a / b;
    break;
  case MO_UREM:
    value = a % b;
    break;
  case MO_AND:
    value = a & b;
    break;
  case MO_OR:
    value = a | b;
    break;
  case MO_XOR:
    value = a ^ b;
    break;
  case MO_SHL:
    value = a << (b & (unsigned)(width - 1));
    break;
  case MO_SHR:
    value = a >> (b & (unsigned)(width - 1));
    break;
  case MO_SAR: {
    unsigned by = b & (unsigned)(width - 1);
    value = x < 0 && by ? ~(~(uint64_t)x >> by) : (uint64_t)x >> by;
    break;
  }
  case MO_ROTL: {
    unsigned by = b & (unsigned)(width - 1);
    value = by ? a << by | a >> ((unsigned)width - by) : a;
    break;
  }
  case MO_NEG:
    value = 0 - a;
    break;
  case MO_NOT:
    value = ~a;
    break;
  case MO_CLZ:
    for (value = 0; !(a >> (width - 1 - (int)value) & 1);) {
      value++;
    }
    return value;
  case MO_CTZ:
    for (value = 0; !(a >> value & 1);) {
      value++;
    }
    return value;
  case MO_POPCOUNT:
    for (int i = 0; i < width; i++) {
      value += a >> i & 1;
    }
    return value;
  case MO_BSWAP:
    for (unsigned i = 0; i < kind; i++) {
      value |= (a >> 8 * i & 255) << 8 * (kind - 1 - i);
    }
    break;
  case MO_COMPARE: {
    const int results[MC_KINDS] = {
        a == b, a != b, x<y, x <= y, x> y, x >= y, a<b, a <= b, a> b, a >= b};
    return (uint64_t)results[kind];
  }
  case MO_HIGH:
  case MO_UHIGH: {
    /* The halves of the product, 32 bits at a time */
    if (!wide) {
      value = op == MO_HIGH ? (uint64_t)(x * y) >> 32 : a * b >> 32;
      break;
    }
    uint64_t al = (uint32_t)a, ah = a >> 32, bl = (uint32_t)b, bh = b >> 32;
    uint64_t middle = ah * bl + (al * bl >> 32), other = al * bh + (uint32_t)middle;
    value = ah * bh + (middle >> 32) + (other >> 32);
    if (op == MO_HIGH) {
      value -= (x < 0 ? b : 0) + (y < 0 ? a : 0);
    }
    break;
  }
  default:
    abort();
  }
  return wide ? value : (uint32_t)value;
}

static int overflows(unsigned kind, int wide, uint64_t a, uint64_t b) {
  int64_t x = wide ? (int64_t)a : (int32_t)a, y = wide ? (int64_t)b : (int32_t)b;
  uint64_t value = whole_result(MO_ADD + kind % 3, 0, wide, a, b);
  int64_t s = wide ? (int64_t)value : (int32_t)value;
  switch (kind) {
  case MF_ADD:
    return ((x ^ s) & (y ^ s)) < 0;
  case MF_SUB:
    return ((x ^ y) & (x ^ s)) < 0;
  case MF_UADD:
    return value < a;
  case MF_USUB:
    return a < b;
  case MF_UMUL:
    return whole_result(MO_UHIGH, 0, wide, a, b) != 0;
  default: {
    int64_t high = (int64_t)whole_result(MO_HIGH, 0, wide, a, b);
    return wide ? high != (s < 0 ? -1 : 0) : (int32_t)high != (s < 0 ? -1 : 0);
  }
  }
}

static uint64_t float_result(unsigned op, unsigned kind, int wide, uint64_t a,
                             uint64_t b) {
  Number x = {a}, y = {b}, z = {0};
  double p = wide ? x.d : (double)x.f, q = wide ? y.d : (double)y.f;
  switch (op) {
  case MO_ADD:
    wide ? (z.d = x.d + y.d) : (z.f = x.f + y.f);
    break;
  case MO_SUB:
    wide ? (z.d = x.d - y.d) : (z.f = x.f - y.f);
    break;
  case MO_MUL:
    wide ? (z.d = x.d * y.d) : (z.f = x.f * y.f);
    break;
  case MO_DIV:
    wide ? (z.d = x.d / y.d) : (z.f = x.f / y.f);
    break;
  case MO_NEG:
    return a ^ (wide ? (uint64_t)1 << 63 : (uint64_t)1 << 31);
  case MO_ABS:
    return a & ~(wide ? (uint64_t)1 << 63 : (uint64_t)1 << 31);
  case MO_SQRT:
    wide ? (z.d = sqrt(x.d)) : (z.f = sqrtf(x.f));
    break;
  case MO_COPYSIGN: {
    uint64_t sign = wide ? (uint64_t)1 << 63 : (uint64_t)1 << 31;
    return (a & ~sign) | (b & sign);
  }
  case MO_COMPARE: {
    const int results[MC_ULT] = {p == q, p != q, p<q, p <= q, p> q, p >= q};
    return (uint64_t)results[kind];
  }
  default:
    abort();
  }
  return z.bits;
}

static uint64_t converted(const Known *k) {
  Number x = {k->a}, z = {0};
  int wide = k->type == MT_I64 || k->type == MT_F64, to_wide = k->result == MT_F64;
  double from = k->type == MT_F32 ? (double)x.f : x.d;
  switch (k->kind) {
  case MV_SIGN:
    return (uint64_t)(int64_t)(int32_t)k->a;
  case MV_ZERO:
    return (uint32_t)k->a;
  case MV_WRAP:
    return (uint32_t)k->a;
  case MV_S8:
    return wide ? (uint64_t)(int64_t)(int8_t)k->a : (uint32_t)(int8_t)k->a;
  case MV_S16:
    return wide ? (uint64_t)(int64_t)(int16_t)k->a : (uint32_t)(int16_t)k->a;
  case MV_S32:
    return (uint64_t)(int64_t)(int32_t)k->a;
  case MV_BITS:
    return k->a;
  case MV_SIGNED:
    if (to_wide) {
      z.d = wide ? (double)(int64_t)k->a : (double)(int32_t)k->a;
    } else {
      z.f = wide ? (float)(int64_t)k->a : (float)(int32_t)k->a;
    }
    return z.bits;
  case MV_UNSIGNED:
    if (to_wide) {
      z.d = wide ? (double)k->a : (double)(uint32_t)k->a;
    } else {
      z.f = wide ? (float)k->a : (float)(uint32_t)k->a;
    }
    return z.bits;
  case MV_TO_SIGNED:
    return k->result == MT_I64 ? (uint64_t)(int64_t)from : (uint32_t)(int32_t)from;
  case MV_TO_UNSIGNED:
    return k->result == MT_I64 ? (uint64_t)from : (uint32_t)from;
  default:
    if (to_wide) {
      z.d = (double)x.f;
    } else {
      z.f = (float)x.d;
    }
    return z.bits;
  }
}

typedef struct {
  Known *items;
  size_t count, capacity;
} KnownList;

static void know(KnownList *list, Known k) {
  if (list->count == list->capacity) {
    list->capacity = list->capacity ? 2 * list->capacity : 1024;
    list->items = realloc(list->items, list->capacity * sizeof k);
    if (!list->items) {
      abort();
    }
  }
  if (!k.result) {
    k.result =
        k.op == MO_COMPARE || (k.op >= MO_CLZ && k.op <= MO_POPCOUNT) ? MT_I32 : k.type;
  }
  list->items[list->count++] = k;
}

static void know_integers(KnownList *list) {
  static const uint64_t values[] = {0,
                                    1,
                                    5,
                                    0x80,
                                    0x7fffffff,
                                    0xffff000180000000,
                                    0x123456789abcdef0,
                                    0x8000000000000000,
                                    ~(uint64_t)0};

  enum { VALUES = sizeof values / sizeof *values };

  for (unsigned type = MT_I32; type <= MT_I64; type++) {
    int wide = type == MT_I64;
    uint64_t mask = wide ? ~(uint64_t)0 : 0xffffffff,
             least = wide ? (uint64_t)1 << 63 : 0x80000000;
    for (int i = 0; i < VALUES; i++) {
      uint64_t a = values[i] & mask;
      for (int k = 0; k < VALUES; k++) {
        uint64_t b = values[k] & mask;
        for (unsigned op = MO_ADD; op <= MO_ROTL; op++) {
          int divides = op == MO_DIV || op == MO_REM || op == MO_UDIV || op == MO_UREM;
          if ((divides && !b) ||
              ((op == MO_DIV || op == MO_REM) && a == least && b == mask)) {
            continue;
          }
          know(list, (Known){.op = op,
                             .type = type,
                             .a = a,
                             .b = b,
                             .expected = whole_result(op, 0, wide, a, b)});
        }
        for (unsigned op = MO_HIGH; op <= MO_UHIGH; op++) {
          know(list, (Known){.op = op,
                             .type = type,
                             .a = a,
                             .b = b,
                             .expected = whole_result(op, 0, wide, a, b)});
        }
        for (unsigned kind = 0; kind < MC_KINDS; kind++) {
          know(list, (Known){.op = MO_COMPARE,
                             .type = type,
                             .kind = kind,
                             .a = a,
                             .b = b,
                             .expected = whole_result(MO_COMPARE, kind, wide, a, b)});
        }
        for (unsigned kind = MF_ADD; kind <= MF_UMUL; kind++) {
          know(list, (Known){.op = MO_OVERFLOW,
                             .type = type,
                             .kind = kind,
                             .a = a,
                             .b = b,
                             .expected = whole_result(MO_ADD + kind % 3, 0, wide, a, b),
                             .second = (uint64_t)overflows(kind, wide, a, b)});
        }
      }
      for (unsigned op = MO_NEG; op <= MO_NOT; op++) {
        know(list, (Known){.op = op,
                           .type = type,
                           .a = a,
                           .expected = whole_result(op, 0, wide, a, 0)});
      }
      for (unsigned op = MO_CLZ; op <= MO_POPCOUNT; op++) {
        if (a || op == MO_POPCOUNT) {
          know(list, (Known){.op = op,
                             .type = type,
                             .a = a,
                             .expected = whole_result(op, 0, wide, a, 0)});
        }
      }
      for (unsigned size = wide ? 8 : 2; size <= (wide ? 8 : 4); size *= 2) {
        uint64_t part = size == 2 ? a & 0xffff : a;
        know(list, (Known){.op = MO_BSWAP,
                           .type = type,
                           .kind = size,
                           .a = part,
                           .expected = whole_result(MO_BSWAP, size, wide, part, 0)});
      }
      for (unsigned kind = 0; kind < 2; kind++) {
        know(list, (Known){.op = MO_SELECT,
                           .type = type,
                           .a = kind * 256,
                           .b = a,
                           .c = ~a & mask,
                           .expected = kind ? a : ~a & mask});
      }
      for (unsigned kind = MV_SIGN; kind <= MV_UNSIGNED; kind++) {
        if ((kind <= MV_ZERO && wide) ||
            ((kind == MV_WRAP || kind == MV_S32) && !wide)) {
          continue;
        }
        unsigned from = kind >= MV_SIGNED ? MT_F32
                        : kind <= MV_ZERO ? MT_I64
                        : kind == MV_WRAP ? MT_I32
                                          : type;
        for (unsigned to = from; to <= (kind >= MV_SIGNED ? MT_F64 : from); to++) {
          Known k = {
              .op = MO_CONVERT, .type = type, .result = to, .kind = kind, .a = a};
          k.expected = converted(&k);
          know(list, k);
        }
      }
      Known same = {.op = MO_CONVERT,
                    .type = type,
                    .result = wide ? MT_F64 : MT_F32,
                    .kind = MV_BITS,
                    .a = a,
                    .expected = a};
      know(list, same);
    }
  }
}

static uint64_t float_bits(int wide, double value) {
  Number n = {0};
  if (wide) {
    n.d = value;
  } else {
    n.f = (float)value;
  }
  return n.bits;
}

static void know_floats(KnownList *list) {
  static const double values[] = {0.0,       -0.0,     1,         -1,    0.1,
                                  2.5,       -1e10,    1e30,      3e-39, 16777217,
                                  123456.75, INFINITY, -INFINITY, NAN};
  static const double whole[] = {0,
                                 -0.5,
                                 1.9,
                                 -1.9,
                                 1000000.5,
                                 2147483647.0,
                                 -2147483648.0,
                                 4294967295.0,
                                 9007199254740993.0,
                                 9.2233720368547e18,
                                 1.8e19};

  enum {
    VALUES = sizeof values / sizeof *values,
    WHOLE = sizeof whole / sizeof *whole
  };

  for (unsigned type = MT_F32; type <= MT_F64; type++) {
    int wide = type == MT_F64;
    for (int i = 0; i < VALUES; i++) {
      uint64_t a = float_bits(wide, values[i]);
      for (int k = 0; k < VALUES; k++) {
        uint64_t b = float_bits(wide, values[k]);
        for (unsigned op = MO_ADD; op <= MO_DIV; op++) {
          know(list, (Known){.op = op,
                             .type = type,
                             .a = a,
                             .b = b,
                             .expected = float_result(op, 0, wide, a, b)});
        }
        for (unsigned kind = 0; kind < MC_ULT; kind++) {
          know(list, (Known){.op = MO_COMPARE,
                             .type = type,
                             .kind = kind,
                             .a = a,
                             .b = b,
                             .expected = float_result(MO_COMPARE, kind, wide, a, b)});
        }
        know(list, (Known){.op = MO_COPYSIGN,
                           .type = type,
                           .a = a,
                           .b = b,
                           .expected = float_result(MO_COPYSIGN, 0, wide, a, b)});
      }
      static const unsigned char single[] = {MO_NEG, MO_ABS, MO_SQRT};
      for (int k = 0; k < 3; k++) {
        know(list, (Known){.op = single[k],
                           .type = type,
                           .a = a,
                           .expected = float_result(single[k], 0, wide, a, 0)});
      }
      Known k = {.op = MO_CONVERT,
                 .type = type,
                 .result = wide ? MT_F32 : MT_F64,
                 .kind = MV_FLOAT,
                 .a = a};
      k.expected = converted(&k);
      know(list, k);
      know(list, (Known){.op = MO_CONVERT,
                         .type = type,
                         .result = wide ? MT_I64 : MT_I32,
                         .kind = MV_BITS,
                         .a = a,
                         .expected = a});
    }
    for (int i = 0; i < WHOLE; i++) {
      Number from = {float_bits(wide, whole[i])};
      double value = wide ? from.d : (double)from.f;
      for (unsigned result = MT_I32; result <= MT_I64; result++) {
        double most = result == MT_I64 ? 9223372036854775808.0 : 2147483648.0;
        Known k = {.op = MO_CONVERT, .type = type, .result = result, .a = from.bits};
        if (value >= -most && value < most) {
          k.kind = MV_TO_SIGNED;
          k.expected = converted(&k);
          know(list, k);
        }
        if (value > -1 && value < 2 * most) {
          k.kind = MV_TO_UNSIGNED;
          k.expected = converted(&k);
          know(list, k);
        }
      }
    }
  }
}

/* A NaN is right with any bits, unless an operation only moves them. */
static int is_nan(const Known *k) {
  Number n = {k->expected};
  int moves = k->op == MO_NEG || k->op == MO_ABS || k->op == MO_COPYSIGN ||
              (k->op == MO_CONVERT && k->kind == MV_BITS);
  return !moves &&
         (k->result == MT_F32 ? n.f != n.f : k->result == MT_F64 && n.d != n.d);
}

static void check_load(Maker *m, uint32_t *to, uint32_t table, unsigned type,
                       int64_t at) {
  static const unsigned char kinds[] = {0, ML_I32, ML_I64, ML_F32, ML_F64};
  *to = new_register(m, type);
  MachineOp *op = machine_op(m->f, MO_LOAD, type, *to, table, MACHINE_NONE);
  op->kind = kinds[type];
  op->value = at;
  op->is_volatile = 1;
}

/* Compares VALUE with the number at AT, prints LINE if they differ and counts it. */
static void check_value(Maker *m, uint32_t value, int nan, uint32_t table, int64_t at,
                        uint32_t bad, uint32_t line) {
  unsigned type = m->f->types[value];
  uint32_t wrong = machine_label(m->f), next = machine_label(m->f), same;
  if (nan) {
    same = compare(m, MC_NE, type, value, value);
  } else {
    unsigned whole = type == MT_F32 ? MT_I32 : type == MT_F64 ? MT_I64 : type;
    uint32_t expected;
    check_load(m, &expected, table, whole, at);
    value = whole == type ? value : convert(m, MV_BITS, type, whole, value);
    same = compare(m, MC_EQ, whole, value, expected);
  }
  branch(m, same, next, wrong);
  machine_place(m->f, wrong);
  print(m, constant(m, MT_I64, line));
  machine_op(m->f, MO_CONST, MT_I32, bad, MACHINE_NONE, MACHINE_NONE)->value = 1;
  jump(m, next);
  machine_place(m->f, next);
}

MachineUnit *machine_operations(void) {
  enum { PER_FUNCTION = 100, ROW = 40 };

  static unsigned char *table_bytes; /* The unit points to it until the program ends. */
  KnownList list = {0};
  Maker *m = begin(1);
  know_integers(&list);
  know_floats(&list);
  free(table_bytes);
  table_bytes = calloc(list.count, ROW);
  if (!table_bytes) {
    abort();
  }
  for (size_t i = 0; i < list.count; i++) {
    const Known *k = &list.items[i];
    const uint64_t row[] = {k->a, k->b, k->c, k->expected, k->second};
    memcpy(table_bytes + ROW * i, row, ROW);
  }
  uint32_t table =
      symbol(m, "table_of_results", MD_DATA, ROW * list.count, 8, table_bytes);
  uint32_t parts[256];
  size_t part_count = 0;
  for (size_t first = 0; first < list.count; first += PER_FUNCTION) {
    MachineFunction *f = start(m, "part", MB_LOCAL, &parts[part_count++]);
    f->result = (MachineValue){.type = MT_I32};
    f->never_inline = 1;
    uint32_t base = address(m, MO_SYMBOL, table, 0), bad = constant(m, MT_I32, 0);
    for (size_t i = first; i < list.count && i < first + PER_FUNCTION; i++) {
      const Known *k = &list.items[i];
      int64_t row = (int64_t)(ROW * i);
      uint32_t a, b = MACHINE_NONE, c = MACHINE_NONE;
      f->line = (uint32_t)i;
      int shifts = k->op >= MO_SHL && k->op <= MO_ROTL;
      check_load(m, &a, base, k->op == MO_SELECT ? MT_I32 : k->type, row);
      if (k->op <= MO_ROTL || k->op == MO_COMPARE || k->op == MO_SELECT ||
          k->op == MO_COPYSIGN || k->op >= MO_HIGH) {
        check_load(m, &b, base, shifts ? MT_I32 : k->type, row + 8);
      }
      if (k->op == MO_SELECT) {
        check_load(m, &c, base, k->type, row + 16);
      } else if (k->op == MO_OVERFLOW) {
        c = new_register(m, MT_I32);
      }
      uint32_t to = new_register(m, k->result);
      MachineOp *op = machine_op(f, k->op, k->type, to, a, b);
      op->c = c;
      op->kind = (unsigned char)k->kind;
      op->result = (unsigned char)k->result;
      check_value(m, to, is_nan(k), base, row + 24, bad, (uint32_t)i);
      if (k->op == MO_OVERFLOW) {
        check_value(m, c, 0, base, row + 32, bad, (uint32_t)i);
      }
    }
    machine_op(f, MO_RETURN, MT_I32, MACHINE_NONE, bad, MACHINE_NONE);
  }
  uint32_t main_symbol;
  MachineFunction *f = start(m, "main", MB_GLOBAL, &main_symbol);
  f->result = (MachineValue){.type = MT_I32};
  uint32_t bad = constant(m, MT_I32, 0);
  for (size_t i = 0; i < part_count; i++) {
    MachineCall call = {.result = {.type = MT_I32}};
    uint32_t got = new_register(m, MT_I32);
    machine_op(f, MO_CALL, 0, got, parts[i], machine_call(f, call, NULL));
    machine_op(f, MO_OR, MT_I32, bad, bad, got);
  }
  print(m, constant(m, MT_I64, list.count));
  free(list.items);
  return finish(m, bad);
}
