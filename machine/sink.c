/* Moves a load or a calculation into the only branch that uses it, so that the others
 * do not wait for it:
 *
 *   a = load p; b = load q; r = c ? a : b    loads one of them
 *
 * And lets a calculation that changes its operand in place wait for the last other use
 * of it, which saves a copy:
 *
 *   y = rotate x; z = x & w; use y    becomes    z = w & x; y = rotate x; use y */
#include "plan.h"

enum {
  MOST_BLOCKS = 6,      /* between the operation and what reads it */
  MOST_OPERATIONS = 80, /* and the operations there */
  MOST_WAITED = 24      /* operations of a block that one goes behind */
};

typedef struct {
  MachineFunction *f;
  MachineFlow flow;
  uint32_t *block_of;       /* each operation */
  uint32_t *reads, *writes; /* each register: how many operations do it */
  uint32_t *read_at;        /* and the last one that reads it */
  uint32_t *written_at;     /* and the last one that writes it */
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

static void count_uses(Sink *s) {
  MachineFunction *f = s->f;
  size_t registers = f->register_count + (size_t)1;
  memset(s->reads, 0, registers * sizeof *s->reads);
  memset(s->writes, 0, registers * sizeof *s->writes);
  for (s->at = 0; s->at < f->count; s->at++) {
    MachineOp *op = f->code + s->at;
    machine_reads(f, op, see, s);
    if (op->to != MACHINE_NONE) {
      s->writes[op->to]++;
      s->written_at[op->to] = s->at;
    }
    if (op->op == MO_OVERFLOW) {
      s->writes[op->c]++;
      s->written_at[op->c] = s->at;
    }
  }
}

/* ---------- in place ---------- */

/* The processor writes the result over the first operand. */
static int is_in_place(const Sink *s, const MachineOp *op) {
  if (op->type != MT_I32 && op->type != MT_I64) {
    return 0;
  }
  switch (op->op) {
  case MO_NEG:
  case MO_NOT:
    return 1;
  case MO_ROTL:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
    return s->writes[op->b] == 1 && s->f->code[s->written_at[op->b]].op == MO_CONST;
  default:
    return 0;
  }
}

/* A register that only the block from FIRST to END knows. */
static int is_local(const Sink *s, uint32_t reg, uint32_t first, uint32_t end) {
  return reg >= s->f->parameter_count && s->writes[reg] == 1 &&
         s->written_at[reg] >= first && s->written_at[reg] < end;
}

typedef struct {
  uint32_t reg, other;
  uint32_t count, other_count;
} Reads;

static void see_reads(void *data, uint32_t *reg) {
  Reads *r = data;
  r->count += *reg == r->reg;
  r->other_count += *reg == r->other;
}

/* Moves the operation at FROM behind the one at TO. */
static void move_behind(Sink *s, uint32_t from, uint32_t to) {
  MachineOp *code = s->f->code, op = code[from];
  for (uint32_t k = from; k < to; k++) {
    code[k] = code[k + 1];
    if (code[k].to != MACHINE_NONE) {
      s->written_at[code[k].to] = k;
    }
  }
  code[to] = op;
  s->written_at[op.to] = to;
}

/* Puts the operation at I behind the last use of its operand, if that is in the same
 * block and can write over its other operand instead. */
static int wait_in_block(Sink *s, uint32_t first, uint32_t i, uint32_t end) {
  MachineFunction *f = s->f;
  MachineOp op = f->code[i];
  if (!is_in_place(s, &op) || !is_local(s, op.a, first, i) || s->writes[op.to] != 1 ||
      op.b == op.a || s->reads[op.a] < 2) {
    return 0;
  }
  Reads r = {.reg = op.a, .other = op.to};
  uint32_t last = i;
  while (r.count + 1 < s->reads[op.a]) {
    if (++last >= end || last - i > MOST_WAITED) {
      return 0;
    }
    MachineOp *next = f->code + last;
    machine_reads(f, next, see_reads, &r);
    if (r.other_count || next->op == MO_OVERFLOW || next->op == MO_ATOMIC) {
      return 0;
    }
  }
  MachineOp *user = f->code + last;
  if ((user->op != MO_ADD && user->op != MO_AND && user->op != MO_OR &&
       user->op != MO_XOR) ||
      (user->type != MT_I32 && user->type != MT_I64) || user->a == user->b) {
    return 0;
  }
  uint32_t other = user->a == op.a ? user->b : user->a;
  if (!is_local(s, other, first, last) || s->reads[other] != 1) {
    return 0;
  }
  unsigned made_by = f->code[s->written_at[other]].op;
  if (made_by == MO_CONST || made_by == MO_LOAD || made_by == MO_SYMBOL ||
      made_by == MO_STACK) {
    return 0; /* It may be part of the instruction. */
  }
  user->b = op.a;
  user->a = other;
  move_behind(s, i, last);
  return 1;
}

/* Values that are the old number of a counter, or addresses with it */
typedef struct {
  uint32_t regs[8], count;
  uint32_t reads;   /* of them so far in the current operation */
  uint32_t counter; /* This and the next one may not be read. */
  uint32_t next;
  int is_wrong;
} Old;

static void see_old(void *data, uint32_t *reg) {
  Old *o = data;
  for (uint32_t k = 0; k < o->count; k++) {
    o->reads += *reg == o->regs[k];
  }
  o->is_wrong |= *reg == o->counter || *reg == o->next;
}

/* Whether the result of OP, which reads an old number, needs no step of its own. */
static int goes_along(const Sink *s, const MachineOp *op, uint32_t first,
                      uint32_t end) {
  int is_part = (op->op == MO_CONVERT && op->kind == MV_ZERO) ||
                (op->type == MT_I64 &&
                 (op->op == MO_ADD || op->op == MO_SHL || op->op == MO_MUL));
  return is_part && is_local(s, op->to, first, end);
}

/* `p[i++] = x` keeps the old I in a copy until the store. If I gets its new value
 * behind that, both can live in one register:
 *
 *   old = i; next = i + 1; i = next; p[old] = x    becomes
 *   old = i; p[old] = x; next = i + 1; i = next */
static int count_later(Sink *s, uint32_t first, uint32_t i, uint32_t end) {
  MachineFunction *f = s->f;
  const MachineOp op = f->code[i];
  if (op.op != MO_COPY || (op.type != MT_I32 && op.type != MT_I64) || op.a == op.to ||
      !is_local(s, op.a, first, i)) {
    return 0;
  }
  uint32_t sum = s->written_at[op.a], copy = MACHINE_NONE;
  const MachineOp *next = f->code + sum;
  if (next->op != MO_ADD || next->a != op.to || s->writes[next->b] != 1 ||
      next->b < f->parameter_count) {
    return 0;
  }
  for (uint32_t k = sum; k-- > first && i - k <= MOST_WAITED;) {
    const MachineOp *other = f->code + k;
    if (other->to == op.to || other->op == MO_OVERFLOW) {
      break;
    }
    if (other->op == MO_COPY && other->a == op.to && is_local(s, other->to, first, i)) {
      copy = k;
    }
  }
  if (copy == MACHINE_NONE) {
    return 0;
  }
  Old old = {.regs = {f->code[copy].to}, .count = 1, .counter = op.to, .next = op.a};
  uint32_t left = s->reads[old.regs[0]], last = copy;
  while (left) {
    if (++last >= end || last - copy > MOST_WAITED) {
      return 0;
    }
    if (last == sum || last == i) {
      continue;
    }
    MachineOp *user = f->code + last;
    old.reads = 0;
    old.is_wrong = 0;
    machine_reads(f, user, see_old, &old);
    /* What is in front of the sum stays there. */
    if (last > sum && (old.is_wrong || user->to == op.to || user->op == MO_OVERFLOW ||
                       user->op == MO_ATOMIC || machine_ends(f, user))) {
      return 0;
    }
    left -= old.reads;
    if (old.reads && old.count < 8 && goes_along(s, user, first, end)) {
      old.regs[old.count++] = user->to;
      left += s->reads[user->to];
    }
  }
  if (last <= i) {
    return 0;
  }
  move_behind(s, i, last);
  move_behind(s, sum, last - 1);
  return 1;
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
  MachineMemory mark = *m;
  Sink s = {.f = f};
  size_t registers = f->register_count + (size_t)1;
  machine_flow(m, f, &s.flow);
  s.block_of = NEW(m, uint32_t, f->count + 1);
  s.target = NEW(m, uint32_t, f->count + 1);
  s.reads = NEW(m, uint32_t, registers);
  s.writes = NEW(m, uint32_t, registers);
  s.read_at = NEW(m, uint32_t, registers);
  s.written_at = NEW(m, uint32_t, registers);
  int any = 0;
  for (uint32_t b = 0; b < s.flow.count; b++) {
    for (uint32_t i = s.flow.blocks[b].first; i < s.flow.blocks[b].end; i++) {
      s.block_of[i] = b;
    }
  }
  count_uses(&s);
  int moved = 0;
  for (uint32_t b = 0; b < s.flow.count; b++) {
    const MachineBlock *block = s.flow.blocks + b;
    for (uint32_t i = block->end; block->order && i-- > block->first;) {
      moved |= wait_in_block(&s, block->first, i, block->end);
      moved |= count_later(&s, block->first, i, block->end);
    }
  }
  if (!branches) {
    machine_back(m, mark);
    return;
  }
  if (moved) {
    count_uses(&s);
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
