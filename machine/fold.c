/* Simplifies the operations of a function: known values, repeated work, copies, results
 * that nobody uses, and multiplication and division by a constant. */
#include "facts.h"

enum {
  WAYS = 4,
  MOST_STATES = 48, /* writes to memory between a value there and what looks for it */
  MOST_BEHIND = 512 /* operations between a store and the one that replaces it */
};

/* A state of memory. */
typedef struct {
  uint32_t store;  /* the MO_STORE in OUT that made it plus one, or 0 */
  uint32_t before; /* the state before that */
} State;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  MachineFacts facts;
  uint32_t count, capacity; /* of facts.out */
  uint32_t registers;       /* room in the lists of facts */
  uint32_t *table; /* operations by what they calculate: their number plus one. WAYS of
                      them that follow each other share a hash, the newest first. */
  uint32_t mask;
  /* Every write to memory begins another state of it, and so does a block that is
   * reached with different ones. */
  uint32_t state, state_count, state_capacity;
  State *states;
  uint32_t *state_after; /* each block, or 0 as long as that is not known */
  uint32_t *state_of;    /* what a load in OUT saw */
  uint32_t first;        /* the first operation of the block in OUT */
} Fold;

/* ---------- what is known about a register ---------- */

static const MachineOp *known(const Fold *f, uint32_t r) {
  uint32_t d = r == MACHINE_NONE ? V_NONE : definition(&f->facts, r);
  return d == V_NONE ? NULL : f->facts.out + d;
}

static unsigned width_of(const Fold *f, uint32_t r, int depth);

/* The same for what operation SINCE read in R. */
static unsigned width_then(const Fold *f, uint32_t r, uint32_t since, int depth) {
  unsigned most = f->f->types[r] == MT_I64 ? 64 : 32;
  return depth && unchanged(&f->facts, r, since) ? width_of(f, r, depth - 1) : most;
}

/* The upper bits of R that are certainly clear start at this one. */
static unsigned width_of(const Fold *f, uint32_t r, int depth) {
  const MachineOp *op = known(f, r);
  unsigned most = f->f->types[r] == MT_I64 ? 64 : 32;
  if (!op) {
    return most;
  }
  uint32_t at = (uint32_t)(op - f->facts.out);
  int64_t value;
  switch (op->op) {
  case MO_LOAD:
    return op->kind == ML_U8 ? 8 : op->kind == ML_U16 ? 16 : most;
  case MO_COMPARE:
    return 1;
  case MO_CONST: {
    uint64_t bits = op->type == MT_I32 ? (uint32_t)op->value : (uint64_t)op->value;
    unsigned n = 0;
    while (bits) {
      bits >>= 1;
      n++;
    }
    return n;
  }
  case MO_AND: {
    unsigned left = width_then(f, op->a, at, depth);
    unsigned right = width_then(f, op->b, at, depth);
    return left < right ? left : right;
  }
  case MO_OR:
  case MO_XOR: {
    unsigned left = width_then(f, op->a, at, depth);
    unsigned right = width_then(f, op->b, at, depth);
    return left > right ? left : right;
  }
  case MO_SHR:
    if (was_number(&f->facts, op->b, at, &value)) {
      unsigned width = width_then(f, op->a, at, depth);
      unsigned count = (unsigned)value & (most - 1);
      return width > count ? width - count : 0;
    }
    return most;
  case MO_CONVERT:
    if (op->kind == MV_ZERO) {
      unsigned width = width_then(f, op->a, at, depth);
      return width < 32 ? width : 32;
    }
    return most;
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
    return 7;
  default:
    return most;
  }
}

/* ---------- writing ---------- */

static void more_registers(Fold *f, uint32_t count) {
  if (count <= f->registers) {
    return;
  }
  uint32_t next = 2 * count + 16;
  uint32_t **lists[] = {&f->facts.writes, &f->facts.def, &f->facts.def_block};
  for (int k = 0; k < 3; k++) {
    uint32_t *made = NEW(f->m, uint32_t, next);
    if (f->registers) {
      memcpy(made, *lists[k], f->registers * sizeof *made);
    }
    if (k == 1) {
      memset(made + f->registers, 0xff, (next - f->registers) * sizeof *made);
    }
    *lists[k] = made;
  }
  f->registers = next;
}

/* A register that one operation of this pass writes. */
static uint32_t fresh(Fold *f, unsigned type) {
  uint32_t r = machine_register(f->f, type);
  more_registers(f, r + 1);
  f->facts.writes[r] = 1;
  return r;
}

static MachineOp *write(Fold *f, MachineOp op) {
  if (f->count == f->capacity) {
    MachineOp *made = RAW(f->m, MachineOp, 2 * (size_t)f->capacity);
    uint32_t *states = RAW(f->m, uint32_t, 2 * (size_t)f->capacity);
    memcpy(made, f->facts.out, f->count * sizeof *made);
    memcpy(states, f->state_of, f->count * sizeof *states);
    f->facts.out = made;
    f->state_of = states;
    f->capacity *= 2;
  }
  if (op.to != MACHINE_NONE) {
    now_writes(&f->facts, op.to, f->count);
  }
  if (op.op == MO_OVERFLOW) {
    now_writes(&f->facts, op.c, f->count);
  }
  f->facts.out[f->count] = op;
  f->state_of[f->count] = f->state;
  return f->facts.out + f->count++;
}

static void write_copy(Fold *f, const MachineOp *op, uint32_t from) {
  if (from != op->to) {
    unsigned type = f->f->types[op->to];
    write(f, (MachineOp){.op = MO_COPY,
                         .type = (unsigned char)type,
                         .line = op->line,
                         .to = op->to,
                         .a = from,
                         .b = MACHINE_NONE,
                         .c = MACHINE_NONE});
  }
}

static void write_once(Fold *f, MachineOp op);

static void write_number(Fold *f, const MachineOp *op, int64_t value) {
  unsigned type = f->f->types[op->to];
  write_once(f, (MachineOp){.op = MO_CONST,
                            .type = (unsigned char)type,
                            .line = op->line,
                            .to = op->to,
                            .a = MACHINE_NONE,
                            .b = MACHINE_NONE,
                            .c = MACHINE_NONE,
                            .value = type == MT_I32 ? (int32_t)value : value});
}

static uint32_t number(Fold *f, uint32_t line, unsigned type, int64_t value) {
  MachineOp op = {.line = line, .to = fresh(f, type)};
  write_number(f, &op, value);
  return op.to;
}

/* ---------- operands ---------- */

/* The operation that R comes from if that gives the same everywhere. */
static const MachineOp *fixed(const Fold *f, uint32_t r) {
  const MachineOp *op = known(f, r);
  return op && is_fixed(op) ? op : NULL;
}

/* Operands count as the same if they have to be, whatever their registers are. */
static uint64_t hash_operand(const Fold *f, uint32_t r) {
  const MachineOp *op = fixed(f, r);
  uint64_t h = op ? ((uint64_t)op->value ^ (uint64_t)op->op << 56) *
                            UINT64_C(0x9e3779b97f4a7c15) +
                        (op->op == MO_CONST ? 0 : op->a)
                  : r;
  return h ^ h >> 32;
}

/* Whether NOW holds what THEN held when operation AT read it. */
static int same_operand(const Fold *f, uint32_t now, uint32_t then, uint32_t at) {
  if (now == then) {
    return now == MACHINE_NONE || unchanged(&f->facts, now, at);
  }
  const MachineOp *x = fixed(f, now), *y = fixed(f, then);
  return x && y && unchanged(&f->facts, then, at) && x->op == y->op &&
         x->type == y->type && x->value == y->value &&
         (x->op == MO_CONST || x->a == y->a);
}

/* ---------- memory ---------- */

