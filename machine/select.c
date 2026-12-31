/* Chooses the steps for the operations of a function: with the addresses, constants and
 * comparisons that one instruction can take. Calls follow the System V ABI for x86-64,
 * version 1.0, section 3.2. */
#include "../gpu/shaders/machine_layout.glsl"
#include "facts.h"

typedef struct {
  MachineWork *w;
  MachineFunction *f;
  MachineFacts facts;
  uint32_t *reads;      /* how many operations read each register */
  uint32_t skip;        /* following blocks already selected as one expression */
  uint32_t stored;      /* one more than the last operation that wrote memory */
  unsigned char *dirty; /* An i32 in a register may have something in the upper half. */
  uint32_t line;
  uint32_t hidden;    /* where the caller wants a struct, if it says so */
  uint32_t save_area; /* the stack object with the registers of a variadic function */
  uint32_t named_integers, named_floats, named_bytes;
  uint32_t library[2]; /* memcpy, memset */
  /* The float that block CLAMP_JOIN gets in CLAMPED lies between 0 and CLAMP_BOUND, and
   * was CLAMP_OF before. */
  uint32_t clamped, clamp_of, clamp_join;
  double clamp_bound;
  uint32_t second; /* the second half of the struct that the last call gave */
} Select;

enum { RAX = 0, RDX = 2, RSI = 6, RDI = 7, R11 = 11 };

static const unsigned char integer_registers[6] = {RDI, RSI, RDX, 1, 8, 9};

/* ---------- lists ---------- */

static MachineStep *step(Select *s, unsigned kind, unsigned type, uint32_t to) {
  MachineWork *w = s->w;
  w->steps = machine_longer(w->memory, w->steps, w->step_count, &w->step_capacity,
                            sizeof *w->steps);
  MachineStep *made = w->steps + w->step_count++;
  *made = (MachineStep){.kind = (unsigned char)kind,
                        .type = (unsigned char)type,
                        .result = (unsigned char)type,
                        .to = to,
                        .to2 = V_NONE,
                        .x = V_NONE,
                        .y = V_NONE,
                        .base = V_NONE,
                        .index = V_NONE,
                        .line = s->line};
  return made;
}

static uint32_t begin_group(Select *s) {
  MachineWork *w = s->w;
  w->groups = machine_longer(w->memory, w->groups, w->group_count, &w->group_capacity,
                             sizeof *w->groups);
  w->groups[w->group_count] = (MachineMoves){(uint32_t)w->move_count, 0};
  return (uint32_t)w->group_count++;
}

/* Adds to the newest group. */
static MachineMove *move(Select *s, uint32_t value, uint32_t fixed, unsigned type) {
  MachineWork *w = s->w;
  w->moves = machine_longer(w->memory, w->moves, w->move_count, &w->move_capacity,
                            sizeof *w->moves);
  MachineMove *made = w->moves + w->move_count++;
  *made = (MachineMove){.value = value, .fixed = fixed, .type = (unsigned char)type};
  w->groups[w->group_count - 1].count++;
  return made;
}

static uint32_t temporary(Select *s, unsigned type) {
  return machine_register(s->f, type);
}

static uint32_t new_label(Select *s) {
  return s->w->label_count++;
}

/* ---------- operands ---------- */

/* The number in R if an instruction can take it, extended with its sign. */
static int is_short(const Select *s, uint32_t r, int64_t *value) {
  return is_number(&s->facts, r, value) && *value == (int32_t)*value;
}

/* R as operand Y of a step: a number if that fits. */
static void set_y(const Select *s, MachineStep *made, uint32_t r) {
  int64_t value;
  if (is_short(s, r, &value)) {
    made->y = V_NUMBER;
    made->value = value;
  } else {
    made->y = r;
  }
}

typedef struct {
  uint32_t base, index, symbol;
  unsigned scale;
  int absolute;
  int64_t offset;
} Address;

static int fits(int64_t value) {
  return value == (int32_t)value;
}

/* Whether A can have this offset. An address as a number has to stay below 2 GiB. */
static int reaches(const Address *a, int64_t offset) {
  enum { FAR = 1 << 24 };

  return a->absolute ? offset > -FAR && offset < FAR : fits(offset);
}

/* Takes a symbol out of the sum of LEFT and RIGHT as a number, if the program stays
 * where the linker puts it. The rest becomes the base. */
static int take_symbol(const Select *s, Address *a, uint32_t left, uint32_t right) {
  if (!s->w->fixed || a->absolute) {
    return 0;
  }
  for (int k = 0; k < 2; k++) {
    uint32_t from = k ? left : right;
    uint32_t d = from == V_NONE ? V_NONE : definition(&s->facts, from);
    const MachineOp *op = d == V_NONE ? NULL : s->facts.out + d;
    if (op && op->op == MO_SYMBOL && machine_is_direct(s->w->unit, op->a)) {
      Address made = *a;
      made.absolute = 1;
      made.symbol = op->a;
      made.base = k ? right : left;
      made.offset += op->value;
      if (reaches(&made, made.offset)) {
        *a = made;
        return 1;
      }
    }
  }
  return 0;
}

/* Takes numbers and shifts out of the index. */
static void shorten_index(const Select *s, Address *a) {
  for (int n = 0; n < 4; n++) {
    uint32_t d = definition(&s->facts, a->index);
    int64_t value;
    if (d == V_NONE) {
      return;
    }
    const MachineOp *op = s->facts.out + d;
    if (op->op == MO_CONVERT && op->kind == MV_ZERO && !s->dirty[op->a] &&
        unchanged(&s->facts, op->a, d)) {
      a->index = op->a;
      return;
    }
    if ((op->op != MO_SHL && op->op != MO_ADD) ||
        !was_number(&s->facts, op->b, d, &value) || !unchanged(&s->facts, op->a, d)) {
      return;
    }
    if (op->op == MO_SHL) {
      if ((value & 63) + a->scale > 3) {
        return;
      }
      a->scale += (unsigned)value & 63;
    } else {
      if (!fits(value) || !reaches(a, a->offset + value * (1 << a->scale))) {
        return;
      }
      a->offset += value * (1 << a->scale);
    }
    a->index = op->a;
  }
}

static int is_scaled(const Select *s, uint32_t r) {
  uint32_t d = definition(&s->facts, r);
  int64_t value;
  return d != V_NONE && s->facts.out[d].op == MO_SHL &&
         was_number(&s->facts, s->facts.out[d].b, d, &value) && (value & 63) <= 3;
}

static int is_object(const Select *s, uint32_t r) {
  uint32_t d = definition(&s->facts, r);
  return d != V_NONE && s->facts.out[d].op == MO_STACK;
}

/* The address in R plus OFFSET, with as much of how R was calculated as fits. */
static Address address_of(const Select *s, uint32_t r, int64_t offset) {
  Address a = {.base = r, .index = V_NONE, .offset = offset};
  for (int n = 0; n < 8; n++) {
    uint32_t d = definition(&s->facts, a.base);
    int64_t value;
    if (d == V_NONE) {
      break;
    }
    const MachineOp *op = s->facts.out + d;
    if (op->op == MO_STACK && !a.absolute && fits(a.offset + op->value)) {
      a.base = V_STACK;
      a.symbol = op->a;
      a.offset += op->value;
      break;
    }
    if (op->op == MO_SYMBOL && a.index != V_NONE &&
        take_symbol(s, &a, V_NONE, a.base)) {
      break;
    }
    if (op->op == MO_SYMBOL && a.index == V_NONE && !a.absolute &&
        machine_is_direct(s->w->unit, op->a) && fits(a.offset + op->value)) {
      a.base = V_SYMBOL;
      a.symbol = op->a;
      a.offset += op->value;
      break;
    }
    if (op->op != MO_ADD || op->type != MT_I64 || !unchanged(&s->facts, op->a, d)) {
      break;
    }
    if (was_number(&s->facts, op->b, d, &value)) {
      if (!fits(value) || !reaches(&a, a.offset + value)) {
        break;
      }
      a.base = op->a;
      a.offset += value;
      continue;
    }
    if (unchanged(&s->facts, op->b, d) && take_symbol(s, &a, op->a, op->b)) {
      continue;
    }
    if (a.index != V_NONE || !unchanged(&s->facts, op->b, d)) {
      break;
    }
    int swap = is_object(s, op->b) || (is_scaled(s, op->a) && !is_object(s, op->a));
    a.base = swap ? op->b : op->a;
    a.index = swap ? op->a : op->b;
    shorten_index(s, &a);
  }
  if (a.absolute && a.index == V_NONE) {
    a.index = a.base;
    a.base = V_NONE;
    shorten_index(s, &a);
    if (!a.scale && s->f->types[a.index] == MT_I64) {
      a.base = a.index;
      a.index = V_NONE;
    }
  }
  return a;
}

static void set_address(MachineStep *made, Address a) {
  made->base = a.base;
  made->index = a.index;
  made->symbol = a.symbol;
  made->scale = (unsigned char)a.scale;
  made->absolute = (unsigned char)a.absolute;
  made->offset = (int32_t)a.offset;
}

/* An address without an index, for steps that copy. */
static Address flat_address(const Select *s, uint32_t r) {
  Address a = address_of(s, r, 0);
  if (a.index != V_NONE || a.base == V_SYMBOL || a.absolute) {
    a = (Address){.base = r, .index = V_NONE};
  }
  return a;
}

/* The load that R comes from, if the step can read memory in its place: nobody else
 * reads R, and nothing has written memory since. */
static const MachineOp *loaded(const Select *s, uint32_t r, unsigned kind) {
  uint32_t d = definition(&s->facts, r);
  if (d == V_NONE || d < s->facts.block_start || d < s->stored || s->reads[r] != 1) {
    return NULL;
  }
  const MachineOp *op = s->facts.out + d;
  return op->op == MO_LOAD && op->kind == kind && !op->is_volatile &&
                 unchanged(&s->facts, op->a, d)
             ? op
             : NULL;
}

