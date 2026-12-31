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

/* ---------- loops in loops ---------- */

static int goes_only_to(const MachineFlow *flow, uint32_t from, uint32_t to) {
  const MachineBlock *b = flow->blocks + from;
  return b->next_count == 1 && flow->edges[b->next] == to;
}

int machine_nest(const MachineOp *code, const MachineFlow *flow, uint32_t body,
                 MachineNest *nest) {
  const MachineBlock *b = flow->blocks + body;
  const MachineOp *end = branch_of(code, flow, body);
  if (!b->order || !end || b->before_count != 2 || flow->label_block[end->b] != body ||
      flow->label_block[end->c] == body) {
    return 0;
  }
  uint32_t latch = flow->label_block[end->c];
  uint32_t enter = flow->edges[b->before] == body ? flow->edges[b->before + 1]
                                                  : flow->edges[b->before];
  const MachineOp *back = branch_of(code, flow, latch);
  if (!back || latch == enter || enter == body) {
    return 0;
  }
  uint32_t head = flow->label_block[back->b];
  if (head == body || head == latch || flow->label_block[back->c] == head) {
    return 0;
  }
  const MachineOp *guard = NULL;
  if (enter != head) {
    /* HEAD decides whether to go to ENTER or past the inner loop. */
    const MachineBlock *e = flow->blocks + enter;
    guard = branch_of(code, flow, head);
    if (!guard || e->before_count != 1 || flow->edges[e->before] != head ||
        !goes_only_to(flow, enter, body)) {
      return 0;
    }
  } else if (!goes_only_to(flow, head, body)) {
    guard = branch_of(code, flow, head);
    if (!guard) {
      return 0;
    }
  }
  *nest = (MachineNest){.head = head,
                        .enter = enter,
                        .body = body,
                        .latch = latch,
                        .skips = MACHINE_NONE};
  if (guard) {
    uint32_t yes = flow->label_block[guard->b], no = flow->label_block[guard->c];
    uint32_t in = enter == head ? body : enter;
    if (!((yes == in && no == latch) || (no == in && yes == latch))) {
      return 0;
    }
    nest->skips = guard->a;
    nest->skips_if = yes == latch;
  }
  return flow->blocks[latch].before_count == (guard ? 2u : 1u);
}

typedef struct {
  MachineFunction *f;
  const MachineFlow *flow;
  const uint32_t *before; /* each block: the label of its new code plus one, or 0 */
} Redirection;

/* Where a jump to LABEL from outside of the loops there goes now. */
static uint32_t target(const Redirection *r, uint32_t label) {
  uint32_t before = r->before[r->flow->label_block[label]];
  return before ? before - 1 : label;
}

static void redirect(const Redirection *r, MachineOp *op) {
  if (op->op == MO_JUMP) {
    op->a = target(r, op->a);
  } else if (op->op == MO_BRANCH) {
    op->b = target(r, op->b);
    op->c = target(r, op->c);
  } else if (op->op == MO_SWITCH) {
    MachineSwitch *s = r->f->switches + op->b;
    for (uint32_t k = 0; k < s->count; k++) {
      uint32_t *label = &r->f->cases[s->first + k].label;
      *label = target(r, *label);
    }
    s->other = target(r, s->other);
  }
}

void machine_insert(MachineMemory *m, MachineFunction *f, const MachineFlow *flow,
                    const MachineInsertion *news, MachineWrite *write, void *data) {
  size_t count = f->count, label_count = f->label_count;
  uint32_t *new_place = NEW(m, uint32_t, count + 1);
  uint32_t *before = NEW(m, uint32_t, flow->count + (size_t)1);
  unsigned char *is_latch = NEW(m, unsigned char, flow->count + (size_t)1);
  Redirection r = {f, flow, before};
  MachineOp *code = f->code;
  for (uint32_t b = 0; b < flow->count; b++) {
    if (news[b].is_new) {
      before[b] = machine_label(f) + 1;
      is_latch[news[b].latch] = 1;
    }
  }
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t b = 0; b < flow->count; b++) {
    const MachineBlock *block = flow->blocks + b;
    if (news[b].is_new) {
      uint32_t old = machine_label(f);
      f->line = code[block->first].line;
      const MachineOp *back = branch_of(code, flow, news[b].latch);
      if (!back && news[b].latch + 1 == b) { /* It goes on with this block. */
        machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, old, MACHINE_NONE);
      }
      machine_place(f, before[b] - 1);
      write(data, news[b].what, old, back ? target(&r, back->c) : MACHINE_NONE);
      machine_place(f, old);
    }
    for (uint32_t i = block->first; i < block->end; i++) {
      new_place[i] = (uint32_t)f->count;
      MachineOp op = code[i];
      /* What goes back to a loop stays. */
      if (op.op == MO_BRANCH && is_latch[b]) {
        op.c = target(&r, op.c);
      } else if (op.op != MO_JUMP || !is_latch[b]) {
        redirect(&r, &op);
      }
      *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    }
  }
  new_place[count] = (uint32_t)f->count;
  for (size_t k = 0; k < label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = f->labels[k] <= count ? new_place[f->labels[k]] : MACHINE_NONE;
    }
  }
  free(code);
}