/* Memory is now in a state that only the MO_STORE before STORE tells about, if any. */
static void new_state(Fold *f, uint32_t store) {
  if (f->state_count == f->state_capacity) {
    size_t next = f->state_capacity ? 2 * (size_t)f->state_capacity : 64;
    State *made = NEW(f->m, State, next);
    if (f->state_count) {
      memcpy(made, f->states, f->state_count * sizeof *made);
    }
    f->states = made;
    f->state_capacity = (uint32_t)next;
  }
  f->states[f->state_count] = (State){store, f->state};
  f->state = f->state_count++;
}

/* Whether the load OP finds the same now as in the state THEN. */
static int still_there(const Fold *f, const MachineOp *op, uint32_t then) {
  uint32_t state = f->state;
  for (int n = 0; n < MOST_STATES && state != then; n++) {
    const State *s = f->states + state;
    if (!s->store || machine_overlap(&f->facts, f->u, s->store - 1, op, V_NONE)) {
      return 0;
    }
    state = s->before;
  }
  return state == then;
}

/* What the load OP finds if a store put it there, or V_NONE. */
static uint32_t stored_value(const Fold *f, const MachineOp *op) {
  static const unsigned char stores[ML_KINDS] = {[ML_I32] = MS_I32 + 1,
                                                 [ML_I64] = MS_I64 + 1,
                                                 [ML_F32] = MS_F32 + 1,
                                                 [ML_F64] = MS_F64 + 1};
  if (!stores[op->kind]) {
    return V_NONE;
  }
  uint32_t state = f->state;
  for (int n = 0; n < MOST_STATES && f->states[state].store; n++) {
    uint32_t at = f->states[state].store - 1;
    const MachineOp *old = f->facts.out + at;
    if (old->value == op->value && old->kind + 1 == stores[op->kind] &&
        same_operand(f, op->a, old->a, at)) {
      return !old->is_volatile && unchanged(&f->facts, old->b, at) ? old->b : V_NONE;
    }
    if (machine_overlap(&f->facts, f->u, at, op, V_NONE)) {
      return V_NONE;
    }
    state = f->states[state].before;
  }
  return V_NONE;
}

/* Whether an operation between the store at AT and the next one to come may need what
 * it stores. Calls and the like begin a state of memory that hides the store. */
static int is_needed(const Fold *f, uint32_t at) {
  for (uint32_t k = at + 1; k < f->count; k++) {
    const MachineOp *op = f->facts.out + k;
    if (op->op == MO_LOAD &&
        (op->is_volatile || machine_overlap(&f->facts, f->u, at, op, k))) {
      return 1;
    }
  }
  return 0;
}

/* Removes the store in this block whose bytes the store OP, which comes next, replaces
 * before something reads them. */
static void remove_replaced(Fold *f, const MachineOp *op) {
  uint32_t state = f->state;
  for (int n = 0; n < MOST_STATES && f->states[state].store; n++) {
    uint32_t at = f->states[state].store - 1;
    MachineOp *old = f->facts.out + at;
    if (at < f->first || f->count - at > MOST_BEHIND) {
      return;
    }
    if (old->op == MO_STORE && !old->is_volatile && old->value >= op->value &&
        old->value - op->value <= machine_bytes(op) - machine_bytes(old) &&
        same_operand(f, op->a, old->a, at)) {
      if (!is_needed(f, at)) {
        old->op = MO_NOTHING;
      }
      return;
    }
    state = f->states[state].before;
  }
}

/* Whether the load OP reads whole numbers of a constant, such as a letter of a string.
 */
static int constant_value(const Fold *f, const MachineOp *op, int64_t *value) {
  uint32_t d = definition(&f->facts, op->a);
  if (d == V_NONE || f->facts.out[d].op != MO_SYMBOL || machine_is_float(op) ||
      op->kind == ML_V128) {
    return 0;
  }
  const MachineSymbol *symbol = f->u->symbols + f->facts.out[d].a;
  uint64_t bytes = (uint64_t)machine_bytes(op),
           offset = (uint64_t)f->facts.out[d].value + (uint64_t)op->value, word = 0;
  if (symbol->place != MD_CONST || symbol->binding == MB_WEAK || !symbol->bytes ||
      symbol->address_count || symbol->size < bytes || offset > symbol->size - bytes) {
    return 0;
  }
  for (uint64_t k = 0; k < bytes; k++) {
    word |= (uint64_t)symbol->bytes[offset + k] << 8 * k;
  }
  *value = op->kind == ML_S8    ? (int8_t)word
           : op->kind == ML_S16 ? (int16_t)word
                                : (int64_t)word;
  return 1;
}

/* ---------- repeated work ---------- */

static uint32_t hash_of(const Fold *f, const MachineOp *op) {
  uint64_t h = (uint64_t)op->op | (uint64_t)op->type << 8 | (uint64_t)op->kind << 16 |
               (uint64_t)op->result << 24 | hash_operand(f, op->a) << 32;
  h = (h ^ hash_operand(f, op->b) * UINT64_C(0x9e3779b97f4a7c15)) *
      UINT64_C(0xbf58476d1ce4e5b9);
  h ^= h >> 29;
  h = (h ^ (uint64_t)op->value ^ hash_operand(f, op->c) << 17) *
      UINT64_C(0x94d049bb133111eb);
  return (uint32_t)(h >> 32);
}

static int repeats(const MachineOp *op) {
  switch (op->op) {
  case MO_CONST:
    /* An immediate operand can stay with each use. A wider mask costs a separate
     * ten-byte move each time, so keep one copy for the block. */
    return op->type == MT_I64 && op->value != (int64_t)(int32_t)op->value &&
           op->value != (int64_t)(uint32_t)op->value;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_DIV:
  case MO_UDIV:
  case MO_REM:
  case MO_UREM:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_ROTL:
  case MO_NEG:
  case MO_NOT:
  case MO_COMPARE:
  case MO_CONVERT:
  case MO_SELECT:
  case MO_SQRT:
  case MO_ABS:
  case MO_COPYSIGN:
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
  case MO_BSWAP:
  case MO_HIGH:
  case MO_UHIGH:
    return 1;
  case MO_LOAD:
    return !op->is_volatile;
  default:
    return 0;
  }
}

/* Slow enough to keep the result for other blocks. */
static int is_slow(const MachineOp *op) {
  return op->op == MO_MUL || (op->op >= MO_DIV && op->op <= MO_UREM) ||
         op->op == MO_HIGH || op->op == MO_UHIGH || op->op == MO_POPCOUNT ||
         op->op == MO_SQRT ||
         (op->type >= MT_F32 && (op->op == MO_ADD || op->op == MO_SUB)) ||
         (op->op == MO_CONVERT && (op->kind == MV_SIGNED || op->kind == MV_UNSIGNED));
}

/* Whether operation AT in OUT has the result of OP, and still has it. */
static int gives_same(const Fold *f, const MachineOp *op, uint32_t at) {
  const MachineOp *old = f->facts.out + at;
  if (old->op != op->op || old->type != op->type || old->kind != op->kind ||
      old->result != op->result || old->value != op->value || old->to == MACHINE_NONE ||
      definition(&f->facts, old->to) != at) {
    return 0;
  }
  if (at < f->facts.block_start && op->op != MO_LOAD && !is_slow(op)) {
    return 0;
  }
  if (op->op == MO_LOAD && !still_there(f, op, f->state_of[at])) {
    return 0;
  }
  return same_operand(f, op->a, old->a, at) && same_operand(f, op->b, old->b, at) &&
         same_operand(f, op->c, old->c, at);
}