static unsigned load_kind(unsigned type) {
  return type == MT_I32   ? ML_I32
         : type == MT_I64 ? ML_I64
         : type == MT_F32 ? ML_F32
                          : ML_F64;
}

static unsigned char store_kind(unsigned type) {
  return type == MT_I32   ? MS_I32
         : type == MT_I64 ? MS_I64
         : type == MT_F32 ? MS_F32
         : type == MT_F64 ? MS_F64
                          : MS_V128;
}

/* Whether a step can read the float in R from memory: one that is loaded only for it,
 * or a number. Zero stays in a register, where it takes one short step. */
static int float_memory(const Select *s, uint32_t r, unsigned type, Address *a) {
  const MachineOp *load = loaded(s, r, load_kind(type));
  if (load) {
    *a = address_of(s, load->a, load->value);
    return 1;
  }
  uint32_t d = definition(&s->facts, r);
  const MachineOp *op = d == V_NONE ? NULL : s->facts.out + d;
  if (!op || op->op != MO_CONST || !op->value) {
    return 0;
  }
  *a = (Address){.base = V_SYMBOL,
                 .index = V_NONE,
                 .symbol = machine_number_symbol(s->w->unit, type == MT_F32 ? 4 : 8,
                                                 (uint64_t)op->value)};
  return 1;
}

/* R as operand Y: a number, memory or a register. */
static void set_y_or_memory(const Select *s, MachineStep *made, uint32_t r) {
  const MachineOp *load = loaded(s, r, load_kind(made->type));
  if (load) {
    made->y = V_MEMORY;
    set_address(made, address_of(s, load->a, load->value));
  } else {
    set_y(s, made, r);
  }
}

/* ---------- conditions ---------- */

typedef struct {
  unsigned type, which, flags;
  uint32_t x, y;
  int64_t value;
  int swapped;     /* The condition holds when the comparison does not. */
  Address memory;  /* of the operand that is V_MEMORY */
  uint32_t number; /* the register that also has a float which Y reads from there */
} Condition;

/* Lets C compare its number with the first byte in memory, if X is only loaded for that
 * and the other bytes make no difference. */
static void compare_byte(const Select *s, Condition *c) {
  const MachineOp *load = NULL;
  if (c->flags & FLAG_TEST) {
    for (unsigned kind = ML_U8; !load && kind <= ML_I64; kind++) {
      load = c->value > 0 && c->value < 256 ? loaded(s, c->x, kind) : NULL;
    }
  } else if (c->value >= 0 && c->value < 256 && (load = loaded(s, c->x, ML_U8))) {
    /* Both are positive, but the byte with the highest bit is not. */
    c->which += c->which >= MC_LT && c->which <= MC_GE ? MC_ULT - MC_LT : 0;
  } else if (c->value >= -128 && c->value < 128 && c->which <= MC_GE) {
    load = loaded(s, c->x, ML_S8);
  }
  if (load) {
    c->flags |= FLAG_BYTE;
    c->x = V_MEMORY;
    c->memory = address_of(s, load->a, load->value);
  }
}

/* The comparison of A and the number VALUE as one step can make it. */
static Condition compare_number(const Select *s, unsigned type, unsigned which,
                                uint32_t a, int64_t value) {
  Condition c = {.type = type,
                 .which = which,
                 .x = a,
                 .y = V_NUMBER,
                 .value = value,
                 .number = V_NONE};
  uint32_t d = definition(&s->facts, a);
  const MachineOp *op = d == V_NONE ? NULL : s->facts.out + d;
  if (!value && (which == MC_EQ || which == MC_NE) && op && op->op == MO_AND &&
      op->type == type && unchanged(&s->facts, op->a, d) &&
      unchanged(&s->facts, op->b, d)) {
    c.flags = FLAG_TEST;
    c.x = op->a;
    c.y = op->b;
    if (is_short(s, op->b, &value)) {
      c.y = V_NUMBER;
      c.value = value;
      if (s->reads[a] == 1) {
        compare_byte(s, &c);
      }
    }
    return c;
  }
  compare_byte(s, &c);
  const MachineOp *load = c.x == V_MEMORY ? NULL : loaded(s, a, load_kind(type));
  if (load) {
    c.x = V_MEMORY;
    c.memory = address_of(s, load->a, load->value);
  }
  return c;
}

static double number_of(unsigned type, int64_t bits) {
  if (type == MT_F32) {
    uint32_t low = (uint32_t)bits;
    float value;
    memcpy(&value, &low, sizeof value);
    return value;
  }
  double value;
  memcpy(&value, &bits, sizeof value);
  return value;
}

/* What gives the same as *R when A WHICH B is asked, without the wait for its limits.
 * A number within them is above or below the float before and after. */
static void before_clamp(const Select *s, unsigned type, unsigned which, uint32_t *a,
                         uint32_t *b) {
  const MachineFacts *facts = &s->facts;
  if (s->clamp_join != facts->block || s->clamped == V_NONE) {
    return;
  }
  int swapped = original(facts, *b) == s->clamped;
  uint32_t *r = swapped ? b : a;
  int64_t bits;
  uint32_t written = facts->def[s->clamped], of = facts->def[s->clamp_of];
  if ((!swapped && original(facts, *a) != s->clamped) ||
      !is_number(facts, swapped ? *a : *b, &bits) ||
      (written != V_NONE && written >= facts->block_start) ||
      (of != V_NONE && of >= facts->block_start)) {
    return;
  }
  double number = number_of(type, bits);
  /* The clamped float is above the number, or it is not. */
  int above =
      swapped ? which == MC_LT || which == MC_GE : which == MC_GT || which == MC_LE;
  int orders = which >= MC_LT && which <= MC_GE;
  if (orders && number < s->clamp_bound && (above ? number >= 0 : number > 0)) {
    *r = s->clamp_of;
  }
}

/* The comparison of A and B as one step can make it. */
static Condition compare(const Select *s, unsigned type, unsigned which, uint32_t a,
                         uint32_t b) {
  Condition c = {.type = type, .which = which, .x = a, .y = b, .number = V_NONE};
  int64_t value;
  if (type < MT_F32 && is_short(s, b, &value)) {
    return compare_number(s, type, which, a, value);
  }
  if (type >= MT_F32) {
    before_clamp(s, type, which, &a, &b);
    c.x = a;
    c.y = b;
    /* The rules compare less in reverse, so that Y has to be a register. */
    if (which != MC_LT && which != MC_LE && float_memory(s, b, type, &c.memory)) {
      c.number = loaded(s, b, load_kind(type)) ? V_NONE : b;
      c.y = V_MEMORY;
    }
    return c;
  }
  const MachineOp *load = loaded(s, a, load_kind(type));
  if (load) {
    c.x = V_MEMORY;
  } else if ((load = loaded(s, b, load_kind(type)))) {
    c.y = V_MEMORY;
  }
  if (load) {
    c.memory = address_of(s, load->a, load->value);
  }
  return c;
}

/* Whether R is not 0. */
static Condition condition_of(const Select *s, uint32_t r) {
  uint32_t d = definition(&s->facts, r);
  if (d != V_NONE && s->facts.out[d].op == MO_COMPARE &&
      unchanged(&s->facts, s->facts.out[d].a, d) &&
      unchanged(&s->facts, s->facts.out[d].b, d)) {
    const MachineOp *op = s->facts.out + d;
    int64_t value;
    if (op->type >= MT_F32 || op->kind != MC_EQ ||
        !is_number(&s->facts, op->b, &value) || value) {
      return compare(s, op->type, op->kind, op->a, op->b);
    }
    /* Not the comparison of floats before it */
    uint32_t e = definition(&s->facts, op->a);
    if (e == V_NONE || s->facts.out[e].op != MO_COMPARE ||
        !unchanged(&s->facts, s->facts.out[e].a, e) ||
        !unchanged(&s->facts, s->facts.out[e].b, e)) {
      return compare(s, op->type, op->kind, op->a, op->b);
    }
    op = s->facts.out + e;
    Condition c = compare(s, op->type, op->kind, op->a, op->b);
    c.swapped = 1;
    return c;
  }
  return compare_number(s, s->f->types[r], MC_NE, r, 0);
}

static void set_condition(MachineStep *made, Condition c) {
  made->type = (unsigned char)c.type;
  made->detail = (unsigned char)c.which;
  made->flags = (unsigned char)c.flags;
  made->x = c.x;
  made->y = c.y;
  made->value = c.value;
  if (c.x == V_MEMORY || c.y == V_MEMORY) {
    set_address(made, c.memory);
  }
}

static void branch(Select *s, Condition c, uint32_t yes, uint32_t no) {
  MachineStep *made = step(s, K_BRANCH, c.type, V_NONE);
  set_condition(made, c);
  made->target = c.swapped ? no : yes;
  made->other = c.swapped ? yes : no;
}

/* ---------- structs and calls ---------- */

static uint32_t rounded(uint32_t bytes, uint32_t to) {
  return (bytes + to - 1) & ~(to - 1);
}

static MachineStep *access_piece(Select *s, unsigned kind, unsigned detail,
                                 unsigned type, Address a, uint32_t done) {
  MachineStep *made = step(s, kind, type, V_NONE);
  a.offset += done;
  set_address(made, a);
  made->detail = (unsigned char)detail;
  return made;
}

static void constant_shift(Select *s, uint32_t to, uint32_t x, unsigned field,
                           unsigned count) {
  MachineStep *made = step(s, K_SHIFT, MT_I64, to);
  made->detail = (unsigned char)field;
  made->x = x;
  made->y = V_NUMBER;
  made->value = count;
}

