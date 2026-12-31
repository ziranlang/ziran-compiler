/* Finds comparisons with zero that are never true, because the float in them has no
 * minus sign, before machine_loops: `sqrt(x * x + y * y)` calls no function that sets
 * errno, and a loop without calls keeps its floats in registers. */
#include "plan.h"

typedef struct {
  const MachineFunction *f;
  uint32_t *writes;
  uint32_t *last; /* the operation that wrote each register last */
  char *signs;    /* registers that may have a minus sign */
  char *label;    /* operations that a jump goes to */
} Signs;

static int is_float(uint32_t type) {
  return type == MT_F32 || type == MT_F64;
}

static int is_zero(const Signs *s, uint32_t r) {
  const MachineOp *op = s->f->code + s->last[r];
  return s->writes[r] == 1 && r >= s->f->parameter_count && op->op == MO_CONST &&
         op->value == 0;
}

/* The float that OP compares with zero to find out if it is smaller, or MACHINE_NONE.
 */
static uint32_t compared(const Signs *s, const MachineOp *op) {
  if (op->op != MO_COMPARE || !is_float(op->type)) {
    return MACHINE_NONE;
  }
  return op->kind == MC_LT && is_zero(s, op->b)   ? op->a
         : op->kind == MC_GT && is_zero(s, op->a) ? op->b
                                                  : MACHINE_NONE;
}

/* Whether both sides of the product OP are the same: one register, or two copies of one
 * that are always made together. */
static int is_square(const Signs *s, const MachineOp *op) {
  enum { MOST_APART = 8 };

  const MachineOp *code = s->f->code;
  uint32_t x = s->last[op->a], y = s->last[op->b], at = (uint32_t)(op - code);
  if (op->a == op->b) {
    return 1;
  }
  if (x > y) {
    uint32_t other = x;
    x = y;
    y = other;
  }
  if (s->writes[op->a] != 1 || s->writes[op->b] != 1 || code[x].op != MO_COPY ||
      code[y].op != MO_COPY || code[x].a != code[y].a || y - x > MOST_APART ||
      (at > x && at < y)) {
    return 0;
  }
  for (uint32_t i = x + 1; i <= y; i++) {
    if (s->label[i] || code[i].op == MO_CALL || code[i].op == MO_CALL_VALUE ||
        code[i].to == code[x].a) {
      return 0;
    }
  }
  return 1;
}

/* Whether the float that OP gives may have a minus sign. No comparison is true for
 * something that is no number, and only such a thing comes from it, whatever its sign
 * is. */
static int gives_sign(const Signs *s, const MachineOp *op) {
  switch (op->op) {
  case MO_CONST:
    return (int)(op->value >> (op->type == MT_F32 ? 31 : 63)) & 1;
  case MO_ABS:
    return 0;
  case MO_COPY:
  case MO_SQRT:
    return s->signs[op->a];
  case MO_MUL:
    return (s->signs[op->a] || s->signs[op->b]) && !is_square(s, op);
  case MO_ADD:
  case MO_DIV:
    return s->signs[op->a] || s->signs[op->b];
  case MO_SELECT:
    return s->signs[op->b] || s->signs[op->c];
  case MO_CONVERT:
    return op->kind == MV_FLOAT ? s->signs[op->a] : op->kind != MV_UNSIGNED;
  default:
    return 1;
  }
}

/* Returns whether some of them became the number 0. */
int machine_signs(MachineMemory *m, MachineFunction *f) {
  MachineMemory mark = *m;
  Signs s = {.f = f, .writes = NEW(m, uint32_t, f->register_count + (size_t)1)};
  s.last = NEW(m, uint32_t, f->register_count + (size_t)1);
  int asks = 0, changed = 0;
  for (uint32_t r = 0; r < f->parameter_count; r++) {
    s.writes[r] = 1; /* by the caller */
  }
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    asks |= op->op == MO_COMPARE && is_float(op->type);
    if (op->to != MACHINE_NONE) {
      s.writes[op->to]++;
      s.last[op->to] = i;
    }
  }
  if (asks) {
    s.signs = NEW(m, char, f->register_count + (size_t)1);
    for (uint32_t r = 0; r < f->register_count; r++) {
      s.signs[r] = r < f->parameter_count || !s.writes[r];
    }
    s.label = NEW(m, char, f->count + 1);
    for (uint32_t k = 0; k < f->label_count; k++) {
      if (f->labels[k] != MACHINE_NONE) {
        s.label[f->labels[k]] = 1;
      }
    }
    /* A register has no sign as long as nothing gives it one. */
    for (int more = 1; more;) {
      more = 0;
      for (uint32_t i = 0; i < f->count; i++) {
        const MachineOp *op = f->code + i;
        if (op->to != MACHINE_NONE && !s.signs[op->to] && is_float(f->types[op->to]) &&
            gives_sign(&s, op)) {
          s.signs[op->to] = 1;
          more = 1;
        }
      }
    }
    for (uint32_t i = 0; i < f->count; i++) {
      MachineOp *op = f->code + i;
      uint32_t x = compared(&s, op);
      if (x != MACHINE_NONE && !s.signs[x]) {
        *op = (MachineOp){.op = MO_CONST,
                          .type = MT_I32,
                          .line = op->line,
                          .to = op->to,
                          .a = MACHINE_NONE,
                          .b = MACHINE_NONE,
                          .c = MACHINE_NONE};
        changed = 1;
      }
    }
  }
  machine_back(m, mark);
  return changed;
}