/* Writes OP, or a copy of the result if the same is there already. */
static void write_once(Fold *f, MachineOp op) {
  if (!repeats(&op)) {
    write(f, op);
    return;
  }
  uint32_t *ways = f->table + (hash_of(f, &op) & f->mask);
  for (int k = 0; k < WAYS && ways[k]; k++) {
    if (gives_same(f, &op, ways[k] - 1)) {
      write_copy(f, &op, f->facts.out[ways[k] - 1].to);
      return;
    }
  }
  write(f, op);
  memmove(ways + 1, ways, (WAYS - 1) * sizeof *ways);
  ways[0] = f->count;
}

static uint32_t made(Fold *f, uint32_t line, unsigned op, unsigned type, unsigned kind,
                     unsigned result, uint32_t a, uint32_t b) {
  uint32_t to = fresh(f, result);
  write_once(f, (MachineOp){.op = (unsigned char)op,
                            .type = (unsigned char)type,
                            .kind = (unsigned char)kind,
                            .result = (unsigned char)(op == MO_CONVERT ? result : 0),
                            .line = line,
                            .to = to,
                            .a = a,
                            .b = b,
                            .c = MACHINE_NONE});
  return original(&f->facts, to);
}

/* ---------- calculating ---------- */

static int64_t wrapped(unsigned type, uint64_t value) {
  return type == MT_I32 ? (int32_t)(uint32_t)value : (int64_t)value;
}

int machine_compare(unsigned kind, unsigned type, int64_t x, int64_t y) {
  uint64_t left = type == MT_I32 ? (uint32_t)x : (uint64_t)x;
  uint64_t right = type == MT_I32 ? (uint32_t)y : (uint64_t)y;
  switch (kind) {
  case MC_EQ:
    return x == y;
  case MC_NE:
    return x != y;
  case MC_LT:
    return x < y;
  case MC_LE:
    return x <= y;
  case MC_GT:
    return x > y;
  case MC_GE:
    return x >= y;
  case MC_ULT:
    return left < right;
  case MC_ULE:
    return left <= right;
  case MC_UGT:
    return left > right;
  default:
    return left >= right;
  }
}

/* X OP Y for integers. Returns 0 if that has no value. */
int machine_calculate(unsigned op, unsigned type, int64_t x, int64_t y, int64_t *out) {
  uint64_t a = type == MT_I32 ? (uint32_t)x : (uint64_t)x;
  uint64_t b = type == MT_I32 ? (uint32_t)y : (uint64_t)y, value;
  unsigned count = (unsigned)y & (type == MT_I32 ? 31 : 63);
  int64_t least = type == MT_I32 ? INT32_MIN : INT64_MIN;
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
  case MO_REM:
    if (!y || (y == -1 && x == least)) {
      return 0;
    }
    value = (uint64_t)(op == MO_DIV ? x / y : x % y);
    break;
  case MO_UDIV:
  case MO_UREM:
    if (!b) {
      return 0;
    }
    value = op == MO_UDIV ? a / b : a % b;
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
    value = a << count;
    break;
  case MO_SHR:
    value = a >> count;
    break;
  case MO_SAR:
    value = (uint64_t)(x >= 0 ? x >> count : ~(~x >> count));
    break;
  case MO_ROTL:
    value = count ? a << count | a >> ((type == MT_I32 ? 32 : 64) - count) : a;
    break;
  default:
    return 0;
  }
  *out = wrapped(type, value);
  return 1;
}

static int power_of(uint64_t value) {
  int n = 0;
  if (!value || (value & (value - 1))) {
    return -1;
  }
  while (value >>= 1) {
    n++;
  }
  return n;
}

/* The upper 64 bits of 2^128 / D, rounded up, and more: Warren, Hacker's Delight, 10-1
 * and 10-10. Multiplying by MAGIC, taking the upper half, perhaps adding the number,
 * and shifting divides by D. */
typedef struct {
  uint64_t magic;
  unsigned shift;
  int add;
} Magic;

static Magic signed_magic(int64_t d) {
  const uint64_t two63 = UINT64_C(1) << 63;
  uint64_t size = d < 0 ? 0 - (uint64_t)d : (uint64_t)d,
           t = two63 + ((uint64_t)d >> 63);
  uint64_t most = t - 1 - t % size, q1 = two63 / most, r1 = two63 - q1 * most;
  uint64_t q2 = two63 / size, r2 = two63 - q2 * size, delta;
  unsigned p = 63;
  do {
    p++;
    q1 *= 2;
    r1 *= 2;
    if (r1 >= most) {
      q1++;
      r1 -= most;
    }
    q2 *= 2;
    r2 *= 2;
    if (r2 >= size) {
      q2++;
      r2 -= size;
    }
    delta = size - r2;
  } while (q1 < delta || (q1 == delta && !r1));
  return (Magic){d < 0 ? 0 - (q2 + 1) : q2 + 1, p - 64, 0};
}

static Magic unsigned_magic(uint64_t d) {
  const uint64_t two63 = UINT64_C(1) << 63;
  Magic m = {0};
  uint64_t most = UINT64_MAX - (0 - d) % d, q1 = two63 / most, r1 = two63 - q1 * most;
  uint64_t q2 = (two63 - 1) / d, r2 = (two63 - 1) - q2 * d, delta;
  unsigned p = 63;
  do {
    p++;
    if (r1 >= most - r1) {
      q1 = 2 * q1 + 1;
      r1 = 2 * r1 - most;
    } else {
      q1 *= 2;
      r1 *= 2;
    }
    if (r2 + 1 >= d - r2) {
      m.add |= q2 >= two63 - 1;
      q2 = 2 * q2 + 1;
      r2 = 2 * r2 + 1 - d;
    } else {
      m.add |= q2 >= two63;
      q2 *= 2;
      r2 = 2 * r2 + 1;
    }
    delta = d - 1 - r2;
  } while (p < 128 && (q1 < delta || (q1 == delta && !r1)));
  m.magic = q2 + 1;
  m.shift = p - 64;
  return m;
}

/* A factor of 32 bits and a shift that divide every number below 2^BITS by D: Granlund
 * and Montgomery, Division by Invariant Integers using Multiplication. The product fits
 * in 64 bits. Returns 0 if the factor needs more. */
static int short_magic(uint32_t d, unsigned bits, uint64_t *factor, unsigned *shift) {
  for (unsigned s = 32; s < 63; s++) {
    uint64_t power = UINT64_C(1) << s, m = power / d + 1;
    if (m >> 32) {
      return 0;
    }
    /* The error, times the largest number, has to stay below one step of 1 / D. */
    if (m * d - power <= power >> bits) {
      *factor = m;
      *shift = s;
      return 1;
    }
  }
  return 0;
}

/* Divide a 32-bit value by a positive non-power of two. Use the low product when
 * it fits. Otherwise take the high half with the full 64-bit reciprocal (Lemire,
 * Kaser and Kurz, Faster Remainder by Direct Computation). The caller corrects
 * negative dividends to round toward zero. */
static uint32_t divide_word(Fold *f, uint32_t line, uint32_t x, uint32_t d, int uns) {
  uint64_t factor;
  unsigned shift;
  int low = short_magic(d, uns ? 32 : 31, &factor, &shift);
  if (!low && uns && !(d & 1)) {
    /* floor(x / (2^k * odd)) = floor((x >> k) / odd). The smaller
     * dividend can admit an immediate multiplier instead of a wide mul. */
    unsigned k = (unsigned)power_of(d & (0u - d));
    if (short_magic(d >> k, 32 - k, &factor, &shift) && factor <= INT32_MAX) {
      x = made(f, line, MO_SHR, MT_I32, 0, MT_I32, x, number(f, line, MT_I32, k));
      low = 1;
    }
  }
  uint32_t wide =
      made(f, line, MO_CONVERT, MT_I32, uns ? MV_ZERO : MV_SIGN, MT_I64, x, V_NONE);
  if (low) {
    wide = made(f, line, MO_MUL, MT_I64, 0, MT_I64, wide,
                number(f, line, MT_I64, (int64_t)factor));
    wide = made(f, line, uns ? MO_SHR : MO_SAR, MT_I64, 0, MT_I64, wide,
                number(f, line, MT_I32, shift));
  } else {
    uint32_t by = number(f, line, MT_I64, (int64_t)(UINT64_MAX / d + 1));
    wide = made(f, line, uns ? MO_UHIGH : MO_HIGH, MT_I64, 0, MT_I64, wide, by);
  }
  return made(f, line, MO_CONVERT, MT_I64, MV_WRAP, MT_I32, wide, V_NONE);
}