/* The next SIZE bytes, 1 to 8, of a struct in a register. */
static uint32_t load_half(Select *s, Address a, uint32_t done, uint32_t size,
                          unsigned class) {
  if (class == MP_FLOAT) {
    unsigned type = size <= 4 ? MT_F32 : MT_F64;
    uint32_t to = temporary(s, type);
    access_piece(s, K_LOAD, size <= 4 ? ML_F32 : ML_F64, type, a, done)->to = to;
    return to;
  }
  uint32_t whole = V_NONE, read = 0;
  while (read < size) {
    uint32_t bytes = size - read >= 8   ? 8
                     : size - read >= 4 ? 4
                     : size - read >= 2 ? 2
                                        : 1;
    uint32_t part = temporary(s, MT_I64);
    access_piece(s, K_LOAD,
                 bytes == 8   ? ML_I64
                 : bytes == 4 ? ML_I32
                 : bytes == 2 ? ML_U16
                              : ML_U8,
                 MT_I64, a, done + read)
        ->to = part;
    if (read) {
      uint32_t higher = temporary(s, MT_I64), sum = temporary(s, MT_I64);
      constant_shift(s, higher, part, 4, 8 * read);
      MachineStep *made = step(s, K_ALU, MT_I64, sum);
      made->detail = A_OR;
      made->x = whole;
      made->y = higher;
      part = sum;
    }
    whole = part;
    read += bytes;
  }
  return whole;
}

static void store_half(Select *s, Address a, uint32_t done, uint32_t size,
                       unsigned class, uint32_t value) {
  if (class == MP_FLOAT) {
    unsigned type = size <= 4 ? MT_F32 : MT_F64;
    access_piece(s, K_STORE, size <= 4 ? MS_F32 : MS_F64, type, a, done)->x = value;
    return;
  }
  uint32_t written = 0;
  while (written < size) {
    uint32_t rest = size - written, bytes = rest >= 8   ? 8
                                            : rest >= 4 ? 4
                                            : rest >= 2 ? 2
                                                        : 1;
    if (written) {
      uint32_t shifted = temporary(s, MT_I64);
      constant_shift(s, shifted, value, 5, 8 * written);
      access_piece(s, K_STORE,
                   bytes == 4   ? MS_I32
                   : bytes == 2 ? MS_I16
                                : MS_I8,
                   MT_I32, a, done + written)
          ->x = shifted;
    } else {
      access_piece(s, K_STORE,
                   bytes == 8   ? MS_I64
                   : bytes == 4 ? MS_I32
                   : bytes == 2 ? MS_I16
                                : MS_I8,
                   bytes == 8 ? MT_I64 : MT_I32, a, done)
          ->x = value;
    }
    written += bytes;
  }
}

enum { PIECE = 128, INLINE_BYTES = 256 };

/* Copies SIZE bytes, in steps that the rules can list. */
static void copy(Select *s, Address to, Address from, uint32_t size) {
  for (uint32_t done = 0; done < size; done += PIECE) {
    MachineStep *made = step(s, K_COPY, MT_I64, V_NONE);
    set_address(made, to);
    made->offset += (int32_t)done;
    made->x = from.base;
    made->other = from.symbol;
    made->from = (int32_t)(from.offset + done);
    made->value = size - done < PIECE ? size - done : PIECE;
  }
}

typedef struct {
  uint32_t integers, floats, bytes; /* what is used of each */
} Places;

/* Whether a struct goes through registers: then all of it does. */
static int takes_registers(const Places *p, const MachineValue *v) {
  uint32_t integers = 0, floats = 0;
  if (v->halves[0] == MP_MEMORY) {
    return 0;
  }
  for (int k = 0; k < 2; k++) {
    integers += v->halves[k] == MP_INTEGER;
    floats += v->halves[k] == MP_FLOAT;
  }
  return p->integers + integers <= 6 && p->floats + floats <= 8;
}

static uint32_t half_size(const MachineValue *v, int k) {
  return k ? v->size - 8 : v->size < 8 ? v->size : 8;
}

/* The place on the stack for the next SIZE bytes. */
static uint32_t stack_place(Places *p, uint32_t size, uint32_t alignment) {
  if (alignment > 8) {
    p->bytes = rounded(p->bytes, 16);
  }
  uint32_t at = p->bytes;
  p->bytes += rounded(size, 8);
  return at;
}

static void result_of_call(Select *s, const MachineOp *op, const MachineCall *call) {
  const MachineValue *v = &call->result;
  if (v->type) {
    if (op->to == MACHINE_NONE) {
      return;
    }
    if (v->narrow && v->type == MT_I32) {
      unsigned kind = v->narrow & 0x7f;
      int is_signed = kind == ML_S8 || kind == ML_S16;
      MachineStep *made = step(s, is_signed ? K_CONVERT : K_ALU, MT_I32, op->to);
      made->detail = is_signed ? (kind == ML_S8 ? MV_S8 : MV_S16) : A_AND;
      made->x = V_FIXED + RAX;
      if (!is_signed) {
        made->y = V_NUMBER;
        made->value = kind == ML_U8 ? 255 : 65535;
      }
      return;
    }
    step(s, K_MOVE, v->type, op->to)->x = V_FIXED + RAX; /* or xmm0 */
    return;
  }
  if (!v->size || v->halves[0] == MP_MEMORY) {
    return;
  }
  uint32_t integers = 0, floats = 0, halves[2] = {V_NONE, V_NONE};
  for (int k = 0; k < 2 && v->halves[k] != MP_NONE; k++) {
    int is_floating = v->halves[k] == MP_FLOAT;
    unsigned type = is_floating ? half_size(v, k) <= 4 ? MT_F32 : MT_F64 : MT_I64;
    uint32_t from = is_floating ? floats++ : integers++ ? RDX : RAX;
    halves[k] = temporary(s, type);
    step(s, K_MOVE, type, halves[k])->x = V_FIXED + from;
  }
  Address a = {.base = v->reg, .index = V_NONE};
  for (int k = 0; k < 2 && v->halves[k] != MP_NONE; k++) {
    store_half(s, a, 8u * (unsigned)k, half_size(v, k), v->halves[k], halves[k]);
  }
}

/* Takes the second half of a struct right after the call at OP, before anything else
 * uses its register. */
static void second_half(Select *s, const MachineOp *op) {
  const MachineOp *end = s->f->code + s->facts.flow.blocks[s->facts.block].end;
  s->second = V_NONE;
  while (++op < end && op->op != MO_CALL && op->op != MO_CALL_VALUE) {
    if (op->op == MO_SECOND) {
      s->second = temporary(s, op->type);
      step(s, K_MOVE, op->type, s->second)->x = V_FIXED + (uint32_t)op->value;
      return;
    }
  }
}

static void call(Select *s, const MachineOp *op) {
  MachineFunction *f = s->f;
  const MachineCall call = f->calls[op->b];
  const MachineValue *values = f->arguments + call.arguments;
  Places p = {0};
  uint32_t(*halves)[2] =
      machine_new(s->w->memory, call.count + (size_t)1, sizeof *halves);
  uint32_t *fixed = NEW(s->w->memory, uint32_t, 2 * (size_t)call.count + 2);
  int hidden =
      !call.result.type && call.result.size && call.result.halves[0] == MP_MEMORY;
  p.integers = (uint32_t)hidden;
  /* First what goes to the stack and the halves of structs, then the registers. */
  for (uint32_t k = 0; k < call.count; k++) {
    const MachineValue *v = values + k;
    halves[k][0] = halves[k][1] = V_NONE;
    if (v->type) {
      int is_floating = v->type >= MT_F32;
      if (is_floating ? p.floats < 8 : p.integers < 6) {
        halves[k][0] = v->reg;
        fixed[2 * k] = is_floating ? p.floats++ : integer_registers[p.integers++];
        continue;
      }
      uint32_t size = v->type == MT_V128 ? 16 : 8, at = stack_place(&p, size, size);
      MachineStep *made = step(s, K_STORE, v->type, V_NONE);
      made->base = V_OUT;
      made->offset = (int32_t)at;
      made->detail = store_kind(v->type);
      if (v->type < MT_F32) {
        set_y(s, made, v->reg);
        made->x = made->y;
        made->y = V_NONE;
      } else {
        made->x = v->reg;
      }
    } else if (takes_registers(&p, v)) {
      Address a = flat_address(s, v->reg);
      for (int n = 0; n < 2 && v->halves[n] != MP_NONE; n++) {
        halves[k][n] = load_half(s, a, 8u * (unsigned)n, half_size(v, n), v->halves[n]);
        fixed[2 * k + (unsigned)n] =
            v->halves[n] == MP_FLOAT ? p.floats++ : integer_registers[p.integers++];
      }
    } else {
      uint32_t at = stack_place(&p, v->size, v->alignment);
      Address to = {.base = V_OUT, .index = V_NONE, .offset = at};
      copy(s, to, flat_address(s, v->reg), v->size);
    }
  }
  if (s->w->out_bytes < p.bytes) {
    s->w->out_bytes = p.bytes;
  }
  uint32_t group = begin_group(s);
  if (hidden) {
    move(s, call.result.reg, RDI, MT_I64);
  }
  for (uint32_t k = 0; k < call.count; k++) {
    for (int n = 0; n < 2; n++) {
      uint32_t r = halves[k][n];
      if (r == V_NONE) {
        continue;
      }
      MachineMove *made = move(s, r, fixed[2 * k + (unsigned)n], f->types[r]);
      int64_t value;
      if (values[k].type && values[k].type < MT_F32 && is_short(s, r, &value)) {
        made->value = V_NUMBER;
        made->number = (int32_t)value;
      }
    }
  }
  if (op->op == MO_CALL_VALUE) {
    move(s, op->a, R11, MT_I64);
  }
  if (call.variadic) {
    move(s, V_NUMBER, RAX, MT_I32)->number = (int32_t)p.floats;
  }
  MachineStep *made =
      step(s, op->op == MO_CALL ? K_CALL_SYMBOL : K_CALL_VALUE, MT_VOID, V_NONE);
  made->symbol = op->op == MO_CALL ? op->a : 0;
  made->x = op->op == MO_CALL ? V_NONE : V_FIXED + R11;
  made->other = group;
  made->flags =
      (unsigned char)((call.twice ? STEP_TWICE : 0) | (call.never ? STEP_NEVER : 0));
  s->w->leaf = 0;
  s->w->twice |= call.twice;
  if (!call.never) {
    result_of_call(s, op, &call);
    second_half(s, op);
  }
}

