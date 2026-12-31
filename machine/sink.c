/* Moves a load or a calculation into the only branch that uses it, so that the others
 * do not wait for it:
 *
 *   a = load p; b = load q; r = c ? a : b    loads one of them */
#include "plan.h"

enum {
  MOST_BLOCKS = 6,     /* between the operation and what reads it */
  MOST_OPERATIONS = 80 /* and the operations there */
};

typedef struct {
  MachineFunction *f;
  MachineFlow flow;
  uint32_t *block_of;       /* each operation */
  uint32_t *reads, *writes; /* each register: how many operations do it */
  uint32_t *read_at;        /* and the last one that reads it */
  uint32_t *target;         /* each operation: the one it goes in front of, plus one */
  uint32_t at;              /* the operation that `see` counts */
} Sink;

static void see(void *data, uint32_t *reg) {
  Sink *s = data;
  s->reads[*reg]++;
  s->read_at[*reg] = s->at;
}

/* Worth it, and the same in another place if its operands and the memory are. */
static int can_wait(const MachineOp *op) {
  switch (op->op) {
  case MO_LOAD:
    return !op->is_volatile;
  case MO_ADD:
  case MO_SUB:
    return op->type >= MT_F32;
  case MO_MUL:
  case MO_ABS:
  case MO_SQRT:
    return 1;
  case MO_DIV:
    return op->type >= MT_F32;
  case MO_CONVERT:
    return op->type >= MT_F32 || op->result >= MT_F32;
  default:
    return 0;
  }
}

/* Whether a load gives the same before and after OP. */
static int leaves_memory(const MachineOp *op) {
  return op->op <= MO_UHIGH || op->op == MO_SYMBOL || op->op == MO_STACK ||
         (op->op == MO_LOAD && !op->is_volatile) || op->op == MO_JUMP ||
         op->op == MO_BRANCH || op->op == MO_SWITCH;
}

/* Whether OP can wait while the operations from FIRST to END run. */
static int waits(const Sink *s, const MachineOp *op, uint32_t first, uint32_t end,
                 uint32_t *seen) {
  for (uint32_t i = first; i < end; i++) {
    const MachineOp *other = s->f->code + i;
    if (++*seen > MOST_OPERATIONS || (op->op == MO_LOAD && !leaves_memory(other)) ||
        other->op == MO_OVERFLOW || other->op == MO_ATOMIC ||
        (other->to != MACHINE_NONE && (other->to == op->a || other->to == op->b))) {
      return 0;
    }
  }
  return 1;
}

/* The operation in another block that OP, the one at I, can go in front of, plus one.
 */
static uint32_t find_target(const Sink *s, uint32_t i) {
  const MachineOp *op = s->f->code + i;
  if (op->to == MACHINE_NONE || !can_wait(op) || s->writes[op->to] != 1 ||
      s->reads[op->to] != 1 || op->to < s->f->parameter_count) {
    return 0;
  }
  uint32_t user = s->read_at[op->to];
  if (user <= i) {
    return 0; /* What goes to the same place keeps its order. */
  }
  /* What reads it may itself go further. */
  user = s->target[user] ? s->target[user] - 1 : user;
  uint32_t from = s->block_of[i], b = s->block_of[user], seen = 0;
  if (!s->flow.blocks[b].order || b == from ||
      !waits(s, op, s->flow.blocks[b].first, user, &seen)) {
    return 0;
  }
  for (unsigned k = 0; k < MOST_BLOCKS; k++) {
    if (!b || s->flow.blocks[b].before_count != 1) {
      return 0;
    }
    b = s->flow.edges[s->flow.blocks[b].before];
    const MachineBlock *block = s->flow.blocks + b;
    if (b == from) {
      /* It saves nothing if the program goes there anyway. */
      return block->next_count > 1 && waits(s, op, i + 1, block->end, &seen) ? user + 1
                                                                             : 0;
    }
    if (!waits(s, op, block->first, block->end, &seen)) {
      return 0;
    }
  }
  return 0;
}

static void rewrite(Sink *s, MachineMemory *m) {
  MachineFunction *f = s->f;
  MachineOp *old = f->code;
  size_t count = f->count;
  uint32_t *new_place = NEW(m, uint32_t, count + 1);
  /* What goes in front of each operation, in order: the first one plus one, and what
   * follows each of these. */
  uint32_t *first = NEW(m, uint32_t, count + 1), *next = NEW(m, uint32_t, count + 1);
  for (uint32_t i = (uint32_t)count; i--;) {
    if (s->target[i]) {
      next[i] = first[s->target[i] - 1];
      first[s->target[i] - 1] = i + 1;
    }
  }
  /* No operation is added or removed. Reuse the function's storage. */
  MachineOp *ordered = NEW(m, MachineOp, count);
  uint32_t out = 0;
  for (uint32_t i = 0; i < count; i++) {
    new_place[i] = out;
    for (uint32_t k = first[i]; k; k = next[k - 1]) {
      ordered[out++] = old[k - 1];
    }
    if (!s->target[i]) {
      ordered[out++] = old[i];
    }
  }
  new_place[count] = out;
  memcpy(old, ordered, count * sizeof *old);
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = f->labels[k] <= count ? new_place[f->labels[k]] : MACHINE_NONE;
    }
  }
}

void machine_sink(MachineMemory *m, MachineFunction *f) {
  int branches = 0;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return;
    }
    branches |= op->op == MO_BRANCH || op->op == MO_SWITCH;
  }
  if (!branches) {
    return;
  }
  MachineMemory mark = *m;
  Sink s = {.f = f};
  size_t registers = f->register_count + (size_t)1;
  machine_flow(m, f, &s.flow);
  s.block_of = NEW(m, uint32_t, f->count + 1);
  s.target = NEW(m, uint32_t, f->count + 1);
  s.reads = NEW(m, uint32_t, registers);
  s.writes = NEW(m, uint32_t, registers);
  s.read_at = NEW(m, uint32_t, registers);
  int any = 0;
  for (uint32_t b = 0; b < s.flow.count; b++) {
    for (uint32_t i = s.flow.blocks[b].first; i < s.flow.blocks[b].end; i++) {
      s.block_of[i] = b;
    }
  }
  for (s.at = 0; s.at < f->count; s.at++) {
    MachineOp *op = f->code + s.at;
    machine_reads(f, op, see, &s);
    if (op->to != MACHINE_NONE) {
      s.writes[op->to]++;
    }
    if (op->op == MO_OVERFLOW) {
      s.writes[op->c]++;
    }
  }
  /* From the end, so that what an operation reads can follow it. */
  for (uint32_t b = s.flow.count; b--;) {
    const MachineBlock *block = s.flow.blocks + b;
    for (uint32_t i = block->end; block->order && i-- > block->first;) {
      s.target[i] = find_target(&s, i);
      any |= s.target[i] != 0;
    }
  }
  if (any) {
    rewrite(&s, m);
  }
  machine_back(m, mark);
}