/* X / D, or its remainder, without a division. Returns 0 if D has no such way. */
static int divide(Fold *f, MachineOp *op, int64_t d) {
  unsigned type = op->type, line = op->line, bits = type == MT_I32 ? 32 : 64;
  int rest = op->op == MO_REM || op->op == MO_UREM;
  int is_unsigned = op->op == MO_UDIV || op->op == MO_UREM;
  uint32_t x = op->a, quotient;
  uint64_t size = type == MT_I32 ? (uint32_t)d : (uint64_t)d;
  if (!d) {
    return 0;
  }
  if (is_unsigned) {
    int power = power_of(size);
    if (power >= 0) {
      MachineOp made_op = *op;
      made_op.op = rest ? MO_AND : MO_SHR;
      made_op.b =
          number(f, line, rest ? type : MT_I32, rest ? (int64_t)size - 1 : power);
      write_once(f, made_op);
      return 1;
    }
    if (type == MT_I32) {
      quotient = divide_word(f, line, x, (uint32_t)size, 1);
    } else {
      Magic m = unsigned_magic(size);
      uint32_t by = number(f, line, MT_I64, (int64_t)m.magic);
      quotient = made(f, line, MO_UHIGH, MT_I64, 0, MT_I64, x, by);
      if (m.add) {
        uint32_t left = made(f, line, MO_SUB, MT_I64, 0, MT_I64, x, quotient);
        left =
            made(f, line, MO_SHR, MT_I64, 0, MT_I64, left, number(f, line, MT_I32, 1));
        quotient = made(f, line, MO_ADD, MT_I64, 0, MT_I64, left, quotient);
        m.shift--;
      }
      if (m.shift) {
        quotient = made(f, line, MO_SHR, MT_I64, 0, MT_I64, quotient,
                        number(f, line, MT_I32, m.shift));
      }
    }
  } else {
    int64_t least = type == MT_I32 ? INT32_MIN : INT64_MIN;
    if (d == 1 || d == -1 || d == least) {
      return 0;
    }
    uint64_t positive = d < 0 ? 0 - (uint64_t)d : (uint64_t)d;
    int power = power_of(positive);
    if (power > 0) {
      /* A negative number gets D - 1 more, so that the shift rounds toward zero. */
      uint32_t bias =
          made(f, line, MO_SAR, type, 0, type, x, number(f, line, MT_I32, bits - 1));
      bias = made(f, line, MO_SHR, type, 0, type, bias,
                  number(f, line, MT_I32, (int)bits - power));
      uint32_t sum = made(f, line, MO_ADD, type, 0, type, x, bias);
      quotient =
          made(f, line, MO_SAR, type, 0, type, sum, number(f, line, MT_I32, power));
    } else if (type == MT_I32) {
      quotient = divide_word(f, line, x, (uint32_t)positive, 0);
      uint32_t sign =
          made(f, line, MO_SHR, MT_I32, 0, MT_I32, x, number(f, line, MT_I32, 31));
      quotient = made(f, line, MO_ADD, MT_I32, 0, MT_I32, quotient, sign);
    } else {
      Magic m = signed_magic((int64_t)positive);
      uint32_t by = number(f, line, MT_I64, (int64_t)m.magic);
      quotient = made(f, line, MO_HIGH, MT_I64, 0, MT_I64, x, by);
      if ((int64_t)m.magic < 0) {
        quotient = made(f, line, MO_ADD, MT_I64, 0, MT_I64, quotient, x);
      }
      if (m.shift) {
        quotient = made(f, line, MO_SAR, MT_I64, 0, MT_I64, quotient,
                        number(f, line, MT_I32, m.shift));
      }
      uint32_t sign =
          made(f, line, MO_SHR, MT_I64, 0, MT_I64, x, number(f, line, MT_I32, 63));
      quotient = made(f, line, MO_ADD, MT_I64, 0, MT_I64, quotient, sign);
    }
    if (d < 0) {
      quotient = made(f, line, MO_NEG, type, 0, type, quotient, V_NONE);
    }
  }
  if (rest) {
    uint32_t whole =
        made(f, line, MO_MUL, type, 0, type, quotient, number(f, line, type, d));
    MachineOp left = *op;
    left.op = MO_SUB;
    left.b = whole;
    write_once(f, left);
  } else {
    write_copy(f, op, quotient);
  }
  return 1;
}

static int calculate_float(MachineOp *op, int64_t x, int64_t y, int64_t *out) {
  if (op->type == MT_F64) {
    double a, b, value;
    memcpy(&a, &x, sizeof a);
    memcpy(&b, &y, sizeof b);
    value = op->op == MO_ADD   ? a + b
            : op->op == MO_SUB ? a - b
            : op->op == MO_MUL ? a * b
                               : a / b;
    if (value != value) {
      return 0;
    }
    memcpy(out, &value, sizeof value);
    return 1;
  }
  return 0;
}

static unsigned mirrored(unsigned kind) {
  static const unsigned char other[MC_KINDS] = {MC_EQ, MC_NE,  MC_GT,  MC_GE,  MC_LT,
                                                MC_LE, MC_UGT, MC_UGE, MC_ULT, MC_ULE};
  return other[kind];
}

static unsigned inverted(unsigned kind) {
  static const unsigned char other[MC_KINDS] = {MC_NE, MC_EQ,  MC_GE,  MC_GT,  MC_LE,
                                                MC_LT, MC_UGE, MC_UGT, MC_ULE, MC_ULT};
  return other[kind];
}

/* ---------- each operation ---------- */

/* Operations on two operands of one type. */
/* ---------- a word from its bytes ---------- */

typedef struct {
  uint32_t base; /* and where the bits from 0 on would be behind it */
  int64_t offset;
  uint64_t bytes; /* a bit for each that is there */
  unsigned loads;
} Word;

/* Adds what R holds, if that is made of loads. It starts at bit SHIFT of the word, and
 * bits from LIMIT on get lost. */
static int add_bytes(const Fold *f, Word *w, uint32_t r, unsigned shift, unsigned limit,
                     int depth) {
  const MachineOp *op = known(f, r);
  int64_t count = 0;
  if (!op || !depth || op->type > MT_I64) {
    return 0;
  }
  uint32_t at = (uint32_t)(op - f->facts.out);
  unsigned bits = op->type == MT_I64 ? 64 : 32;
  if (op->op == MO_OR || op->op == MO_SHL) {
    if (!unchanged(&f->facts, op->a, at) || !unchanged(&f->facts, op->b, at)) {
      return 0;
    }
    if (op->op == MO_OR) {
      return add_bytes(f, w, op->a, shift, limit, depth - 1) &&
             add_bytes(f, w, op->b, shift, limit, depth - 1);
    }
    limit = limit < shift + bits ? limit : shift + bits;
    return is_number(&f->facts, op->b, &count) &&
           add_bytes(f, w, op->a, shift + ((unsigned)count & (bits - 1)), limit,
                     depth - 1);
  }
  if (op->op == MO_CONVERT) {
    return (op->kind == MV_ZERO ||
            (op->kind == MV_SIGN && width_of(f, op->a, 4) < 32)) &&
           unchanged(&f->facts, op->a, at) &&
           add_bytes(f, w, op->a, shift, limit, depth - 1);
  }
  if (op->op != MO_LOAD || op->is_volatile ||
      (op->kind != ML_U8 && op->kind != ML_U16 && op->kind != ML_I32) || shift % 8 ||
      !unchanged(&f->facts, op->a, at) || !still_there(f, op, f->state_of[at])) {
    return 0;
  }
  unsigned size = (unsigned)machine_bytes(op), first = shift / 8;
  if (shift + 8 * size > limit) {
    return 0;
  }
  uint64_t bytes = ((UINT64_C(1) << size) - 1) << first;
  if (!w->loads) {
    w->base = op->a;
    w->offset = op->value - (int64_t)first;
  }
  if (w->base != op->a || w->offset != op->value - (int64_t)first || w->bytes & bytes) {
    return 0;
  }
  w->loads++;
  w->bytes |= bytes;
  return 1;
}