/* A call of memcpy or memset. */
static void call_library(Select *s, int which, uint32_t to, uint32_t from, int64_t byte,
                         int64_t size) {
  static const char *const names[2] = {"memcpy", "memset"};
  if (s->library[which] == V_NONE) {
    s->library[which] = machine_library(s->w->unit, names[which]);
  }
  uint32_t group = begin_group(s);
  move(s, to, RDI, MT_I64);
  if (which) {
    move(s, V_NUMBER, RSI, MT_I32)->number = (int32_t)byte;
  } else {
    move(s, from, RSI, MT_I64);
  }
  if (!fits(size)) {
    zx_error("a struct is too large");
  }
  move(s, V_NUMBER, RDX, MT_I64)->number = (int32_t)size;
  MachineStep *made = step(s, K_CALL_SYMBOL, MT_VOID, V_NONE);
  made->symbol = s->library[which];
  made->other = group;
  s->w->leaf = 0;
}

static void give_back(Select *s, const MachineOp *op) {
  const MachineValue *v = &s->f->result;
  uint32_t halves[2] = {V_NONE, V_NONE};
  if (op->kind) {
    halves[0] = op->a;
    halves[1] = op->b == MACHINE_NONE ? V_NONE : op->b;
  } else if (!v->type && v->size && op->a != MACHINE_NONE) {
    if (v->halves[0] == MP_MEMORY) {
      Address to = {.base = s->hidden, .index = V_NONE}, from = flat_address(s, op->a);
      if (v->size > INLINE_BYTES) {
        call_library(s, 0, s->hidden, op->a, 0, v->size);
      } else {
        copy(s, to, from, v->size);
      }
    } else {
      Address a = flat_address(s, op->a);
      for (int k = 0; k < 2 && v->halves[k] != MP_NONE; k++) {
        halves[k] = load_half(s, a, 8u * (unsigned)k, half_size(v, k), v->halves[k]);
      }
    }
  }
  uint32_t group = begin_group(s);
  int64_t value;
  if (v->type && op->a != MACHINE_NONE) {
    if (v->type < MT_F32 && is_short(s, op->a, &value)) {
      move(s, V_NUMBER, RAX, v->type)->number = (int32_t)value;
    } else {
      move(s, op->a, RAX, v->type); /* or xmm0 */
    }
  } else if (!v->type && v->size && v->halves[0] == MP_MEMORY) {
    move(s, s->hidden, RAX, MT_I64);
  } else {
    uint32_t integers = 0, floats = 0;
    for (int k = 0; k < 2 && halves[k] != V_NONE; k++) {
      uint32_t to = v->halves[k] == MP_FLOAT ? floats++ : integers++ ? RDX : RAX;
      move(s, halves[k], to, s->f->types[halves[k]]);
    }
  }
  step(s, K_RETURN, MT_VOID, V_NONE)->other = group;
}

/* ---------- the start of a function ---------- */

void machine_parameters(MachineWork *w) {
  MachineFunction *f = w->f;
  uint32_t structs = 0;
  w->parameter_object = NEW(w->memory, uint32_t, f->parameter_count + (size_t)1);
  Places p = {0};
  p.integers = !f->result.type && f->result.size && f->result.halves[0] == MP_MEMORY;
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    const MachineValue *v = f->parameters + k;
    w->parameter_object[k] = V_NONE;
    if (v->type) {
      p.floats += v->type >= MT_F32 && p.floats < 8;
      p.integers += v->type < MT_F32 && p.integers < 6;
    } else if (takes_registers(&p, v)) {
      for (int n = 0; n < 2; n++) {
        p.integers += v->halves[n] == MP_INTEGER;
        p.floats += v->halves[n] == MP_FLOAT;
      }
      w->parameter_object[k] =
          machine_object(f, v->size, v->alignment > 8 ? v->alignment : 8);
      structs++;
    }
  }
  if (!structs) {
    return;
  }
  size_t count = f->count;
  for (uint32_t k = 0; k < structs; k++) {
    machine_op(f, MO_NOTHING, MT_VOID, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE);
  }
  memmove(f->code + structs, f->code, count * sizeof *f->code);
  for (uint32_t k = 0, at = 0; k < f->parameter_count; k++) {
    if (w->parameter_object[k] != V_NONE) {
      f->code[at++] = (MachineOp){.op = MO_STACK,
                                  .type = MT_I64,
                                  .to = k,
                                  .a = w->parameter_object[k],
                                  .b = MACHINE_NONE,
                                  .c = MACHINE_NONE};
    }
  }
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] += structs;
    }
  }
}

static void start(Select *s) {
  MachineFunction *f = s->f;
  Places p = {0};
  int uses_list = 0;
  for (size_t i = 0; i < f->count; i++) {
    uses_list |= f->code[i].op == MO_VA_START;
  }
  if (uses_list) {
    s->save_area = machine_object(f, 176, 16);
    Address a = {.base = V_STACK, .index = V_NONE, .symbol = s->save_area};
    for (uint32_t k = 0; k < 6; k++) {
      access_piece(s, K_STORE, MS_I64, MT_I64, a, 8 * k)->x =
          V_FIXED + integer_registers[k];
    }
    for (uint32_t k = 0; k < 8; k++) {
      access_piece(s, K_STORE, MS_F64, MT_F64, a, 48 + 16 * k)->x = V_FIXED + k;
    }
  }
  uint32_t group = begin_group(s);
  uint32_t(*halves)[2] =
      machine_new(s->w->memory, f->parameter_count + (size_t)1, sizeof *halves);
  if (!f->result.type && f->result.size && f->result.halves[0] == MP_MEMORY) {
    s->hidden = temporary(s, MT_I64);
    move(s, s->hidden, integer_registers[p.integers++], MT_I64);
  }
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    const MachineValue *v = f->parameters + k;
    if (v->type) {
      int is_floating = v->type >= MT_F32;
      if (is_floating ? p.floats < 8 : p.integers < 6) {
        move(s, k, is_floating ? p.floats++ : integer_registers[p.integers++], v->type);
      } else {
        uint32_t size = v->type == MT_V128 ? 16 : 8;
        move(s, k, V_IN, v->type)->offset = (int32_t)stack_place(&p, size, size);
      }
    } else if (s->w->parameter_object[k] != V_NONE) {
      for (int n = 0; n < 2 && v->halves[n] != MP_NONE; n++) {
        int is_floating = v->halves[n] == MP_FLOAT;
        unsigned type = is_floating ? half_size(v, n) <= 4 ? MT_F32 : MT_F64 : MT_I64;
        halves[k][n] = temporary(s, type);
        move(s, halves[k][n],
             is_floating ? p.floats++ : integer_registers[p.integers++], type);
      }
    } else {
      halves[k][0] = stack_place(&p, v->size, v->alignment);
    }
  }
  step(s, S_PARAMETERS, MT_VOID, V_NONE)->other = group;
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    const MachineValue *v = f->parameters + k;
    if (v->type) {
      continue;
    }
    if (s->w->parameter_object[k] != V_NONE) {
      Address a = {
          .base = V_STACK, .index = V_NONE, .symbol = s->w->parameter_object[k]};
      for (int n = 0; n < 2 && v->halves[n] != MP_NONE; n++) {
        store_half(s, a, 8u * (unsigned)n, half_size(v, n), v->halves[n], halves[k][n]);
      }
    } else {
      /* The struct is already on the stack. */
      MachineStep *made = step(s, K_ADDRESS, MT_I64, k);
      made->base = V_IN;
      made->offset = (int32_t)halves[k][0];
    }
  }
  s->named_integers = p.integers;
  s->named_floats = p.floats;
  s->named_bytes = p.bytes;
}

/* Fills the four fields of a va_list. */
static void start_list(Select *s, uint32_t list) {
  Address a = address_of(s, list, 0);
  uint32_t numbers[2] = {8 * s->named_integers, 48 + 16 * s->named_floats};
  for (uint32_t k = 0; k < 2; k++) {
    MachineStep *made = access_piece(s, K_STORE, MS_I32, MT_I32, a, 4 * k);
    made->x = V_NUMBER;
    made->value = numbers[k];
  }
  for (uint32_t k = 0; k < 2; k++) {
    uint32_t r = temporary(s, MT_I64);
    MachineStep *made = step(s, K_ADDRESS, MT_I64, r);
    made->base = k ? V_STACK : V_IN;
    made->symbol = s->save_area;
    made->offset = k ? 0 : (int32_t)s->named_bytes;
    access_piece(s, K_STORE, MS_I64, MT_I64, a, 8 + 8 * k)->x = r;
  }
}

/* ---------- switch ---------- */

typedef struct {
  int64_t value;
  uint32_t block;
} Case;

static int by_value(const void *a, const void *b) {
  int64_t x = ((const Case *)a)->value, y = ((const Case *)b)->value;
  return (x > y) - (x < y);
}

static void branch_on(Select *s, unsigned type, unsigned which, uint32_t x,
                      int64_t value, uint32_t yes, uint32_t no) {
  Condition c = {.type = type, .which = which, .x = x, .y = V_NUMBER, .value = value};
  if (!fits(value)) {
    c.y = temporary(s, MT_I64);
    step(s, K_NUMBER, MT_I64, c.y)->value = value;
  }
  branch(s, c, yes, no);
}

static void place(Select *s, uint32_t label) {
  step(s, S_LABEL, MT_VOID, V_NONE)->target = label;
}

/* A byte or a mask may already keep a zero-based switch inside its table.
 * In a dispatch loop several cases jump back to the same test. There a few
 * more default entries let each case go straight to the next instruction. */
