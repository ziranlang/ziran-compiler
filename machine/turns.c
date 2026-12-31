/* Loops that count their turns. See turns.h. */
#include "turns.h"

enum { MOST_DEPTH = 6 };

static const MachineOp *op_at(const MachineTurns *t, uint32_t k) {
  return t->code + t->ops[k];
}

typedef struct {
  uint32_t reg;
  int found;
} Search;

static void look(void *data, uint32_t *reg) {
  Search *search = data;
  search->found |= *reg == search->reg;
}

static int reads(const MachineTurns *t, uint32_t k, uint32_t reg) {
  MachineOp op = *op_at(t, k);
  Search search = {reg, 0};
  machine_reads(t->f, &op, look, &search);
  return search.found;
}

int machine_counter(const MachineTurns *t, MachineCounter *c) {
  uint32_t count = t->count;
  const MachineOp *end = op_at(t, count - 1);
  if (!t->inside[end->a]) {
    return 0;
  }
  uint32_t test = t->inside[end->a] - 1;
  const MachineOp *compare = op_at(t, test);
  if (compare->op != MO_COMPARE || compare->type > MT_I64) {
    return 0;
  }
  uint32_t next = compare->a, bound = compare->b;
  unsigned kind = compare->kind;
  if (kind == MC_GT || kind == MC_UGT) { /* the bound on the left */
    next = compare->b;
    bound = compare->a;
    kind = kind == MC_GT ? MC_LT : MC_ULT;
  }
  if ((kind != MC_LT && kind != MC_ULT) || !t->inside[next]) {
    return 0;
  }
  uint32_t advance = t->inside[next] - 1, one;
  if (advance > test) {
    return 0;
  }
  const MachineOp *step = op_at(t, advance);
  if (step->op == MO_COPY && t->inside[step->a] && t->inside[step->a] - 1 < advance) {
    next = step->a;
    advance = t->inside[next] - 1;
    step = op_at(t, advance);
  }
  if (step->op != MO_ADD || step->type != compare->type) {
    return 0;
  }
  one = t->inside[step->b];
  const MachineOp *by = one ? op_at(t, one - 1) : t->code + t->last[step->b];
  if (by->op != MO_CONST || by->value != 1 || t->writes[step->b] != 1) {
    return 0;
  }
  uint32_t turn = step->a;
  if (!t->inside[turn]) {
    return 0;
  }
  uint32_t written = t->inside[turn] - 1;
  if (written != advance &&
      (op_at(t, written)->op != MO_COPY || op_at(t, written)->a != next)) {
    return 0;
  }
  /* The turn has its old number wherever it is read. */
  for (uint32_t k = written + 1; k < count; k++) {
    if (reads(t, k, turn) && k != test) {
      return 0;
    }
  }
  *c = (MachineCounter){turn, next, bound, advance, written, test, kind};
  return bound != turn;
}

/* Constants in the loop must be written before their use, even in the first turn. */
static int constant_at(const MachineTurns *t, uint32_t reg, uint32_t use) {
  return reg >= t->f->parameter_count && t->writes[reg] == 1 &&
         t->code[t->last[reg]].op == MO_CONST && t->inside[reg] <= use;
}

uint32_t machine_trip_count(const MachineTurns *t, const MachineCounter *c,
                            const MachineFlow *flow, uint32_t head) {
  const MachineBlock *block = flow->blocks + head;
  if (!head || block->before_count != 2 || t->f->types[c->turn] != MT_I32 ||
      t->writes[c->turn] != 2 || !constant_at(t, c->bound, c->test) ||
      !constant_at(t, op_at(t, c->advance)->b, c->advance)) {
    return 0;
  }
  /* The single incoming edge other than the back edge sets the initial value. */
  uint32_t from = flow->edges[block->before];
  if (from == head) {
    from = flow->edges[block->before + 1];
  }
  const MachineBlock *entry = flow->blocks + from;
  for (uint32_t i = entry->end; i > entry->first;) {
    const MachineOp *op = t->code + --i;
    if (op->to == c->turn) {
      if (op->op != MO_CONST) {
        return 0;
      }
      int64_t first = machine_number(op),
              bound = machine_number(t->code + t->last[c->bound]);
      return machine_compare(c->compare, MT_I32, first, bound)
                 ? (uint32_t)bound - (uint32_t)first
                 : 0;
    }
  }
  return 0;
}

static uint32_t base_of(const MachineTurns *t, uint32_t r, int depth,
                        unsigned char *is_symbol) {
  if (t->writes[r] != 1 || r < t->f->parameter_count || depth == MOST_DEPTH) {
    return 0;
  }
  const MachineOp *op = t->code + t->last[r];
  if (op->op == MO_SYMBOL || op->op == MO_STACK) {
    *is_symbol = op->op == MO_SYMBOL;
    return op->a + 1;
  }
  if (op->op == MO_COPY) {
    return base_of(t, op->a, depth + 1, is_symbol);
  }
  if (op->op != MO_ADD || op->type != MT_I64) {
    return 0;
  }
  uint32_t a = base_of(t, op->a, depth + 1, is_symbol);
  unsigned char other = 0;
  uint32_t b = base_of(t, op->b, depth + 1, &other);
  if (!a) {
    *is_symbol = other;
  }
  return a && b ? 0 : a | b;
}

uint32_t machine_base(const MachineTurns *t, uint32_t r, unsigned char *is_symbol) {
  return base_of(t, r, 0, is_symbol);
}