/* p[0] | p[1] << 8 and so on is one load. */
static int load_word(Fold *f, const MachineOp *op) {
  Word w = {.base = MACHINE_NONE};
  unsigned bits = op->type == MT_I64 ? 64 : 32;
  if (!add_bytes(f, &w, op->a, 0, bits, 8) || !add_bytes(f, &w, op->b, 0, bits, 8) ||
      (w.bytes != 3 && w.bytes != 15 && w.bytes != 255)) {
    return 0;
  }
  unsigned kind = w.bytes == 3 ? ML_U16 : w.bytes == 15 ? ML_I32 : ML_I64;
  unsigned type = kind == ML_I64 ? MT_I64 : MT_I32;
  MachineOp load = {.op = MO_LOAD,
                    .type = (unsigned char)type,
                    .kind = (unsigned char)kind,
                    .aliases = 1,
                    .line = op->line,
                    .to = op->type == type ? op->to : fresh(f, type),
                    .a = w.base,
                    .b = MACHINE_NONE,
                    .c = MACHINE_NONE,
                    .value = w.offset};
  write_once(f, load);
  if (load.to != op->to) {
    write_once(f, (MachineOp){.op = MO_CONVERT,
                              .type = MT_I32,
                              .result = MT_I64,
                              .kind = MV_ZERO,
                              .line = op->line,
                              .to = op->to,
                              .a = load.to,
                              .b = MACHINE_NONE,
                              .c = MACHINE_NONE});
  }
  return 1;
}

/* ---------- rotating ---------- */

/* What a shift at AT counts: NUMBER, or REG or its negative, all modulo BITS. */
typedef struct {
  uint32_t reg;
  int is_negative;
  int64_t number;
} Count;

static Count count_of(const Fold *f, uint32_t r, uint32_t at, unsigned bits) {
  Count count = {.reg = r};
  int64_t value;
  for (int depth = 0; depth < 4; depth++) {
    if (is_number(&f->facts, count.reg, &value)) {
      count.reg = MACHINE_NONE;
      count.number = (count.is_negative ? 0 - value : value) & (bits - 1);
      break;
    }
    uint32_t d = definition(&f->facts, count.reg), next;
    if (d == V_NONE || d >= at) {
      break;
    }
    const MachineOp *op = f->facts.out + d;
    if (op->type != MT_I32) {
      break;
    }
    if (op->op == MO_AND && was_number(&f->facts, op->b, d, &value) &&
        (value & (bits - 1)) == bits - 1) {
      next = op->a;
    } else if (op->op == MO_NEG) {
      next = op->a;
    } else if (op->op == MO_SUB && was_number(&f->facts, op->a, d, &value) &&
               !(value & (bits - 1))) {
      next = op->b;
    } else {
      break;
    }
    if (!unchanged(&f->facts, next, d)) {
      break;
    }
    count.is_negative ^= op->op != MO_AND;
    count.reg = next;
  }
  return count;
}

/* x << n | x >> (width - n) */
static int rotate(Fold *f, MachineOp *op) {
  uint32_t a = definition(&f->facts, op->a), b = definition(&f->facts, op->b);
  if (a == V_NONE || b == V_NONE) {
    return 0;
  }
  const MachineOp *left = f->facts.out + a, *right = f->facts.out + b;
  if (left->op == MO_SHR) {
    const MachineOp *other = left;
    uint32_t at = a;
    left = right;
    right = other;
    a = b;
    b = at;
  }
  if (left->op != MO_SHL || right->op != MO_SHR || left->type != op->type ||
      right->type != op->type || left->a != right->a ||
      !unchanged(&f->facts, left->a, a) || !unchanged(&f->facts, left->a, b) ||
      !unchanged(&f->facts, left->b, a) || !unchanged(&f->facts, right->b, b)) {
    return 0;
  }
  unsigned bits = op->type == MT_I32 ? 32 : 64;
  Count x = count_of(f, left->b, a, bits), y = count_of(f, right->b, b, bits);
  if (x.reg != y.reg ||
      (x.reg == MACHINE_NONE ? x.number + y.number != bits
                             : x.is_negative == y.is_negative || op->op != MO_OR)) {
    return 0;
  }
  op->op = MO_ROTL;
  op->a = left->a;
  op->b = left->b;
  return 1;
}

/* A float times 2 is a sum, and one divided by a power of two a product. Both give the
 * same bits. Y is the number that is B. */
static void simplify_float(Fold *f, MachineOp *op, int64_t y) {
  unsigned bits = op->type == MT_F64 ? 52 : 23, bias = op->type == MT_F64 ? 1023 : 127;
  uint64_t number_bits = (uint64_t)y, power = number_bits >> bits;
  if (number_bits & ((UINT64_C(1) << bits) - 1)) {
    return;
  }
  if (op->op == MO_MUL && power == bias + 1) {
    op->op = MO_ADD;
    op->b = op->a;
  } else if (op->op == MO_DIV && power > 0 && power < 2 * (uint64_t)bias) {
    op->op = MO_MUL;
    op->b = number(f, op->line, op->type, (int64_t)((2 * bias - power) << bits));
  }
}