static int table_covers(const Select *s, uint32_t x, uint64_t *range) {
  const MachineFacts *facts = &s->facts;
  uint32_t d = definition(facts, original(facts, x));
  if (s->w->level < 2 || d == V_NONE) {
    return 0;
  }
  const MachineOp *op = facts->out + d;
  int64_t limit;
  if (op->op == MO_LOAD && op->kind == ML_U8) {
    limit = UINT8_MAX;
  } else if (op->op != MO_AND || !was_number(facts, op->b, d, &limit) || limit < 0 ||
             limit > UINT8_MAX) {
    return 0;
  }
  if ((uint64_t)limit <= *range) {
    return 1;
  }
  /* The case arms can share a latch, for example the increment of a for
   * loop. Count those arms even if only the latch jumps to the switch. */
  const MachineFlow *flow = &facts->flow;
  const MachineBlock *block = flow->blocks + facts->block;
  unsigned returns = 0;
  for (uint32_t k = 0; k < block->before_count; k++) {
    uint32_t from = flow->edges[block->before + k];
    const MachineBlock *tail = flow->blocks + from;
    if (!tail->order || !machine_dominates(flow, facts->block, from)) {
      continue;
    }
    if (++returns >= 3 || (tail->next_count == 1 && tail->before_count >= 3)) {
      *range = (uint64_t)limit;
      return 1;
    }
  }
  return 0;
}

/* Finds one of up to three places by one bit per value: the processor guesses these
 * jumps better than one through a table. Returns 0 if there are more places or values.
 */
static int choose_bits(Select *s, unsigned type, uint32_t x, const Case *cases,
                       uint32_t count, uint32_t other) {
  enum { MOST_PLACES = 3, BITS = 64 };

  uint32_t places[MOST_PLACES], used = 0;
  uint64_t masks[MOST_PLACES] = {0}, found = 0;
  int64_t low = cases[0].value, high = cases[count - 1].value;
  low = low >= 0 && high < BITS ? 0 : low;
  uint64_t range = (uint64_t)high - (uint64_t)low;
  if (range >= BITS || !fits(low) || low == INT32_MIN) {
    return 0;
  }
  for (uint32_t k = 0; k < count; k++) {
    uint32_t n = 0;
    if (cases[k].block == other) {
      continue;
    }
    while (n < used && places[n] != cases[k].block) {
      n++;
    }
    if (n == MOST_PLACES) {
      return 0;
    }
    places[n] = cases[k].block;
    used += n == used;
    masks[n] |= (uint64_t)1 << (cases[k].value - low);
    found |= masks[n];
  }
  if (!used) {
    step(s, K_JUMP, MT_VOID, V_NONE)->target = other;
    return 1;
  }
  if (low) {
    uint32_t from = temporary(s, type);
    MachineStep *made = step(s, K_ALU, type, from);
    made->detail = A_ADD;
    made->x = x;
    made->y = V_NUMBER;
    made->value = -low;
    x = from;
  }
  uint32_t next = new_label(s);
  branch_on(s, type, MC_UGT, x, (int64_t)range, other, next);
  place(s, next);
  int is_full = found == UINT64_MAX >> (BITS - 1 - range);
  if (used == 1 && is_full) {
    step(s, K_JUMP, MT_VOID, V_NONE)->target = places[0];
    return 1;
  }
  type = range < 32 ? MT_I32 : MT_I64;
  uint32_t one = temporary(s, type), bit = temporary(s, type);
  step(s, K_NUMBER, type, one)->value = 1;
  MachineStep *made = step(s, K_SHIFT, type, bit);
  made->detail = 4;
  made->x = one;
  made->y = x;
  for (uint32_t n = 0; n < used; n++) {
    int is_last = n + 1 == used;
    if (is_last && is_full) {
      step(s, K_JUMP, MT_VOID, V_NONE)->target = places[n];
      break;
    }
    int64_t mask = type == MT_I32 ? (int32_t)masks[n] : (int64_t)masks[n];
    Condition c = {.type = type,
                   .which = MC_NE,
                   .flags = FLAG_TEST,
                   .x = bit,
                   .y = V_NUMBER,
                   .value = mask,
                   .number = V_NONE};
    if (!fits(mask)) {
      c.y = temporary(s, type);
      step(s, K_NUMBER, type, c.y)->value = mask;
    }
    next = is_last ? other : new_label(s);
    branch(s, c, places[n], next);
    if (!is_last) {
      place(s, next);
    }
  }
  return 1;
}

static void choose(Select *s, unsigned type, uint32_t x, const Case *cases,
                   uint32_t count, uint32_t other) {
  if (count <= 4) {
    for (uint32_t k = 0; k < count; k++) {
      uint32_t next = k + 1 < count ? new_label(s) : other;
      branch_on(s, type, MC_EQ, x, cases[k].value, cases[k].block, next);
      if (k + 1 < count) {
        place(s, next);
      }
    }
    if (!count) {
      step(s, K_JUMP, MT_VOID, V_NONE)->target = other;
    }
    return;
  }
  if (s->w->level > 1 && choose_bits(s, type, x, cases, count, other)) {
    return;
  }
  uint64_t range = (uint64_t)cases[count - 1].value - (uint64_t)cases[0].value;
  if (range < 4 * (uint64_t)count + 8) {
    MachineWork *w = s->w;
    uint32_t from = x;
    if (cases[0].value) {
      from = temporary(s, type);
      MachineStep *made = step(s, K_ALU, type, from);
      made->x = x;
      if (fits(cases[0].value) && cases[0].value != INT32_MIN) {
        made->detail = A_ADD;
        made->y = V_NUMBER;
        made->value = -cases[0].value;
      } else {
        uint32_t low = temporary(s, type);
        *made = (MachineStep){.kind = K_NUMBER,
                              .type = (unsigned char)type,
                              .result = (unsigned char)type,
                              .to = low,
                              .to2 = V_NONE,
                              .x = V_NONE,
                              .y = V_NONE,
                              .base = V_NONE,
                              .index = V_NONE,
                              .value = cases[0].value};
        made = step(s, K_ALU, type, from);
        made->detail = A_SUB;
        made->x = x;
        made->y = low;
      }
    }
    if (from != x || !table_covers(s, x, &range)) {
      uint32_t table = new_label(s);
      branch_on(s, type, MC_UGT, from, (int64_t)range, other, table);
      place(s, table);
    }
    MachineStep *made = step(s, K_TABLE, type, V_NONE);
    made->x = from;
    made->flags = from != x || !s->dirty[x] ? STEP_CLEAN : 0;
    made->other = (uint32_t)w->tables_count;
    w->tables = machine_longer(w->memory, w->tables, w->tables_count,
                               &w->tables_capacity, sizeof *w->tables);
    w->tables[w->tables_count++] =
        (MachineMoves){(uint32_t)w->table_count, (uint32_t)range + 1};
    for (uint32_t k = 0, at = 0; k <= range; k++) {
      w->table_labels = machine_longer(w->memory, w->table_labels, w->table_count,
                                       &w->table_capacity, sizeof *w->table_labels);
      int hit = at < count && (uint64_t)cases[at].value - (uint64_t)cases[0].value == k;
      w->table_labels[w->table_count++] = hit ? cases[at].block : other;
      at += (uint32_t)hit;
    }
    return;
  }
  uint32_t half = count / 2, low = new_label(s), high = new_label(s);
  branch_on(s, type, MC_LT, x, cases[half].value, low, high);
  place(s, low);
  choose(s, type, x, cases, half, other);
  place(s, high);
  choose(s, type, x, cases + half, count - half, other);
}

static void select_switch(Select *s, const MachineOp *op) {
  const MachineSwitch *from = s->f->switches + op->b;
  Case *cases = NEW(s->w->memory, Case, from->count + (size_t)1);
  for (uint32_t k = 0; k < from->count; k++) {
    const MachineCase *c = s->f->cases + from->first + k;
    cases[k].value = op->type == MT_I32 ? (int32_t)c->value : c->value;
    cases[k].block = s->facts.flow.label_block[c->label];
  }
  qsort(cases, from->count, sizeof *cases, by_value);
  choose(s, op->type, op->a, cases, from->count,
         s->facts.flow.label_block[from->other]);
}

/* ---------- each operation ---------- */

static unsigned alu_of(unsigned op) {
  return op == MO_ADD   ? A_ADD
         : op == MO_SUB ? A_SUB
         : op == MO_AND ? A_AND
         : op == MO_OR  ? A_OR
         : op == MO_XOR ? A_XOR
                        : A_MUL;
}

static int same_address(Address a, Address b) {
  return a.base == b.base && a.index == b.index && a.scale == b.scale &&
         a.offset == b.offset && a.absolute == b.absolute &&
         ((a.base != V_STACK && a.base != V_SYMBOL && !a.absolute) ||
          a.symbol == b.symbol);
}

/* Memory = memory OP value, as one step. */
static int store_result(Select *s, const MachineOp *op, Address to) {
  if ((op->kind != MS_I32 && op->kind != MS_I64) || op->is_volatile ||
      s->reads[op->b] != 1) {
    return 0;
  }
  uint32_t d = definition(&s->facts, op->b);
  if (d == V_NONE || d < s->facts.block_start) {
    return 0;
  }
  const MachineOp *from = s->facts.out + d;
  if (from->op != MO_ADD && from->op != MO_SUB && from->op != MO_AND &&
      from->op != MO_OR && from->op != MO_XOR) {
    return 0;
  }
  uint32_t left = from->a, right = from->b;
  const MachineOp *load = loaded(s, left, load_kind(op->type));
  if (!load || !same_address(address_of(s, load->a, load->value), to)) {
    left = from->b;
    right = from->a;
    load = from->op == MO_SUB ? NULL : loaded(s, left, load_kind(op->type));
    if (!load || !same_address(address_of(s, load->a, load->value), to)) {
      return 0;
    }
  }
  if (left == right || !unchanged(&s->facts, right, d) ||
      !unchanged(&s->facts, left, d)) {
    return 0;
  }
  MachineStep *made = step(s, K_ALU_STORE, op->type, V_NONE);
  set_address(made, to);
  made->detail = (unsigned char)alu_of(from->op);
  made->x = right;
  int64_t value;
  if (is_short(s, right, &value)) {
    made->x = V_NUMBER;
    made->value = value;
  }
  return 1;
}

