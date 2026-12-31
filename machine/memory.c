/* Where loads and stores go, and which of them can touch the same bytes. */
#include "facts.h"

/* The bytes that a load or a store of each kind touches. */
int64_t machine_bytes(const MachineOp *op) {
  static const unsigned char loads[ML_KINDS] = {
      [ML_U8] = 1,  [ML_S8] = 1,  [ML_U16] = 2, [ML_S16] = 2,  [ML_I32] = 4,
      [ML_F32] = 4, [ML_I64] = 8, [ML_F64] = 8, [ML_V128] = 16};
  static const unsigned char stores[MS_KINDS] = {
      [MS_I8] = 1,  [MS_I16] = 2, [MS_I32] = 4,  [MS_F32] = 4,
      [MS_I64] = 8, [MS_F64] = 8, [MS_V128] = 16};
  return op->op == MO_LOAD ? loads[op->kind] : stores[op->kind];
}

int machine_is_float(const MachineOp *op) {
  return op->op == MO_LOAD ? op->kind == ML_F32 || op->kind == ML_F64
                           : op->kind == MS_F32 || op->kind == MS_F64;
}

static int is_defined(const MachineUnit *u, uint32_t symbol) {
  return u->symbols[symbol].place != MD_UNDEFINED;
}

/* An address: OFFSET bytes behind an object or a register, plus any multiple of STEP.
 */
typedef struct {
  const MachineOp *object; /* its MO_SYMBOL or MO_STACK, or NULL */
  uint32_t reg;
  int64_t offset, step;
} Place;

static int64_t common_step(int64_t a, int64_t b) {
  while (b) {
    int64_t rest = a % b;
    a = b;
    b = rest;
  }
  return a;
}

/* What R is a multiple of, as operation SINCE read it, or 0 if that is not certain. */
static int64_t step_of(const MachineFacts *f, uint32_t r, uint32_t since) {
  enum { MOST = 1 << 24 };

  uint32_t d = definition(f, r);
  int64_t value;
  if (d == V_NONE || !unchanged(f, r, since)) {
    return 0;
  }
  const MachineOp *op = f->out + d;
  if (op->type != MT_I64 || (op->op != MO_MUL && op->op != MO_SHL) ||
      !was_number(f, op->b, d, &value)) {
    return 0;
  }
  if (op->op == MO_SHL) {
    value = value >= 0 && value < 24 ? INT64_C(1) << value : 0;
  }
  if (value <= 0 || value > MOST) {
    return 0;
  }
  if (value & (value - 1)) {
    /* 2^64 is no multiple of it, so the product must not wrap. */
    uint32_t e = definition(f, op->a);
    if (e == V_NONE || !unchanged(f, op->a, d) || f->out[e].op != MO_CONVERT ||
        f->out[e].kind > MV_ZERO) {
      return 0;
    }
  }
  return value;
}

static Place place_of(const MachineFacts *f, uint32_t r, int64_t offset) {
  Place p = {.reg = r, .offset = offset};
  for (int n = 0; n < 6; n++) {
    uint32_t d = definition(f, p.reg);
    if (d == V_NONE) {
      break;
    }
    const MachineOp *op = f->out + d;
    int64_t value;
    if (op->op == MO_SYMBOL || op->op == MO_STACK) {
      p.object = op;
      p.offset = (int64_t)((uint64_t)p.offset + (uint64_t)op->value);
      break;
    }
    if (op->op != MO_ADD || op->type != MT_I64) {
      break;
    }
    if (was_number(f, op->b, d, &value)) {
      if (!unchanged(f, op->a, d) || value != (int32_t)value) {
        break;
      }
      p.offset = (int64_t)((uint64_t)p.offset + (uint64_t)value);
      p.reg = op->a;
      continue;
    }
    int64_t step = step_of(f, op->b, d);
    uint32_t rest = op->a;
    if (!step) {
      step = step_of(f, op->a, d);
      rest = op->b;
    }
    if (!step || !unchanged(f, rest, d)) {
      break;
    }
    p.step = common_step(p.step, step);
    p.reg = rest;
  }
  return p;
}