static void fold_pair(Fold *f, MachineOp op) {
  int64_t x = 0, y = 0, value;
  int floats = op.type >= MT_F32;
  int left = is_number(&f->facts, op.a, &x), right = is_number(&f->facts, op.b, &y);
  if (left && right &&
      (floats ? op.op <= MO_DIV && calculate_float(&op, x, y, &value)
              : machine_calculate(op.op, op.type, x, y, &value))) {
    write_number(f, &op, value);
    return;
  }
  if (floats) {
    if (left && op.op == MO_MUL) {
      uint32_t r = op.a;
      op.a = op.b;
      op.b = r;
      y = x;
      right = 1;
    }
    if (right) {
      simplify_float(f, &op, y);
    }
    write_once(f, op);
    return;
  }
  if (op.op == MO_OR && load_word(f, &op)) {
    return;
  }
  if ((op.op == MO_OR || op.op == MO_XOR || op.op == MO_ADD) && rotate(f, &op)) {
    write_once(f, op);
    return;
  }
  int commutes = op.op == MO_ADD || op.op == MO_MUL || op.op == MO_AND ||
                 op.op == MO_OR || op.op == MO_XOR;
  if (commutes && left) {
    uint32_t r = op.a;
    op.a = op.b;
    op.b = r;
    right = 1;
    y = x;
    left = 0;
  } else if (commutes && !right && op.a > op.b) {
    uint32_t r = op.a;
    op.a = op.b;
    op.b = r;
  }
  if (op.a == op.b) {
    if (op.op == MO_SUB || op.op == MO_XOR) {
      write_number(f, &op, 0);
      return;
    }
    if (op.op == MO_AND || op.op == MO_OR) {
      write_copy(f, &op, op.a);
      return;
    }
  }
  if (op.op == MO_SUB && left && !x) {
    op.op = MO_NEG;
    op.a = op.b;
    op.b = MACHINE_NONE;
    write_once(f, op);
    return;
  }
  if (!right) {
    write_once(f, op);
    return;
  }
  if (op.op == MO_SUB) {
    op.op = MO_ADD;
    y = wrapped(op.type, 0 - (uint64_t)y);
    op.b = number(f, op.line, op.type, y);
  }
  unsigned shift_type =
      op.op == MO_SHL || op.op == MO_SHR || op.op == MO_SAR || op.op == MO_ROTL;
  if (shift_type) {
    y &= op.type == MT_I32 ? 31 : 63;
  }
  switch (op.op) {
  case MO_ADD:
  case MO_OR:
  case MO_XOR:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_ROTL:
    if (!y) {
      write_copy(f, &op, op.a);
      return;
    }
    break;
  case MO_AND:
    if (!y) {
      write_number(f, &op, 0);
      return;
    }
    if (y == -1) {
      write_copy(f, &op, op.a);
      return;
    }
    if (y > 0 && power_of((uint64_t)y + 1) >= (int)width_of(f, op.a, 2)) {
      write_copy(f, &op, op.a);
      return;
    }
    break;
  case MO_MUL: {
    int power = power_of(op.type == MT_I32 ? (uint32_t)y : (uint64_t)y);
    if (!y) {
      write_number(f, &op, 0);
      return;
    }
    if (y == 1) {
      write_copy(f, &op, op.a);
      return;
    }
    if (power > 0) {
      op.op = MO_SHL;
      op.b = number(f, op.line, MT_I32, power);
      write_once(f, op);
      return;
    }
    break;
  }
  case MO_DIV:
  case MO_REM:
  case MO_UDIV:
  case MO_UREM:
    if (!divide(f, &op, y)) {
      write_once(f, op);
    }
    return;
  default:
    break;
  }
  /* (x + 1) + 2 and the like */
  uint32_t d = definition(&f->facts, op.a);
  if (d != V_NONE && f->facts.out[d].op == op.op && f->facts.out[d].type == op.type &&
      (op.op == MO_ADD || op.op == MO_AND || op.op == MO_OR || op.op == MO_XOR ||
       op.op == MO_MUL) &&
      was_number(&f->facts, f->facts.out[d].b, d, &x) &&
      unchanged(&f->facts, f->facts.out[d].a, d)) {
    uint32_t from = f->facts.out[d].a;
    machine_calculate(op.op, op.type, x, y, &value);
    op.a = from;
    op.b = number(f, op.line, op.type, value);
    if (op.op == MO_ADD && !value) {
      write_copy(f, &op, from);
      return;
    }
  }
  write_once(f, op);
}

static void fold_compare(Fold *f, MachineOp op) {
  int64_t x, y;
  if (op.type >= MT_F32) {
    write_once(f, op);
    return;
  }
  int left = is_number(&f->facts, op.a, &x), right = is_number(&f->facts, op.b, &y);
  if (left && right) {
    write_number(f, &op, machine_compare(op.kind, op.type, x, y));
    return;
  }
  if (op.a == op.b) {
    write_number(f, &op, machine_compare(op.kind, op.type, 0, 0));
    return;
  }
  if (left) {
    uint32_t r = op.a;
    op.a = op.b;
    op.b = r;
    op.kind = (unsigned char)mirrored(op.kind);
    y = x;
    right = 1;
  }
  if (right && !y && (op.kind == MC_EQ || op.kind == MC_NE)) {
    /* A comparison of a comparison */
    uint32_t d = definition(&f->facts, op.a);
    if (d != V_NONE && f->facts.out[d].op == MO_COMPARE) {
      MachineOp inner = f->facts.out[d];
      if (op.kind == MC_NE) {
        write_copy(f, &op, op.a);
        return;
      }
      if (inner.type < MT_F32 && unchanged(&f->facts, inner.a, d) &&
          unchanged(&f->facts, inner.b, d)) {
        inner.kind = (unsigned char)inverted(inner.kind);
        inner.to = op.to;
        inner.line = op.line;
        write_once(f, inner);
        return;
      }
    }
  }
  if (right && op.type == MT_I64 && y >= 0 && y <= INT32_MAX) {
    /* Numbers that were only made longer */
    uint32_t d = definition(&f->facts, op.a);
    if (d != V_NONE && f->facts.out[d].op == MO_CONVERT &&
        unchanged(&f->facts, f->facts.out[d].a, d)) {
      MachineOp inner = f->facts.out[d];
      if (inner.kind == MV_ZERO || (inner.kind == MV_SIGN && op.kind <= MC_GE)) {
        if (inner.kind == MV_ZERO && op.kind >= MC_LT && op.kind <= MC_GE) {
          op.kind = (unsigned char)(op.kind + (MC_ULT - MC_LT));
        }
        op.type = MT_I32;
        op.a = inner.a;
        op.b = number(f, op.line, MT_I32, y);
      }
    }
  }
  write_once(f, op);
}

int machine_convert(unsigned kind, int64_t x, int64_t *out) {
  switch (kind) {
  case MV_ZERO:
    *out = (int64_t)(uint32_t)x;
    return 1;
  case MV_S8:
    *out = (int8_t)x;
    return 1;
  case MV_S16:
    *out = (int16_t)x;
    return 1;
  case MV_S32:
  case MV_WRAP:
    *out = (int32_t)x;
    return 1;
  case MV_SIGN:
    *out = x;
    return 1;
  default:
    return 0;
  }
}

/* The bits of the number X, of type FROM, as a float of type TO. Returns 0 for a NaN.
 */
int machine_float(const MachineOp *op, int64_t x, unsigned to, int64_t *out) {
  double wide;
  float narrow;
  if (op->kind == MV_SIGNED) {
    wide = (double)x;
    narrow = (float)x;
  } else if (op->kind == MV_UNSIGNED) {
    uint64_t number = op->type == MT_I32 ? (uint32_t)x : (uint64_t)x;
    wide = (double)number;
    narrow = (float)number;
  } else if (op->kind == MV_FLOAT && op->type == MT_F64) {
    memcpy(&wide, &x, sizeof wide);
    narrow = (float)wide;
  } else if (op->kind == MV_FLOAT) {
    uint32_t bits = (uint32_t)x;
    memcpy(&narrow, &bits, sizeof narrow);
    wide = narrow;
  } else {
    return 0;
  }
  if (wide != wide || narrow != narrow) {
    return 0;
  }
  if (to == MT_F64) {
    memcpy(out, &wide, sizeof wide);
  } else {
    uint32_t bits;
    memcpy(&bits, &narrow, sizeof bits);
    *out = bits;
  }
  return 1;
}

static void fold_convert(Fold *f, MachineOp op) {
  int64_t x;
  uint32_t d = definition(&f->facts, op.a);
  const MachineOp *inner = d != V_NONE ? f->facts.out + d : NULL;
  if (op.kind <= MV_S32 && is_number(&f->facts, op.a, &x) &&
      machine_convert(op.kind, x, &x)) {
    write_number(f, &op, x);
    return;
  }
  if (f->f->types[op.to] >= MT_F32 && is_number(&f->facts, op.a, &x) &&
      machine_float(&op, x, f->f->types[op.to], &x)) {
    write_number(f, &op, x);
    return;
  }
  if (op.kind == MV_WRAP && inner && inner->op == MO_CONVERT &&
      inner->kind <= MV_ZERO && unchanged(&f->facts, inner->a, d)) {
    write_copy(f, &op, inner->a);
    return;
  }
  /* A float that went through an integer register, as in a copied struct. */
  if (op.kind == MV_BITS && inner && inner->op == MO_CONVERT &&
      inner->kind == MV_BITS && f->f->types[inner->a] == f->f->types[op.to] &&
      unchanged(&f->facts, inner->a, d)) {
    write_copy(f, &op, inner->a);
    return;
  }
  if (op.kind == MV_S32 && inner && inner->op == MO_CONVERT && inner->kind == MV_SIGN) {
    write_copy(f, &op, op.a);
    return;
  }
  if (op.kind == MV_S8 || op.kind == MV_S16) {
    unsigned bits = op.kind == MV_S8 ? 8 : 16;
    if (width_of(f, op.a, 2) < bits ||
        (inner && inner->op == MO_LOAD && inner->kind == ML_S8) ||
        (inner && inner->op == MO_LOAD && inner->kind == ML_S16 && op.kind == MV_S16)) {
      write_copy(f, &op, op.a);
      return;
    }
  }
  if (op.kind == MV_SIGN && width_of(f, op.a, 2) < 32) {
    op.kind = MV_ZERO;
  }
  write_once(f, op);
}

