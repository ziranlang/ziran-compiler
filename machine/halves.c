/* Structs that System V passes in registers go from function to function in registers.
 *
 * machine_objects leaves a temporary object at each call: the pieces of a struct are
 * stored there, and what passes or returns the struct loads its halves again. A
 * processor waits when it loads eight bytes that two stores have just written. Here the
 * pieces become halves by shifts instead, and halves pieces, and a struct that only
 * goes through a function stays as it is. */
#include "facts.h"

enum { MOST_PIECES = 16 };

/* Bytes of a struct: the register whose lowest ones they are, and where. */
typedef struct {
  uint32_t reg;
  uint32_t at, size;
} Piece;

/* What a register has: SIZE bytes from AT on of FROM, an earlier one. */
typedef struct {
  uint32_t from; /* plus one, or 0 */
  uint32_t place;
  unsigned char at, size;
  unsigned char is_load; /* FROM is the operation that would load all eight, plus one */
} Part;

typedef struct {
  MachineMemory *m;
  MachineFunction *f;
  const MachineOp *old;
  size_t old_count, registers;
  uint32_t *writes, *reads, *def; /* of each old register */
  Part *parts;
  /* Of each old operation: whether a label is there, whether it stores for a struct
   * that no longer needs it, and whether it and the next one load a whole half. */
  char *label, *gone, *wanted;
  uint32_t *full;    /* the register that gets this half */
  char *is_split;    /* whether a parameter is the first half of a struct */
  uint32_t straight; /* the first operation that surely ran before the present one */
  uint32_t next;     /* the old operation after the present one */
  uint32_t *moved;   /* the first half that a copy of a whole struct stores, plus one */
  int is_trial;      /* It finds the WANTED loads, and its code is thrown away. */
} Halves;

static uint32_t half_size(const MachineValue *v, unsigned k) {
  return k ? v->size - 8 : v->size < 8 ? v->size : 8;
}

static unsigned half_type(const MachineValue *v, unsigned k) {
  return v->halves[k] == MP_INTEGER ? MT_I64 : half_size(v, k) == 4 ? MT_F32 : MT_F64;
}

static int in_registers(const MachineValue *v) {
  for (unsigned k = 0; k < 2; k++) {
    uint32_t size = v->halves[k] == MP_NONE ? 8 : half_size(v, k);
    if (v->halves[k] == MP_MEMORY ||
        (v->halves[k] == MP_FLOAT && size != 4 && size != 8)) {
      return 0;
    }
  }
  return !v->type && v->size && v->size <= 16;
}

/* Counts the registers for V. Returns whether it is a struct that goes through some. */
static int takes(uint32_t *integers, uint32_t *floats, const MachineValue *v) {
  uint32_t whole = 0, broken = 0;
  if (v->type) {
    *floats += v->type >= MT_F32 && *floats < 8;
    *integers += v->type < MT_F32 && *integers < 6;
    return 0;
  }
  if (!v->size || v->halves[0] == MP_MEMORY) {
    return 0;
  }
  for (int k = 0; k < 2; k++) {
    whole += v->halves[k] == MP_INTEGER;
    broken += v->halves[k] == MP_FLOAT;
  }
  if (*integers + whole > 6 || *floats + broken > 8) {
    return 0;
  }
  *integers += whole;
  *floats += broken;
  return in_registers(v);
}

static int is_hidden(const MachineValue *result) {
  return !result->type && result->size && result->halves[0] == MP_MEMORY;
}

/* ---------- new operations ---------- */

static uint32_t make(Halves *h, unsigned op, unsigned type, unsigned result, uint32_t a,
                     uint32_t b) {
  uint32_t to = machine_register(h->f, result);
  machine_op(h->f, op, type, to, a, b);
  return to;
}

static uint32_t convert(Halves *h, unsigned kind, unsigned result, uint32_t a) {
  uint32_t to = make(h, MO_CONVERT, h->f->types[a], result, a, MACHINE_NONE);
  MachineOp *made = h->f->code + h->f->count - 1;
  made->kind = (unsigned char)kind;
  made->result = (unsigned char)result;
  return to;
}