int machine_overlap(const MachineFacts *f, const MachineUnit *u, uint32_t at,
                    const MachineOp *op, uint32_t since) {
  const MachineOp *store = f->out + at;
  int64_t written = machine_bytes(store), read = machine_bytes(op);
  /* C lets only accesses with `aliases` touch an object of another type. */
  if (!store->aliases && !op->aliases &&
      (written != read || machine_is_float(store) != machine_is_float(op))) {
    return 0;
  }
  if (!unchanged(f, store->a, at) || (since != V_NONE && !unchanged(f, op->a, since))) {
    return 1;
  }
  Place x = {.reg = store->a, .offset = store->value};
  Place y = {.reg = op->a, .offset = op->value};
  if (store->a != op->a) {
    x = place_of(f, store->a, store->value);
    y = place_of(f, op->a, op->value);
  }
  if (x.object && y.object) {
    if (x.object->op != y.object->op || x.object->a != y.object->a) {
      /* Symbols of other units can be two names of one place. */
      return x.object->op == MO_SYMBOL && y.object->op == MO_SYMBOL &&
             !(is_defined(u, x.object->a) && is_defined(u, y.object->a));
    }
  } else if (x.object || y.object || x.reg != y.reg) {
    return 1;
  }
  int64_t ahead = (int64_t)((uint64_t)y.offset - (uint64_t)x.offset),
          step = common_step(x.step, y.step);
  if (step) {
    /* Two elements of one array, for example. AHEAD of the store or of one that is a
     * few steps further. */
    ahead %= step;
    ahead += ahead < 0 ? step : 0;
    return ahead < written || step - ahead < read;
  }
  return ahead < written && ahead > -read;
}

/* The kind of a load and a store that move SIZE bytes at once, or 0. */
static int is_one_access(int64_t size, unsigned char *load, unsigned char *store,
                         unsigned char *type) {
  switch (size) {
  case 1:
    *load = ML_U8;
    *store = MS_I8;
    *type = MT_I32;
    return 1;
  case 2:
    *load = ML_U16;
    *store = MS_I16;
    *type = MT_I32;
    return 1;
  case 4:
    *load = ML_I32;
    *store = MS_I32;
    *type = MT_I32;
    return 1;
  case 8:
    *load = ML_I64;
    *store = MS_I64;
    *type = MT_I64;
    return 1;
  default:
    return 0;
  }
}

void machine_moves(MachineMemory *m, MachineFunction *f) {
  unsigned char load, store, type;
  size_t count = f->count, more = 0;
  for (size_t i = 0; i < count; i++) {
    const MachineOp *op = f->code + i;
    more += op->op == MO_MOVE && !op->is_volatile &&
            is_one_access(op->value, &load, &store, &type);
  }
  if (!more) {
    return;
  }
  MachineMemory mark = *m;
  MachineOp *old = f->code;
  uint32_t *new_place = NEW(m, uint32_t, count + 1);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (size_t i = 0; i < count; i++) {
    MachineOp op = old[i];
    new_place[i] = (uint32_t)f->count;
    if (op.op == MO_MOVE && !op.is_volatile &&
        is_one_access(op.value, &load, &store, &type)) {
      f->line = op.line;
      uint32_t value = machine_register(f, type);
      MachineOp *made = machine_op(f, MO_LOAD, type, value, op.b, MACHINE_NONE);
      made->kind = load;
      made->aliases = 1;
      made = machine_op(f, MO_STORE, type, MACHINE_NONE, op.a, value);
      made->kind = store;
      made->aliases = 1;
    } else {
      *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    }
  }
  new_place[count] = (uint32_t)f->count;
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = new_place[f->labels[k]];
    }
  }
  free(old);
  machine_back(m, mark);
}