/* An address as a register and a number. */
static uint32_t made_like(Fold *f, const MachineOp *op, uint32_t a, uint32_t b) {
  return made(f, op->line, op->op, op->type, op->kind, op->type, a, b);
}

/* The number that is added somewhere within the address R moves to SUM. Returns R
 * without it. Then p[i + 1] and p[i] share their calculation. */
static uint32_t without_number(Fold *f, uint32_t r, int64_t *sum, int depth) {
  uint32_t d = definition(&f->facts, r);
  if (d == V_NONE || !depth) {
    return r;
  }
  MachineOp op = f->facts.out[d];
  int64_t value, inner = 0;
  if (op.type != MT_I64 || (op.op != MO_ADD && op.op != MO_SHL && op.op != MO_MUL) ||
      !unchanged(&f->facts, op.a, d) || !unchanged(&f->facts, op.b, d)) {
    return r;
  }
  int is_fixed_number = is_number(&f->facts, op.b, &value);
  uint32_t a = without_number(f, op.a, &inner, depth - 1), b = op.b;
  uint64_t more = (uint64_t)inner;
  if (op.op == MO_ADD && is_fixed_number) {
    more += (uint64_t)value;
  } else if (op.op == MO_ADD) {
    int64_t right = 0;
    b = without_number(f, op.b, &right, depth - 1);
    more += (uint64_t)right;
  } else if (!is_fixed_number) {
    return r;
  } else {
    more = op.op == MO_MUL ? more * (uint64_t)value : more << (value & 63);
  }
  uint64_t whole = (uint64_t)*sum + more;
  if (!more || (int64_t)whole != (int32_t)whole) {
    return r;
  }
  *sum = (int64_t)whole;
  return op.op == MO_ADD && is_fixed_number ? a : made_like(f, &op, a, b);
}

static void shorten_address(Fold *f, MachineOp *op) {
  enum { DEPTH = 4 };

  op->a = without_number(f, op->a, &op->value, DEPTH);
}

static void chase(void *data, uint32_t *reg) {
  *reg = original(&((Fold *)data)->facts, *reg);
}

static void fold_operation(Fold *f, MachineOp op) {
  int64_t value;
  machine_reads(f->f, &op, chase, f);
  switch (op.op) {
  case MO_NOTHING:
    return;
  case MO_CONST:
    write_number(f, &op, op.value);
    return;
  case MO_COPY:
    if (is_number(&f->facts, op.a, &value)) {
      write_number(f, &op, value);
    } else {
      write_copy(f, &op, op.a);
    }
    return;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_DIV:
  case MO_UDIV:
  case MO_REM:
  case MO_UREM:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_ROTL:
    fold_pair(f, op);
    return;
  case MO_NEG:
  case MO_NOT:
    if (op.type < MT_F32 && is_number(&f->facts, op.a, &value)) {
      write_number(
          f, &op,
          wrapped(op.type, op.op == MO_NEG ? 0 - (uint64_t)value : ~(uint64_t)value));
      return;
    }
    write_once(f, op);
    return;
  case MO_COMPARE:
    fold_compare(f, op);
    return;
  case MO_CONVERT:
    fold_convert(f, op);
    return;
  case MO_SELECT:
    if (op.b == op.c || is_number(&f->facts, op.a, &value)) {
      write_copy(f, &op, op.b == op.c || value ? op.b : op.c);
      return;
    }
    write_once(f, op);
    return;
  case MO_BRANCH:
    if (op.b == op.c || is_number(&f->facts, op.a, &value)) {
      op.a = op.b == op.c || value ? op.b : op.c;
      op.op = MO_JUMP;
      op.type = MT_VOID;
      op.b = op.c = MACHINE_NONE;
    }
    write(f, op);
    return;
  case MO_SWITCH:
    if (is_number(&f->facts, op.a, &value)) {
      const MachineSwitch *s = f->f->switches + op.b;
      uint32_t label = s->other;
      for (uint32_t k = 0; k < s->count; k++) {
        if (wrapped(op.type, (uint64_t)f->f->cases[s->first + k].value) == value) {
          label = f->f->cases[s->first + k].label;
          break;
        }
      }
      op = (MachineOp){.op = MO_JUMP,
                       .line = op.line,
                       .to = MACHINE_NONE,
                       .a = label,
                       .b = MACHINE_NONE,
                       .c = MACHINE_NONE};
    }
    write(f, op);
    return;
  case MO_LOAD: {
    shorten_address(f, &op);
    uint32_t from = op.is_volatile ? V_NONE : stored_value(f, &op);
    if (from != V_NONE) {
      write_copy(f, &op, from);
      return;
    }
    if (!op.is_volatile && constant_value(f, &op, &value)) {
      write_number(f, &op, value);
      return;
    }
    write_once(f, op);
    return;
  }
  case MO_STORE:
    shorten_address(f, &op);
    remove_replaced(f, &op);
    write(f, op);
    new_state(f, f->count);
    return;
  case MO_MOVE:
    if (!op.value || (op.a == op.b && !op.is_volatile)) {
      return;
    }
    write(f, op);
    new_state(f, 0);
    return;
  case MO_FILL:
    if (!op.value) {
      return;
    }
    write(f, op);
    new_state(f, 0);
    return;
  case MO_SECOND: /* It has no operands, but each call gives another one. */
    write(f, op);
    return;
  case MO_ATOMIC:
  case MO_FENCE:
  case MO_CALL:
  case MO_CALL_VALUE:
  case MO_VA_START:
  case MO_PAUSE:
  case MO_SAVED_REGISTERS:
    write(f, op);
    new_state(f, 0);
    if (returns_twice(&f->facts, &op)) {
      f->facts.block_start = f->count;
    }
    return;
  default:
    write_once(f, op);
    return;
  }
}

/* ---------- results that nobody uses ---------- */

static int has_effect(const MachineOp *op) {
  switch (op->op) {
  case MO_STORE:
  case MO_MOVE:
  case MO_FILL:
  case MO_ATOMIC:
  case MO_FENCE:
  case MO_PAUSE:
  case MO_JUMP:
  case MO_BRANCH:
  case MO_SWITCH:
  case MO_CALL:
  case MO_CALL_VALUE:
  case MO_RETURN:
  case MO_UNREACHABLE:
  case MO_TRAP:
  case MO_VA_START:
  case MO_SWITCH_STACK:
  case MO_SAVED_REGISTERS:
  case MO_ALLOCATE:
    return 1;
  case MO_LOAD:
    return op->is_volatile;
  default:
    return 0;
  }
}

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

static void forget_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]--;
}

static void remove_unused(Fold *f) {
  uint32_t *reads = NEW(f->m, uint32_t, f->f->register_count + (size_t)1);
  for (uint32_t i = 0; i < f->count; i++) {
    machine_reads(f->f, f->facts.out + i, count_read, reads);
  }
  for (int again = 1; again;) {
    again = 0;
    for (uint32_t i = f->count; i-- > 0;) {
      MachineOp *op = f->facts.out + i;
      if (op->op != MO_NOTHING && !has_effect(op) && !reads[op->to] &&
          (op->op != MO_OVERFLOW || !reads[op->c])) {
        /* An operand that was calculated later is a reason to look again. */
        machine_reads(f->f, op, forget_read, reads);
        op->op = MO_NOTHING;
        again |= f->facts.flow.count > 1;
      }
    }
  }
}