static void select_store(Select *s, const MachineOp *op) {
  Address a = address_of(s, op->a, op->value);
  if (store_result(s, op, a)) {
    return;
  }
  MachineStep *made = step(s, K_STORE, op->type, V_NONE);
  set_address(made, a);
  made->detail = op->kind;
  made->x = op->b;
  int64_t value;
  if (op->type < MT_F32 && is_short(s, op->b, &value)) {
    made->x = V_NUMBER;
    made->value = value;
  } else if (op->type < MT_F32 && op->kind <= MS_I16) {
    /* The upper bits do not matter. */
    uint32_t d = definition(&s->facts, op->b);
    const MachineOp *from = d == V_NONE ? NULL : s->facts.out + d;
    if (from &&
        ((from->op == MO_AND && was_number(&s->facts, from->b, d, &value) &&
          value == (op->kind == MS_I8 ? 255 : 65535)) ||
         (from->op == MO_CONVERT && from->type != MT_F32 && from->type != MT_F64 &&
          (from->kind == MV_WRAP || (from->kind == MV_S8 && op->kind == MS_I8) ||
           from->kind == MV_S16))) &&
        unchanged(&s->facts, from->a, d)) {
      made->x = from->a;
    }
  }
}

static void select_symbol(Select *s, const MachineOp *op) {
  const MachineSymbol *symbol = s->w->unit->symbols + op->a;
  if (symbol->is_thread_local) {
    uint32_t to = op->value ? temporary(s, MT_I64) : op->to;
    step(s, K_THREAD, MT_I64, to)->symbol = op->a;
    if (op->value) {
      MachineStep *made = step(s, K_ALU, MT_I64, op->to);
      made->detail = A_ADD;
      made->x = to;
      made->y = V_NUMBER;
      made->value = op->value;
    }
    return;
  }
  if (machine_is_direct(s->w->unit, op->a)) {
    MachineStep *made = step(s, K_ADDRESS, MT_I64, op->to);
    made->base = V_SYMBOL;
    made->symbol = op->a;
    made->offset = (int32_t)op->value;
    return;
  }
  uint32_t to = op->value ? temporary(s, MT_I64) : op->to;
  MachineStep *made = step(s, K_LOAD, MT_I64, to);
  made->detail = ML_I64;
  made->flags = STEP_FAR;
  made->base = V_SYMBOL;
  made->symbol = op->a;
  if (op->value) {
    made = step(s, K_ADDRESS, MT_I64, op->to);
    made->base = to;
    made->offset = (int32_t)op->value;
  }
}

/* MINSS/MAXSS (and their double versions) return their second operand on a
 * tie or an unordered comparison. Keep the false arm there, even for -0. */
static void float_limit(Select *s, unsigned type, int minimum, uint32_t to,
                        uint32_t yes, uint32_t no) {
  MachineStep *p = step(s, K_FLOAT, type, to);
  p->detail = minimum ? 13 : 15; /* 0x5d and 0x5f, relative to 0x50 */
  p->x = yes;
  p->y = no;
}

/* Clears the sign of a float with F_AND, or changes it with F_XOR. */
static void change_sign(Select *s, const MachineOp *op, unsigned how) {
  uint64_t sign = op->type == MT_F32 ? UINT64_C(0x8000000080000000) : UINT64_C(1) << 63;
  uint32_t symbol = machine_number_symbol(s->w->unit, 16, how == F_AND ? ~sign : sign);
  MachineStep *made = step(s, K_FLOAT, op->type, op->to);
  made->detail = (unsigned char)how;
  made->x = op->a;
  made->y = V_MEMORY;
  set_address(made, (Address){.base = V_SYMBOL, .index = V_NONE, .symbol = symbol});
}

static int gives(const Select *s, const MachineOp *op, uint32_t r) {
  int64_t value;
  return (op->op == MO_COPY && op->a == r) ||
         (op->op == MO_CONST && is_number(&s->facts, r, &value) && op->value == value);
}

/* x < 0 ? 0 : x > bound ? bound : x. A nonnegative, ordered bound
 * leaves the lower limit unchanged. Both operations keep x on a tie. */
static int float_clamp(Select *s, const MachineBlock *b, const MachineOp *cmp,
                       const MachineOp *yes, const MachineOp *no) {
  MachineFacts *facts = &s->facts;
  const MachineFlow *flow = &facts->flow;
  uint32_t k = facts->block;
  if (k + 6 >= flow->count || flow->label_block[yes[1].a] != k + 6 ||
      cmp->kind != MC_LT || yes->op != MO_CONST || yes->value != 0 ||
      !gives(s, yes, cmp->b) || b[2].end - b[2].first != 3 ||
      b[3].end - b[3].first != 2 || b[4].end - b[4].first != 1 ||
      b[5].end - b[5].first != 1 || b[3].before_count != 1 || b[4].before_count != 1 ||
      b[5].before_count != 2) {
    return 0;
  }
  const MachineOp *upper = no + 3, *keep = no + 5, *result = no + 6;
  uint64_t infinity = cmp->type == MT_F32 ? 0x7f800000u : UINT64_C(0x7ff0000000000000);
  if (no->op != MO_CONST || no->type != cmp->type || (uint64_t)no->value > infinity ||
      no[1].op != MO_COMPARE || no[1].kind != MC_GT || no[1].a != cmp->a ||
      no[1].b != no->to || no[2].op != MO_BRANCH || no[2].a != no[1].to ||
      flow->label_block[no[2].b] != k + 3 || flow->label_block[no[2].c] != k + 4 ||
      upper->op != MO_CONST || upper->value != no->value || upper->type != cmp->type ||
      upper[1].op != MO_JUMP || flow->label_block[upper[1].a] != k + 5 ||
      keep->op != MO_COPY || keep->a != cmp->a || keep->to != upper->to ||
      result->op != MO_COPY || result->a != upper->to || result->to != yes->to ||
      facts->writes[no->to] != 1 || s->reads[no->to] != 1 ||
      facts->writes[no[1].to] != 1 || s->reads[no[1].to] != 1 ||
      facts->writes[upper->to] != 2 || s->reads[upper->to] != 1) {
    return 0;
  }
  step(s, K_NUMBER, cmp->type, no->to)->value = no->value;
  float_limit(s, cmp->type, 1, upper->to, no->to, cmp->a);
  float_limit(s, cmp->type, 0, yes->to, cmp->b, upper->to);
  if (b[6].before_count == 2 && cmp->a != yes->to) {
    s->clamped = yes->to;
    s->clamp_of = cmp->a;
    s->clamp_join = k + 6;
    s->clamp_bound = number_of(cmp->type, no->value);
  }
  return 1;
}

/* if (r > m) r = m: a comparison with one arm, which writes one of its operands. */
static int float_bound(Select *s, const MachineOp *cmp, const MachineOp *branch_op) {
  const MachineFlow *flow = &s->facts.flow;
  uint32_t k = s->facts.block;
  const MachineBlock *arm = flow->blocks + k + 1;
  uint32_t yes = flow->label_block[branch_op->b], no = flow->label_block[branch_op->c];
  int inverted = no == k + 1;
  if ((inverted ? yes : no) != k + 2 || (!inverted && yes != k + 1) ||
      arm->before_count != 1 || arm->end == arm->first) {
    return 0;
  }
  const MachineOp *op = s->f->code + arm->first;
  uint32_t count = arm->end - arm->first;
  if (count > 2 ||
      (count == 2 && (op[1].op != MO_JUMP || flow->label_block[op[1].a] != k + 2)) ||
      (op->op != MO_COPY && op->op != MO_CONST) || op->type != cmp->type) {
    return 0;
  }
  /* The comparison may read what the register was copied from. */
  uint32_t old = original(&s->facts, op->to);
  int left = old == original(&s->facts, cmp->b) && gives(s, op, cmp->a);
  if (!left && !(old == original(&s->facts, cmp->a) && gives(s, op, cmp->b))) {
    return 0;
  }
  /* LEFT: the arm gives operand a. The result is the smaller one if the arm takes a
   * smaller a, or a b that a is greater than. */
  int minimum = left == (cmp->kind == MC_LT);
  uint32_t other = left ? cmp->a : cmp->b;
  if (inverted) {
    float_limit(s, cmp->type, !minimum, op->to, op->to, other);
  } else {
    float_limit(s, cmp->type, minimum, op->to, other, op->to);
  }
  s->skip = 1;
  return 1;
}

/* A comparison followed by two private arms that assign the same result.
 * The true arm jumps over the false one, which falls through to the join. */
static int float_choice(Select *s, const MachineOp *branch_op) {
  MachineFacts *facts = &s->facts;
  MachineFlow *flow = &facts->flow;
  uint32_t k = facts->block;
  const MachineBlock *b = flow->blocks + k;
  const MachineOp *code = s->f->code;
  if (b->end - b->first < 2 || k + 2 >= flow->count) {
    return 0;
  }
  const MachineOp *cmp = branch_op - 1;
  if (cmp->op != MO_COMPARE || cmp->to != branch_op->a ||
      (cmp->type != MT_F32 && cmp->type != MT_F64) ||
      (cmp->kind != MC_LT && cmp->kind != MC_GT)) {
    return 0;
  }
  if (float_bound(s, cmp, branch_op)) {
    return 1;
  }
  if (k + 3 >= flow->count || flow->label_block[branch_op->b] != k + 1 ||
      flow->label_block[branch_op->c] != k + 2 || b[1].before_count != 1 ||
      b[2].before_count != 1 || b[1].end - b[1].first != 2) {
    return 0;
  }
  const MachineOp *yes = code + b[1].first, *no = code + b[2].first;
  if (yes[1].op != MO_JUMP || yes->type != cmp->type) {
    return 0;
  }
  uint32_t join = flow->label_block[yes[1].a];
  if (join == k + 3 && b[2].end - b[2].first == 1 && no->to == yes->to &&
      no->type == cmp->type) {
    int left = gives(s, yes, cmp->a) && gives(s, no, cmp->b);
    if (!left && !(gives(s, yes, cmp->b) && gives(s, no, cmp->a))) {
      return 0;
    }
    float_limit(s, cmp->type, left == (cmp->kind == MC_LT), yes->to,
                left ? cmp->a : cmp->b, left ? cmp->b : cmp->a);
  } else if (!float_clamp(s, b, cmp, yes, no)) {
    return 0;
  }
  s->skip = join - k - 1;
  return 1;
}