static uint32_t number(Halves *h, unsigned type, int64_t value) {
  uint32_t to = make(h, MO_CONST, type, type, MACHINE_NONE, MACHINE_NONE);
  h->f->code[h->f->count - 1].value = value;
  return to;
}

/* The bits of R as an integer. */
static uint32_t as_integer(Halves *h, uint32_t r) {
  unsigned type = h->f->types[r];
  return type == MT_F64   ? convert(h, MV_BITS, MT_I64, r)
         : type == MT_F32 ? convert(h, MV_BITS, MT_I32, r)
                          : r;
}

/* What a load of KIND finds in the half R from byte AT on. */
static uint32_t extract(Halves *h, uint32_t r, uint32_t at, unsigned kind) {
  unsigned type = h->f->types[r];
  if (!at &&
      ((type == MT_F64 && kind == ML_F64) || (type == MT_F32 && kind == ML_F32))) {
    return r;
  }
  r = as_integer(h, r);
  if (h->f->types[r] == MT_I32) {
    r = convert(h, MV_ZERO, MT_I64, r);
  }
  if (at) {
    r = make(h, MO_SHR, MT_I64, MT_I64, r, number(h, MT_I32, 8 * at));
  }
  if (kind == ML_I64) {
    return r;
  }
  if (kind == ML_F64) {
    return convert(h, MV_BITS, MT_F64, r);
  }
  r = convert(h, MV_WRAP, MT_I32, r);
  switch (kind) {
  case ML_F32:
    return convert(h, MV_BITS, MT_F32, r);
  case ML_U8:
  case ML_U16:
    return make(h, MO_AND, MT_I32, MT_I32, r,
                number(h, MT_I32, kind == ML_U8 ? 0xff : 0xffff));
  case ML_S8:
  case ML_S16:
    return convert(h, kind == ML_S8 ? MV_S8 : MV_S16, MT_I32, r);
  default:
    return r;
  }
}

/* ---------- halves that a function passes on ---------- */

/* What the old register R is a part of now, or NULL. */
static const Part *part_of(const Halves *h, uint32_t r) {
  const Part *p = h->parts + r;
  if (!p->from) {
    return NULL;
  }
  int is_parameter = !p->is_load && p->from - 1 < h->f->parameter_count;
  return p->place >= h->straight || (is_parameter && h->writes[r] == 1) ? p : NULL;
}

/* The register with all of what PIECES are parts of, if they are in place there. */
static uint32_t whole_of(Halves *h, const Piece *pieces, uint32_t count) {
  const Part *first = count ? part_of(h, pieces[0].reg) : NULL;
  for (uint32_t k = 0; k < count; k++) {
    const Part *p = part_of(h, pieces[k].reg);
    if (!p || p->from != first->from || p->is_load != first->is_load ||
        p->at != pieces[k].at || p->size < pieces[k].size) {
      return V_NONE;
    }
  }
  if (!first) {
    return V_NONE;
  }
  if (!first->is_load) {
    return first->from - 1;
  }
  h->wanted[first->from - 1] = 1; /* only in a trial */
  return h->full[first->from - 1];
}

/* A register of TYPE with SIZE bytes made of PIECES, whose places count from there. */
static uint32_t join(Halves *h, Piece *pieces, uint32_t count, uint32_t size,
                     unsigned type) {
  MachineFunction *f = h->f;
  uint32_t used = 0;
  for (uint32_t k = 0; k < count; k++) {
    if (h->writes[pieces[k].reg]) { /* else the program never gave it a value */
      pieces[used++] = pieces[k];
    }
  }
  uint32_t sum = whole_of(h, pieces, used);
  if (sum != V_NONE && (f->types[sum] == MT_F32) == (type == MT_F32)) {
    return f->types[sum] == type ? sum : convert(h, MV_BITS, type, sum);
  }
  if (used == 1 && f->types[pieces[0].reg] == type) {
    return pieces[0].reg;
  }
  sum = V_NONE;
  for (uint32_t k = 0; k < used; k++) {
    uint32_t r = as_integer(h, pieces[k].reg);
    if (pieces[k].size < 4 && pieces[k].at + pieces[k].size < size) {
      r = make(h, MO_AND, MT_I32, MT_I32, r,
               number(h, MT_I32, pieces[k].size == 1 ? 0xff : 0xffff));
    }
    if (type == MT_F32) {
      return convert(h, MV_BITS, MT_F32, r);
    }
    if (f->types[r] == MT_I32) {
      r = convert(h, MV_ZERO, MT_I64, r);
    }
    if (pieces[k].at) {
      r = make(h, MO_SHL, MT_I64, MT_I64, r, number(h, MT_I32, 8 * pieces[k].at));
    }
    sum = sum == V_NONE ? r : make(h, MO_OR, MT_I64, MT_I64, sum, r);
  }
  if (sum == V_NONE) {
    return number(h, type, 0);
  }
  return type == MT_F64 ? convert(h, MV_BITS, MT_F64, sum) : sum;
}