static void count_write(Fold *f, uint32_t reg) {
  if (reg != MACHINE_NONE) {
    f->facts.writes[reg]++;
  }
}

static int writes_memory(const MachineOp *op) {
  switch (op->op) {
  case MO_STORE:
  case MO_MOVE:
  case MO_FILL:
  case MO_ATOMIC:
  case MO_FENCE:
  case MO_PAUSE:
  case MO_CALL:
  case MO_CALL_VALUE:
  case MO_VA_START:
  case MO_SAVED_REGISTERS:
    return 1;
  default:
    return 0;
  }
}

/* Whether nothing writes to memory in the loop that goes back from FROM to HEAD. */
static int is_quiet_loop(const Fold *f, uint32_t head, uint32_t from,
                         const char *writes, uint32_t *seen, uint32_t *list) {
  const MachineFlow *flow = &f->facts.flow;
  if (!machine_dominates(flow, head, from)) {
    return 0;
  }
  uint32_t count = 0;
  list[count++] = from;
  seen[from] = head + 1;
  while (count) {
    uint32_t k = list[--count];
    if (writes[k]) {
      return 0;
    }
    const MachineBlock *b = flow->blocks + k;
    for (uint32_t e = 0; k != head && e < b->before_count; e++) {
      uint32_t before = flow->edges[b->before + e];
      if (seen[before] != head + 1 && flow->blocks[before].order) {
        seen[before] = head + 1;
        list[count++] = before;
      }
    }
  }
  return 1;
}

typedef struct {
  char *writes; /* whether each block writes to memory */
  uint32_t *seen, *list;
} Loops;

/* The state of memory before block K, whose turn it is. */
static void enter_block(Fold *f, uint32_t k, const Loops *loops) {
  const MachineFlow *flow = &f->facts.flow;
  const MachineBlock *b = flow->blocks + k;
  uint32_t state = 0;
  for (uint32_t e = 0; e < b->before_count; e++) {
    uint32_t before = flow->edges[b->before + e];
    if (!flow->blocks[before].order) {
      continue;
    }
    uint32_t after = f->state_after[before];
    if (!after &&
        is_quiet_loop(f, k, before, loops->writes, loops->seen, loops->list)) {
      continue;
    }
    if (!after || (state && after != state)) {
      state = 0;
      break;
    }
    state = after;
  }
  if (state) {
    f->state = state;
  } else {
    new_state(f, 0);
  }
}

/* The next block of those that only block K goes to, or V_NONE. In a loop with its test
 * at the end this is the body. */
static uint32_t next_of(const MachineFlow *flow, uint32_t k, const char *done) {
  const MachineBlock *b = flow->blocks + k;
  uint32_t found = V_NONE;
  for (uint32_t e = 0; e < b->next_count; e++) {
    uint32_t to = flow->edges[b->next + e], ways = 0;
    if (done[to] || to >= found) {
      continue;
    }
    for (uint32_t n = 0; n < flow->blocks[to].before_count; n++) {
      ways += flow->blocks[flow->edges[flow->blocks[to].before + n]].order != 0;
    }
    if (ways == 1) {
      found = to;
    }
  }
  return found;
}

/* Puts the operations that are left back in the order of the blocks in the text. */
static void put_back(Fold *f, const uint32_t *starts, const uint32_t *ends) {
  MachineFunction *function = f->f;
  const MachineFlow *flow = &f->facts.flow;
  uint32_t *places = NEW(f->m, uint32_t, flow->count + (size_t)1), kept = 0;
  if (f->count > function->capacity) {
    function->capacity = f->count;
    function->code = realloc(function->code, f->count * sizeof *function->code);
    if (!function->code) {
      zx_error("out of memory");
    }
  }
  for (uint32_t k = 0; k < flow->count; k++) {
    places[k] = kept;
    for (uint32_t i = starts[k]; i < ends[k]; i++) {
      if (f->facts.out[i].op != MO_NOTHING) {
        function->code[kept++] = f->facts.out[i];
      }
    }
  }
  function->count = kept;
  for (size_t k = 0; k < function->label_count; k++) {
    uint32_t block = flow->label_block[k];
    function->labels[k] = block == V_NONE ? MACHINE_NONE : places[block];
  }
}

void machine_fold(MachineMemory *m, const MachineUnit *u, MachineFunction *function) {
  MachineMemory mark = *m;
  Fold f = {.m = m, .u = u, .f = function, .facts = {.function = function}};
  machine_flow(m, function, &f.facts.flow);
  f.capacity = (uint32_t)function->count + 16;
  f.facts.out = RAW(m, MachineOp, f.capacity);
  f.state_of = RAW(m, uint32_t, f.capacity);
  more_registers(&f, function->register_count);
  for (uint32_t k = 0; k < function->parameter_count; k++) {
    f.facts.writes[k] = 1;
  }
  for (size_t i = 0; i < function->count; i++) {
    count_write(&f, function->code[i].to);
    if (function->code[i].op == MO_OVERFLOW) {
      count_write(&f, function->code[i].c);
    }
  }
  uint32_t size = 64;
  while (size < 2 * function->count) {
    size *= 2;
  }
  f.table = NEW(m, uint32_t, size);
  f.mask = size - WAYS; /* the first of a group */
  size_t blocks = f.facts.flow.count + (size_t)1;
  uint32_t *starts = NEW(m, uint32_t, blocks), *ends = NEW(m, uint32_t, blocks);
  uint32_t *sorted = NEW(m, uint32_t, blocks);
  char *done = NEW(m, char, blocks);
  Loops loops = {.writes = NEW(m, char, blocks),
                 .seen = NEW(m, uint32_t, blocks),
                 .list = NEW(m, uint32_t, blocks)};
  for (uint32_t k = 0; k < f.facts.flow.count; k++) {
    const MachineBlock *b = f.facts.flow.blocks + k;
    for (uint32_t i = b->first; i < b->end && !loops.writes[k]; i++) {
      loops.writes[k] = (char)writes_memory(function->code + i);
    }
  }
  f.state_after = NEW(m, uint32_t, blocks);
  new_state(&f, 0); /* 0 stands for none. */
  const MachineFlow *flow = &f.facts.flow;
  uint32_t reached = 0;
  for (uint32_t k = 0; k < flow->count; k++) {
    const MachineBlock *b = flow->blocks + k;
    if (!b->order) {
      continue;
    }
    sorted[b->order - 1] = k;
    reached++;
    if (!machine_ends(function, function->code + b->end - 1) && k + 1 < flow->count &&
        !flow->blocks[k + 1].order) {
      zx_error("a block that nothing reaches follows one that ends open");
    }
  }
  /* Every block comes after those that dominate it. One that has a single way in comes
   * right after the block before it if possible, and all that is known there still is.
   */
  for (uint32_t n = 0; n < reached; n++) {
    if (done[sorted[n]]) {
      continue;
    }
    f.facts.block_start = f.count;
    for (uint32_t k = sorted[n]; k != V_NONE; k = next_of(flow, k, done)) {
      done[k] = 1;
      starts[k] = f.first = f.count;
      f.facts.block = k;
      enter_block(&f, k, &loops);
      for (uint32_t i = flow->blocks[k].first; i < flow->blocks[k].end; i++) {
        fold_operation(&f, function->code[i]);
      }
      f.state_after[k] = f.state;
      ends[k] = f.count;
    }
  }
  remove_unused(&f);
  put_back(&f, starts, ends);
  machine_back(m, mark);
}