/* A comparison or the low bit is already 0 or 1. In `if (bit) n++` use it
 * as the amount to add, when the arm only updates N and rejoins the other path. */
static int count_if(Select *s, const MachineOp *branch_op) {
  const MachineFacts *facts = &s->facts;
  const MachineFlow *flow = &facts->flow;
  uint32_t k = facts->block, yes = flow->label_block[branch_op->b];
  uint32_t join = flow->label_block[branch_op->c];
  if (yes != k + 1 || yes >= flow->count || yes == join) {
    return 0;
  }
  const MachineBlock *arm = flow->blocks + yes;
  uint32_t count = arm->end - arm->first;
  const MachineOp *one = s->f->code + arm->first;
  if (arm->before_count != 1 || arm->next_count != 1 ||
      flow->edges[arm->next] != join ||
      (count != 3 && (count != 4 || one[3].op != MO_JUMP))) {
    return 0;
  }
  const MachineOp *add = one + 1, *save = one + 2;
  unsigned type = branch_op->type;
  if ((type != MT_I32 && type != MT_I64) || one->op != MO_CONST || add->op != MO_ADD ||
      save->op != MO_COPY || add->type != type || add->b != one->to ||
      save->a != add->to || s->reads[one->to] != 1 || s->reads[add->to] != 1 ||
      original(facts, add->a) != original(facts, save->to)) {
    return 0;
  }
  int64_t amount = machine_number(one), mask;
  uint32_t at = definition(facts, branch_op->a);
  if (at == V_NONE || (amount != 1 && amount != -1)) {
    return 0;
  }
  const MachineOp *test = facts->out + at;
  if (test->op != MO_COMPARE &&
      !(test->op == MO_AND && was_number(facts, test->b, at, &mask) && mask == 1)) {
    return 0;
  }
  MachineStep *made = step(s, K_ALU, type, save->to);
  made->detail = amount == 1 ? A_ADD : A_SUB;
  made->x = add->a;
  made->y = branch_op->a;
  if (join != k + 2) {
    step(s, K_JUMP, MT_VOID, V_NONE)->target = join;
  }
  s->skip = 1;
  return 1;
}

static void select_operation(Select *s, const MachineOp *op) {
  MachineStep *made;
  int64_t value;
  s->line = op->line;
  switch (op->op) {
  case MO_NOTHING:
    break;
  case MO_CONST:
    step(s, K_NUMBER, op->type, op->to)->value = op->value;
    break;
  case MO_COPY:
    step(s, K_MOVE, op->type, op->to)->x = op->a;
    break;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_DIV:
    if (op->type >= MT_F32) {
      made = step(s, K_FLOAT, op->type, op->to);
      made->detail = op->op == MO_ADD   ? F_ADD
                     : op->op == MO_SUB ? F_SUB
                     : op->op == MO_MUL ? F_MUL
                                        : F_DIV;
      made->x = op->a;
      made->y = op->b;
      Address memory;
      int found = op->a != op->b && float_memory(s, op->b, op->type, &memory);
      if (!found && op->a != op->b && (op->op == MO_ADD || op->op == MO_MUL) &&
          float_memory(s, op->a, op->type, &memory)) {
        found = 1;
        made->x = op->b;
        made->y = op->a;
      }
      if (found) {
        made->y = V_MEMORY;
        set_address(made, memory);
      }
      break;
    }
    if (op->op == MO_DIV) {
      made = step(s, K_DIVIDE, op->type, op->to);
      made->x = op->a;
      made->y = op->b;
      break;
    }
    if (op->op == MO_ADD && op->type == MT_I64) {
      Address sum = {.index = V_NONE};
      if (take_symbol(s, &sum, op->a, op->b)) {
        made = step(s, K_ADDRESS, MT_I64, op->to);
        set_address(made, sum);
        break;
      }
    }
    /* fallthrough */
  case MO_AND:
  case MO_OR:
  case MO_XOR: {
    uint32_t a = op->a, b = op->b;
    /* A cast back to unsigned can use the same access without sign extension. */
    if (op->op == MO_AND && is_short(s, b, &value) &&
        (value == 255 || value == 65535)) {
      const MachineOp *load = loaded(s, a, value == 255 ? ML_S8 : ML_S16);
      if (load) {
        made = step(s, K_LOAD, op->type, op->to);
        made->detail = value == 255 ? ML_U8 : ML_U16;
        set_address(made, address_of(s, load->a, load->value));
        break;
      }
    }
    if (op->op != MO_SUB && a != b && !is_short(s, b, &value) &&
        !loaded(s, b, load_kind(op->type)) && loaded(s, a, load_kind(op->type))) {
      uint32_t r = a;
      a = b;
      b = r;
    }
    made = step(s, K_ALU, op->type, op->to);
    made->detail = (unsigned char)alu_of(op->op);
    int64_t other;
    if (op->op == MO_SUB && is_short(s, a, &value) && !is_short(s, b, &other)) {
      made->x = V_NUMBER;
      made->value = value;
      made->y = b;
      break;
    }
    made->x = a;
    if (a == b) {
      made->y = b;
    } else {
      set_y_or_memory(s, made, b);
    }
    break;
  }
  case MO_UDIV:
  case MO_REM:
  case MO_UREM:
    made = step(s, K_DIVIDE, op->type, op->to);
    made->detail = (unsigned char)((op->op != MO_UDIV) | (op->op != MO_REM) << 1);
    made->x = op->a;
    made->y = op->b;
    break;
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_ROTL:
    made = step(s, K_SHIFT, op->type, op->to);
    made->detail = op->op == MO_SHL   ? 4
                   : op->op == MO_SHR ? 5
                   : op->op == MO_SAR ? 7
                                      : 0;
    made->x = op->a;
    set_y(s, made, op->b);
    if (made->y == V_NUMBER) {
      made->value &= op->type == MT_I32 ? 31 : 63;
    } else if (is_short(s, op->a, &value)) {
      made->x = V_NUMBER;
      made->value = value;
    }
    break;
  case MO_NEG:
    if (op->type >= MT_F32) {
      change_sign(s, op, F_XOR);
    } else {
      step(s, K_NEGATE, op->type, op->to)->x = op->a;
    }
    break;
  case MO_NOT:
    step(s, K_INVERT, op->type, op->to)->x = op->a;
    break;
  case MO_COMPARE: {
    Condition c = compare(s, op->type, op->kind, op->a, op->b);
    made = step(s, K_COMPARE, op->type, op->to);
    set_condition(made, c);
    made->result = MT_I32;
    break;
  }
  case MO_CONVERT:
    if (op->kind == MV_WRAP) {
      /* The upper half of a register with an i32 does not matter. */
      step(s, K_MOVE, MT_I32, op->to)->x = op->a;
      break;
    }
    made = step(s, K_CONVERT, op->type, op->to);
    made->result = op->result;
    made->detail = op->kind;
    made->x = op->a;
    made->flags = op->kind == MV_ZERO && !s->dirty[op->a] ? STEP_CLEAN : 0;
    break;
  case MO_SELECT: {
    Condition c = condition_of(s, op->a);
    if (c.y == V_MEMORY && c.number != V_NONE) {
      c.y = c.number;
    }
    if (c.x == V_MEMORY || c.y == V_MEMORY) {
      /* The step needs the words of the address for its values. */
      c = (Condition){.type = MT_I32, .which = MC_NE, .x = op->a, .y = V_NUMBER};
    }
    made = step(s, K_SELECT, c.type, op->to);
    set_condition(made, c);
    made->result = op->type;
    made->base = c.swapped ? op->c : op->b;
    made->index = c.swapped ? op->b : op->c;
    break;
  }
  case MO_SQRT:
    made = step(s, K_FLOAT, op->type, op->to);
    made->detail = F_SQRT;
    made->y = op->a;
    break;
  case MO_ABS:
    change_sign(s, op, F_AND);
    break;
  case MO_COPYSIGN:
    made = step(s, K_BITS, op->type, op->to);
    made->detail = B_COPYSIGN;
    made->x = op->a;
    made->y = op->b;
    break;
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
    made = step(s, K_BITS, op->type, op->to);
    made->detail = op->op == MO_CLZ ? B_CLZ : op->op == MO_CTZ ? B_CTZ : B_POPCOUNT;
    made->result = MT_I32;
    made->x = op->a;
    break;
  case MO_BSWAP:
    made = step(s, K_BITS, op->type, op->to);
    made->detail = op->kind == 2 ? B_BSWAP16 : B_BSWAP;
    made->x = op->a;
    break;
  case MO_HIGH:
  case MO_UHIGH:
    made = step(s, K_BITS, op->type, op->to);
    made->detail = op->op == MO_HIGH ? B_HIGH : B_UHIGH;
    made->x = op->a;
    set_y(s, made, op->b);
    break;
  case MO_OVERFLOW:
    made = step(s, K_OVERFLOW, op->type, op->to);
    made->to2 = op->c;
    made->detail = op->kind;
    made->x = op->a;
    set_y(s, made, op->b);
    break;
  case MO_SYMBOL:
    select_symbol(s, op);
    break;
  case MO_STACK:
    made = step(s, K_ADDRESS, MT_I64, op->to);
    made->base = V_STACK;
    made->symbol = op->a;
    made->offset = (int32_t)op->value;
    break;
  case MO_LOAD:
    made = step(s, K_LOAD, op->type, op->to);
    made->detail = op->kind;
    made->stays = op->is_volatile;
    set_address(made, address_of(s, op->a, op->value));
    break;
  case MO_STORE:
    select_store(s, op);
    break;
  case MO_MOVE:
    if (op->value > INLINE_BYTES) {
      call_library(s, 0, op->a, op->b, 0, op->value);
    } else {
      copy(s, flat_address(s, op->a), flat_address(s, op->b), (uint32_t)op->value);
    }
    break;
  case MO_FILL:
    if (op->value > INLINE_BYTES || op->kind) {
      call_library(s, 1, op->a, V_NONE, op->kind, op->value);
    } else {
      Address a = flat_address(s, op->a);
      for (uint32_t done = 0; done < op->value; done += PIECE) {
        made = step(s, K_CLEAR, MT_I64, V_NONE);
        set_address(made, a);
        made->offset += (int32_t)done;
        made->value = op->value - done < PIECE ? op->value - done : PIECE;
      }
    }
    break;
  case MO_ATOMIC:
    made = step(s, K_ATOMIC, op->size == 8 ? MT_I64 : MT_I32, op->to);
    made->detail = (unsigned char)(op->kind | (op->size == 1   ? 0
                                               : op->size == 2 ? 1
                                               : op->size == 4 ? 2
                                                               : 3)
                                                  << 4);
    made->stays = 1;
    set_address(made, address_of(s, op->a, op->value));
    made->x = op->b;
    made->y = op->c;
    break;
  case MO_SECOND:
    step(s, K_MOVE, op->type, op->to)->x = s->second;
    break;
  case MO_FENCE:
    if (!op->kind) {
      step(s, K_FENCE, MT_VOID, V_NONE);
    }
    break;
  case MO_PAUSE:
    step(s, K_PAUSE, MT_VOID, V_NONE);
    break;
  case MO_FRAME_ADDRESS:
    made = step(s, K_ADDRESS, MT_I64, op->to);
    made->base = V_IN;
    made->offset = -16;
    break;
  case MO_JUMP:
    step(s, K_JUMP, MT_VOID, V_NONE)->target = s->facts.flow.label_block[op->a];
    break;
  case MO_BRANCH:
    if (float_choice(s, op) || count_if(s, op)) {
      break;
    }
    branch(s, condition_of(s, op->a), s->facts.flow.label_block[op->b],
           s->facts.flow.label_block[op->c]);
    break;
  case MO_SWITCH:
    select_switch(s, op);
    break;
  case MO_CALL:
  case MO_CALL_VALUE:
    call(s, op);
    break;
  case MO_RETURN:
    give_back(s, op);
    break;
  case MO_UNREACHABLE:
  case MO_TRAP:
    step(s, K_TRAP, MT_VOID, V_NONE);
    break;
  case MO_VA_START:
    start_list(s, op->a);
    break;
  case MO_SAVED_REGISTERS: {
    static const unsigned char kept[6] = {3, 5, 12, 13, 14, 15};
    Address a = address_of(s, op->a, 0);
    for (uint32_t k = 0; k < 6; k++) {
      access_piece(s, K_STORE, MS_I64, MT_I64, a, 8 * k)->x = V_FIXED + kept[k];
    }
    break;
  }
  case MO_ALLOCATE:
    s->w->allocates = 1;
    made = step(s, K_ALLOCATE, MT_I64, op->to);
    made->stays = 1;
    made->x = op->a;
    made->y = op->b == MACHINE_NONE ? V_NONE : op->b;
    break;
  case MO_SWITCH_STACK:
    step(s, K_SWITCH_STACK, MT_VOID, V_NONE);
    break;
  case MO_VECTOR:
    if (op->kind == MX_FIRST_F32 || op->kind == MX_FIRST_F64) {
      /* A float is what the lowest lane of its register has. */
      step(s, K_MOVE, op->kind == MX_FIRST_F32 ? MT_F32 : MT_F64, op->to)->x = op->a;
      break;
    }
    made = step(s, K_VECTOR, MT_V128, op->to);
    made->result = s->f->types[op->to];
    made->detail = op->kind;
    made->x = op->a;
    made->y = op->b;
    made->base = op->c;
    made->value = op->value;
    break;
  default:
    zx_error("the code generator does not know operation %u", op->op);
  }
}