/* ---------- temporary objects ---------- */

/* Whether R is only the address of a temporary object, for a call. */
static int is_passing(const Halves *h, uint32_t r) {
  if (r == MACHINE_NONE || h->writes[r] != 1 || h->def[r] == V_NONE) {
    return 0;
  }
  const MachineOp *op = h->old + h->def[r];
  return op->op == MO_STACK && !op->value && h->f->objects[op->a].passes;
}

/* The pieces of the struct at ADDRESS that the operations right before AT store there.
 * Returns whether that is all that happens to it, and each piece is within a half. */
static int find_stored(const Halves *h, const MachineValue *v, uint32_t address,
                       uint32_t at, Piece *pieces, uint32_t *count) {
  *count = 0;
  if (!is_passing(h, address)) {
    return 0;
  }
  for (uint32_t i = at; i-- > 0 && !h->label[i + 1];) {
    const MachineOp *op = h->old + i;
    if (op->op != MO_STACK && op->op != MO_STORE) {
      break;
    }
    if (op->op == MO_STACK || op->a != address) {
      continue;
    }
    uint32_t size = (uint32_t)machine_bytes(op);
    if (op->is_volatile || op->value < 0 || op->value + size > v->size ||
        op->value % 8 + size > 8 || *count == MOST_PIECES ||
        (half_type(v, op->value >= 8) == MT_F32 && size != 4)) {
      return 0;
    }
    pieces[(*count)++] = (Piece){op->b, (uint32_t)op->value, size};
  }
  if (h->reads[address] != *count + 1) {
    return 0;
  }
  /* The first ones first. */
  for (uint32_t a = 0, b = *count; a + 1 < b; a++) {
    Piece last = pieces[--b];
    pieces[b] = pieces[a];
    pieces[a] = last;
  }
  return 1;
}

static uint32_t join_half(Halves *h, const MachineValue *v, unsigned half,
                          const Piece *pieces, uint32_t count) {
  Piece own[MOST_PIECES];
  uint32_t used = 0;
  for (uint32_t k = 0; k < count; k++) {
    if (pieces[k].at / 8 == half) {
      own[used] = pieces[k];
      own[used++].at %= 8;
    }
  }
  return join(h, own, used, half_size(v, half), half_type(v, half));
}

/* How many loads right behind the call at AT take the struct at ADDRESS apart, if that
 * is all that happens to it, else V_NONE. */
static uint32_t find_loaded(const Halves *h, const MachineValue *v, uint32_t address,
                            uint32_t at) {
  uint32_t count = 0;
  if (!is_passing(h, address)) {
    return V_NONE;
  }
  for (uint32_t i = at + 1; i < h->old_count && !h->label[i]; i++) {
    const MachineOp *op = h->old + i;
    if (op->op != MO_LOAD || op->a != address) {
      break;
    }
    uint32_t size = (uint32_t)machine_bytes(op);
    if (op->is_volatile || op->value < 0 || op->value + size > v->size ||
        op->value % 8 + size > 8) {
      return V_NONE;
    }
    count++;
  }
  return h->reads[address] == count + 1 ? count : V_NONE;
}

/* ---------- copies ---------- */

/* Whether V has only halves that one store can write. */
static int is_storable(const MachineValue *v) {
  for (unsigned k = 0; k < 2; k++) {
    uint32_t size = v->halves[k] == MP_NONE ? 8 : half_size(v, k);
    if (size != 8 && size != 4) {
      return 0;
    }
  }
  return in_registers(v);
}

static int is_copy(const MachineOp *op, uint32_t from, uint32_t size) {
  return op->op == MO_MOVE && op->b == from && op->a != from && !op->is_volatile &&
         op->value == size;
}

/* The copy in the same block that alone uses the struct V at ADDRESS that the call at
 * AT gives, or V_NONE. */
static uint32_t find_copy(const Halves *h, const MachineValue *v, uint32_t address,
                          uint32_t at) {
  if (!is_storable(v) || !is_passing(h, address) || h->reads[address] != 2) {
    return V_NONE;
  }
  for (uint32_t i = at + 1; i < h->old_count && !h->label[i]; i++) {
    if (is_copy(h->old + i, address, v->size)) {
      return i;
    }
  }
  return V_NONE;
}

/* Stores the SIZE bytes in the registers from FIRST on where OP, a copy, has them go.
 */
static void store_halves(Halves *h, const MachineOp *op, uint32_t first) {
  MachineFunction *f = h->f;
  for (uint32_t k = 0; 8 * k < op->value; k++) {
    uint32_t from = first + k;
    int is_wide = op->value - 8 * k >= 8;
    unsigned type = f->types[from];
    if (type == MT_I64 && !is_wide) {
      from = convert(h, MV_WRAP, type = MT_I32, from);
    }
    MachineOp *made = machine_op(f, MO_STORE, type, MACHINE_NONE, op->a, from);
    made->kind = type == MT_F64   ? MS_F64
                 : type == MT_F32 ? MS_F32
                 : is_wide        ? MS_I64
                                  : MS_I32;
    made->value = 8 * k;
    made->aliases = 1;
  }
}

/* ---------- operations ---------- */

/* OP, a load of the half R from byte AT on. */
static void take_part(Halves *h, const MachineOp *op, uint32_t r, uint32_t at) {
  uint32_t from = extract(h, r, at, op->kind);
  machine_op(h->f, MO_COPY, op->type, op->to, from, MACHINE_NONE);
  h->parts[op->to] = (Part){.from = r + 1,
                            .place = (uint32_t)h->f->count - 1,
                            .at = (unsigned char)at,
                            .size = (unsigned char)machine_bytes(op)};
}

static void write_call(Halves *h, uint32_t i) {
  MachineFunction *f = h->f;
  MachineOp op = h->old[i];
  MachineCall call = f->calls[op.b];
  MachineValue *values = NEW(h->m, MachineValue, 2 * (size_t)call.count + 1);
  uint32_t count = 0, fixed = call.fixed, integers, floats = 0;
  integers = (uint32_t)is_hidden(&call.result);
  for (uint32_t k = 0; k < call.count; k++) {
    MachineValue v = f->arguments[call.arguments + k];
    Piece pieces[MOST_PIECES];
    uint32_t found;
    if (!takes(&integers, &floats, &v) ||
        !find_stored(h, &v, v.reg, i, pieces, &found)) {
      values[count++] = v;
      continue;
    }
    for (unsigned n = 0; n < 2 && v.halves[n] != MP_NONE; n++) {
      fixed += n && k < call.fixed;
      values[count++] = (MachineValue){.type = (unsigned char)half_type(&v, n),
                                       .reg = join_half(h, &v, n, pieces, found)};
    }
  }
  MachineValue result = call.result;
  uint32_t loads = V_NONE, copy = V_NONE, halves[2] = {V_NONE, V_NONE};
  if (in_registers(&result) && !call.never) {
    loads = find_loaded(h, &result, result.reg, i);
    copy = loads ? find_copy(h, &result, result.reg, i) : V_NONE;
  }
  if (copy != V_NONE) {
    loads = 0;
    h->moved[copy] = (uint32_t)f->register_count + 1;
  }
  if (loads != V_NONE) {
    for (unsigned n = 0; n < 2 && result.halves[n] != MP_NONE; n++) {
      halves[n] = machine_register(f, half_type(&result, n));
    }
    call.result = (MachineValue){.type = f->types[halves[0]]};
    op.to = halves[0];
  }
  call.count = count;
  call.fixed = fixed;
  op.b = machine_call(f, call, values);
  *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
  if (halves[1] != V_NONE) {
    /* rax or xmm0 has the first half, unless the two are of different kinds. */
    int is_float = result.halves[1] == MP_FLOAT;
    machine_op(f, MO_SECOND, f->types[halves[1]], halves[1], MACHINE_NONE, MACHINE_NONE)
        ->value = result.halves[0] != result.halves[1] ? 0
                  : is_float                           ? 1
                                                       : 2;
  }
  for (uint32_t k = 1; loads != V_NONE && k <= loads; k++) {
    const MachineOp *load = h->old + i + k;
    f->line = load->line;
    take_part(h, load, halves[load->value / 8], (uint32_t)(load->value % 8));
    h->next = i + k + 1;
  }
}