static int writes_memory(const MachineOp *op) {
  return op->op == MO_STORE || op->op == MO_MOVE || op->op == MO_FILL ||
         op->op == MO_ATOMIC || op->op == MO_FENCE || op->op == MO_CALL ||
         op->op == MO_CALL_VALUE || op->op == MO_VA_START ||
         op->op == MO_SAVED_REGISTERS;
}

/* ---------- steps that nobody needs ---------- */

void machine_step_reads(const MachineWork *w, const MachineStep *p,
                        MachineOperand *visit, void *data) {
  uint32_t reads[4] = {p->x, p->y, p->base, p->index};
  for (int k = 0; k < 4; k++) {
    if (IS_VALUE(reads[k])) {
      visit(data, reads[k]);
    }
  }
  if (p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE || p->kind == K_RETURN) {
    MachineMoves group = w->groups[p->other];
    for (uint32_t k = 0; k < group.count; k++) {
      if (IS_VALUE(w->moves[group.first + k].value)) {
        visit(data, w->moves[group.first + k].value);
      }
    }
  }
}

void machine_step_writes(const MachineWork *w, const MachineStep *p,
                         MachineOperand *visit, void *data) {
  if (IS_VALUE(p->to)) {
    visit(data, p->to);
  }
  if (IS_VALUE(p->to2)) {
    visit(data, p->to2);
  }
  if (p->kind == S_PARAMETERS) {
    MachineMoves group = w->groups[p->other];
    for (uint32_t k = 0; k < group.count; k++) {
      visit(data, w->moves[group.first + k].value);
    }
  }
}

static void count_one(void *data, uint32_t reg) {
  ((uint32_t *)data)[reg]++;
}

static void forget_one(void *data, uint32_t reg) {
  ((uint32_t *)data)[reg]--;
}

static void remove_unused(MachineWork *w) {
  uint32_t *reads = NEW(w->memory, uint32_t, w->f->register_count + (size_t)1);
  for (size_t i = 0; i < w->step_count; i++) {
    machine_step_reads(w, w->steps + i, count_one, reads);
  }
  for (int again = 1; again;) {
    again = 0;
    for (size_t i = w->step_count; i-- > 0;) {
      MachineStep *p = w->steps + i;
      if (p->kind == K_NOTHING || p->stays || !IS_VALUE(p->to) || reads[p->to] ||
          (IS_VALUE(p->to2) && reads[p->to2])) {
        continue;
      }
      machine_step_reads(w, p, forget_one, reads);
      p->kind = K_NOTHING;
      again = 1;
    }
  }
  size_t kept = 0;
  for (size_t i = 0; i < w->step_count; i++) {
    if (w->steps[i].kind != K_NOTHING) {
      w->steps[kept++] = w->steps[i];
    }
  }
  w->step_count = kept;
}

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether an instruction that writes the i32 OP calculates clears the upper half. A
 * function that is called may leave something there. */
static int is_clean(const MachineOp *op) {
  switch (op->op) {
  case MO_CONST:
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
  case MO_LOAD:
  case MO_CLZ:
  case MO_CTZ:
  case MO_POPCOUNT:
    return 1;
  case MO_CONVERT:
    return op->kind == MV_S8 || op->kind == MV_S16 || op->kind == MV_TO_SIGNED;
  default:
    return 0;
  }
}

static void find_dirty(Select *s) {
  MachineFunction *f = s->f;
  s->dirty = NEW(s->w->memory, unsigned char, f->register_count + (size_t)1);
  memset(s->dirty, 1, f->parameter_count);
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE && op->op != MO_COPY && !is_clean(op)) {
      s->dirty[op->to] = 1;
    }
    if (op->op == MO_OVERFLOW) {
      s->dirty[op->c] = 1;
    }
  }
  for (int again = 1; again;) {
    again = 0;
    for (size_t i = 0; i < f->count; i++) {
      const MachineOp *op = f->code + i;
      if (op->op == MO_COPY && s->dirty[op->a] && !s->dirty[op->to]) {
        s->dirty[op->to] = 1;
        again = 1;
      }
    }
  }
}

void machine_select(MachineWork *w) {
  MachineFunction *f = w->f;
  Select s = {.w = w,
              .f = f,
              .hidden = V_NONE,
              .save_area = V_NONE,
              .clamped = V_NONE,
              .library = {V_NONE, V_NONE},
              .facts = {.function = f, .out = f->code}};
  MachineFacts *facts = &s.facts;
  uint32_t registers = f->register_count;
  machine_flow(w->memory, f, &facts->flow);
  w->label_count = facts->flow.count;
  w->leaf = 1;
  facts->writes = NEW(w->memory, uint32_t, registers + (size_t)1);
  facts->def = NEW(w->memory, uint32_t, registers + (size_t)1);
  facts->def_block = NEW(w->memory, uint32_t, registers + (size_t)1);
  s.reads = NEW(w->memory, uint32_t, registers + (size_t)1);
  memset(facts->def, 0xff, registers * sizeof *facts->def);
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    facts->writes[k] = w->parameter_object[k] == V_NONE;
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      facts->writes[op->to]++;
    }
    if (op->op == MO_OVERFLOW) {
      facts->writes[op->c]++;
    }
    machine_reads(f, op, count_read, s.reads);
  }
  find_dirty(&s);
  start(&s);
  for (uint32_t k = 0; k < facts->flow.count; k++) {
    const MachineBlock *b = facts->flow.blocks + k;
    if (!b->order) {
      continue;
    }
    place(&s, k);
    facts->block = k;
    facts->block_start = b->first;
    s.stored = b->first;
    for (uint32_t i = b->first; i < b->end; i++) {
      const MachineOp *op = f->code + i;
      select_operation(&s, op);
      if (op->to != MACHINE_NONE) {
        now_writes(facts, op->to, i);
      }
      if (op->op == MO_OVERFLOW) {
        now_writes(facts, op->c, i);
      }
      if (writes_memory(op)) {
        s.stored = i + 1;
      }
      if (returns_twice(facts, op)) {
        facts->block_start = i + 1;
      }
    }
    k += s.skip;
    s.skip = 0;
  }
  remove_unused(w);
}