static int write_return(Halves *h, uint32_t i) {
  MachineFunction *f = h->f;
  MachineOp op = h->old[i];
  Piece pieces[MOST_PIECES];
  uint32_t found;
  if (!in_registers(&f->result) ||
      !find_stored(h, &f->result, op.a, i, pieces, &found)) {
    return 0;
  }
  op.a = join_half(h, &f->result, 0, pieces, found);
  if (f->result.halves[1] != MP_NONE) {
    op.b = join_half(h, &f->result, 1, pieces, found);
  }
  op.kind = 1;
  *machine_op(f, MO_RETURN, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
  return 1;
}

/* Whether the operations at I and I + 1 load or store eight bytes in two parts. */
static int is_pair(const Halves *h, uint32_t i) {
  const MachineOp *a = h->old + i, *b = a + 1;
  return i + 1 < h->old_count && !h->label[i + 1] && a->op == b->op &&
         !a->is_volatile && !b->is_volatile && a->a == b->a &&
         b->value == a->value + 4 &&
         (a->op == MO_LOAD
              ? a->kind == ML_I32 && b->kind == ML_I32 && a->to != a->a &&
                    a->to != b->to
              : a->op == MO_STORE && a->kind == MS_I32 && b->kind == MS_I32);
}

static void write_operation(Halves *h, uint32_t i) {
  MachineFunction *f = h->f;
  const MachineOp *op = h->old + i;
  f->line = op->line;
  switch (op->op) {
  case MO_CALL:
  case MO_CALL_VALUE:
    write_call(h, i);
    return;
  case MO_RETURN:
    if (write_return(h, i)) {
      return;
    }
    break;
  case MO_MOVE:
    if (h->moved[i] || (op->b < f->parameter_count && h->is_split[op->b])) {
      store_halves(h, op, h->moved[i] ? h->moved[i] - 1 : op->b);
      return;
    }
    break;
  case MO_LOAD:
    if (op->a < f->parameter_count && h->is_split[op->a]) {
      take_part(h, op, op->a + (uint32_t)op->value / 8, (uint32_t)op->value % 8);
      return;
    }
    if (is_pair(h, i) && (h->is_trial || h->wanted[i])) {
      MachineOp wide = *op;
      wide.kind = ML_I64;
      wide.type = MT_I64;
      wide.aliases = 1;
      wide.to = h->full[i] = machine_register(f, MT_I64);
      *machine_op(f, MO_LOAD, 0, 0, 0, 0) = wide;
      for (uint32_t k = 0; k < 2; k++) {
        take_part(h, op + k, wide.to, 4 * k);
        if (h->is_trial) {
          h->parts[op[k].to].from = i + 1;
          h->parts[op[k].to].is_load = 1;
        }
      }
      h->next = i + 2;
      return;
    }
    break;
  case MO_STORE:
    if (is_pair(h, i)) {
      Piece pieces[2] = {{op->b, 0, 4}, {op[1].b, 4, 4}};
      if (h->writes[op[1].b] && whole_of(h, pieces, 2) == V_NONE) {
        break;
      }
      MachineOp wide = *op;
      wide.kind = MS_I64;
      wide.type = MT_I64;
      wide.aliases = 1;
      wide.b = join(h, pieces, 2, 8, MT_I64);
      *machine_op(f, MO_STORE, 0, 0, 0, 0) = wide;
      h->next = i + 2;
      return;
    }
    break;
  case MO_COPY: {
    const Part *from = part_of(h, op->a);
    Part part = from ? *from : (Part){0};
    *machine_op(f, MO_COPY, 0, 0, 0, 0) = *op;
    part.place = (uint32_t)f->count - 1;
    h->parts[op->to] = part;
    return;
  }
  default:
    break;
  }
  *machine_op(f, op->op, 0, 0, 0, 0) = *op;
  if (op->to != MACHINE_NONE) {
    h->parts[op->to] = (Part){0};
  }
  if (op->op == MO_OVERFLOW) {
    h->parts[op->c] = (Part){0};
  }
}

/* ---------- parameters ---------- */

typedef struct {
  uint32_t *reads,
      *loads;        /* of each parameter: all, and those that a half can answer */
  uint32_t *numbers; /* the new ones of the registers */
  uint32_t count;    /* of the parameters */
} Numbers;

static void count_parameter(void *data, uint32_t *reg) {
  Numbers *n = data;
  if (*reg < n->count) {
    n->reads[*reg]++;
  }
}

static void renumber(void *data, uint32_t *reg) {
  *reg = ((Numbers *)data)->numbers[*reg];
}

/* Makes two parameters of a struct in two registers if the function only loads from it
 * or copies all of it. Its loads then have the number of the first half as their
 * address. */
static void split_parameters(Halves *h) {
  MachineFunction *f = h->f;
  uint32_t old = f->parameter_count, integers, floats = 0, count = 0;
  Numbers n = {.reads = NEW(h->m, uint32_t, old + (size_t)1),
               .loads = NEW(h->m, uint32_t, old + (size_t)1),
               .numbers = NEW(h->m, uint32_t, f->register_count + (size_t)1),
               .count = old};
  h->is_split = NEW(h->m, char, 2 * (size_t)old + 1);
  integers = (uint32_t)is_hidden(&f->result);
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, count_parameter, &n);
    if (op->op == MO_LOAD && op->a < old && !op->is_volatile && op->value >= 0 &&
        op->value + machine_bytes(op) <= f->parameters[op->a].size &&
        op->value % 8 + machine_bytes(op) <= 8) {
      n.loads[op->a]++;
    }
    if (op->op == MO_MOVE && op->b < old && is_storable(f->parameters + op->b) &&
        is_copy(op, op->b, f->parameters[op->b].size)) {
      n.loads[op->b]++;
    }
    if (op->to < old) {
      n.reads[op->to]++; /* Then it does not stay the parameter. */
    }
  }
  MachineValue *made = calloc(2 * (size_t)old + 1, sizeof *made);
  unsigned char *types = malloc(f->register_count + (size_t)old + 1);
  if (!made || !types) {
    zx_error("out of memory");
  }
  for (uint32_t k = 0; k < old; k++) {
    const MachineValue *v = f->parameters + k;
    int splits = takes(&integers, &floats, v) && n.reads[k] == n.loads[k];
    n.numbers[k] = count;
    if (!splits) {
      types[count] = f->types[k];
      made[count++] = *v;
      continue;
    }
    h->is_split[count] = 1;
    for (unsigned half = 0; half < 2 && v->halves[half] != MP_NONE; half++) {
      types[count] = (unsigned char)half_type(v, half);
      made[count] = (MachineValue){.type = types[count]};
      count++;
    }
  }
  for (uint32_t r = old; r < f->register_count; r++) {
    n.numbers[r] = r - old + count;
    types[r - old + count] = f->types[r];
  }
  for (size_t i = 0; i < f->count && count != old; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, renumber, &n);
    if (op->to != MACHINE_NONE) {
      op->to = n.numbers[op->to];
    }
    if (op->op == MO_OVERFLOW) {
      op->c = n.numbers[op->c];
    }
  }
  free(f->parameters);
  free(f->types);
  f->parameters = made;
  f->types = types;
  f->type_capacity = f->register_count + (size_t)old + 1;
  f->register_count += count - old;
  f->parameter_count = count;
}

/* ---------- the function ---------- */

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Marks the stores for the struct V at ADDRESS that the operation at I takes. */
static void mark_stores(Halves *h, const MachineValue *v, uint32_t address,
                        uint32_t i) {
  Piece pieces[MOST_PIECES];
  uint32_t count;
  if (find_stored(h, v, address, i, pieces, &count)) {
    for (uint32_t k = i; count;) {
      if (h->old[--k].op == MO_STORE && h->old[k].a == address) {
        h->gone[k] = 1;
        count--;
      }
    }
  }
}

/* Returns whether there are two loads to try as one. */
static int look(Halves *h) {
  const MachineFunction *f = h->f;
  int any = 0;
  for (uint32_t i = 0; i < h->old_count; i++) {
    const MachineOp *op = h->old + i;
    any |= op->op == MO_LOAD && is_pair(h, i);
    if (op->op == MO_RETURN && in_registers(&f->result)) {
      mark_stores(h, &f->result, op->a, i);
    }
    if (op->op != MO_CALL && op->op != MO_CALL_VALUE) {
      continue;
    }
    const MachineCall *call = f->calls + op->b;
    uint32_t integers = (uint32_t)is_hidden(&call->result), floats = 0;
    for (uint32_t k = 0; k < call->count; k++) {
      const MachineValue *v = f->arguments + call->arguments + k;
      if (takes(&integers, &floats, v)) {
        mark_stores(h, v, v->reg, i);
      }
    }
  }
  return any;
}

static void write_all(Halves *h, uint32_t *starts) {
  MachineFunction *f = h->f;
  h->straight = 0;
  memset(h->parts, 0, h->registers * sizeof *h->parts);
  for (uint32_t i = 0; i < h->old_count; i = h->next) {
    starts[i] = (uint32_t)f->count;
    h->straight = h->label[i] ? starts[i] : h->straight;
    h->next = i + 1;
    if (!h->gone[i]) {
      write_operation(h, i);
    }
  }
}

void machine_halves(MachineMemory *m, MachineFunction *f) {
  int any = 0;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return; /* C keeps what is in memory over a longjmp. */
    }
    any |= op->op == MO_CALL || op->op == MO_CALL_VALUE || op->op == MO_LOAD ||
           op->op == MO_RETURN;
  }
  if (!any) {
    return;
  }
  MachineMemory mark = *m;
  Halves h = {.m = m, .f = f};
  split_parameters(&h);
  size_t registers = f->register_count + (size_t)1;
  h.old = f->code;
  h.old_count = f->count;
  h.registers = registers;
  h.writes = NEW(m, uint32_t, registers);
  h.reads = NEW(m, uint32_t, registers);
  h.def = NEW(m, uint32_t, registers);
  h.parts = NEW(m, Part, registers);
  h.label = NEW(m, char, f->count + 1);
  h.gone = NEW(m, char, f->count + 1);
  h.wanted = NEW(m, char, f->count + 1);
  h.full = NEW(m, uint32_t, f->count + 1);
  h.moved = NEW(m, uint32_t, f->count + 1);
  uint32_t *starts = NEW(m, uint32_t, f->count + 1);
  for (uint32_t k = 0; k < f->parameter_count; k++) {
    h.writes[k] = 1;
    h.def[k] = V_NONE;
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, count_read, h.reads);
    if (op->to != MACHINE_NONE) {
      h.writes[op->to]++;
      h.def[op->to] = (uint32_t)i;
    }
    if (op->op == MO_OVERFLOW) {
      h.writes[op->c]++;
      h.def[op->c] = V_NONE;
    }
  }
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      h.label[f->labels[k]] = 1;
    }
  }
  MachineOp *old = f->code;
  uint32_t line = f->line;
  f->code = NULL;
  f->count = f->capacity = 0;
  if (look(&h)) {
    uint32_t used = f->register_count;
    size_t calls = f->call_count, arguments = f->argument_count;
    h.is_trial = 1;
    write_all(&h, starts);
    h.is_trial = 0;
    f->count = 0;
    f->register_count = used;
    f->call_count = calls;
    f->argument_count = arguments;
  }
  write_all(&h, starts);
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = starts[f->labels[k]];
    }
  }
  f->line = line;
  free(old);
  machine_back(m, mark);
}
