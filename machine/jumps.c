/* Sends jumps straight to where they end up, before machine_fold. The test after an
 * `&&`, an `||` or a function that was built in often asks for a number that one way to
 * it has just set. */
#include "plan.h"

enum { MOST_OPERATIONS = 6, MOST_JUMPS = 8, MOST_ROUNDS = 4 };

typedef struct {
  uint32_t reg;
  int known;
  int64_t number;
} Fact;

typedef struct {
  MachineMemory *m;
  MachineFunction *f;
  char *reached;        /* each operation */
  uint32_t *reads;      /* how many operations read each register */
  uint32_t *references; /* and go to each label */
  uint32_t *label_at;   /* one of these at each operation, plus one */
  uint32_t *known_in;   /* the stretch in which the number of a register is known */
  uint32_t *boolean_in; /* or in which it is known to be 0 or 1 */
  int64_t *numbers;
  uint32_t stretch; /* the present one: operations without a way in between them */
  MachineOp *out;
  uint32_t count;
  int changed;
} Jumps;

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Visits the labels that the end of a block goes to. */
static void go(Jumps *j, uint32_t label, uint32_t *list, uint32_t *count) {
  uint32_t at = j->f->labels[label];
  j->references[label]++;
  if (!j->reached[at]) {
    j->reached[at] = 1;
    list[(*count)++] = at;
  }
}

static void find_reached(Jumps *j) {
  MachineFunction *f = j->f;
  uint32_t *list = NEW(j->m, uint32_t, f->label_count + 1), count = 0;
  j->reached = NEW(j->m, char, f->count + 1);
  j->reads = NEW(j->m, uint32_t, f->register_count + (size_t)1);
  j->references = NEW(j->m, uint32_t, f->label_count + 1);
  j->reached[0] = 1;
  list[count++] = 0;
  while (count) {
    uint32_t at = list[--count];
    for (;; at++) {
      MachineOp *op = f->code + at;
      j->reached[at] = 1;
      machine_reads(f, op, count_read, j->reads);
      if (op->op == MO_JUMP) {
        go(j, op->a, list, &count);
      } else if (op->op == MO_BRANCH) {
        go(j, op->b, list, &count);
        go(j, op->c, list, &count);
      } else if (op->op == MO_SWITCH) {
        const MachineSwitch *s = f->switches + op->b;
        for (uint32_t k = 0; k < s->count; k++) {
          go(j, f->cases[s->first + k].label, list, &count);
        }
        go(j, s->other, list, &count);
      }
      if (machine_ends(f, op) || j->reached[at + 1]) {
        break;
      }
    }
  }
}

/* What OP calculates from known numbers. */
static int evaluate(const MachineOp *op, int64_t x, int64_t y, int64_t *number) {
  switch (op->op) {
  case MO_COPY:
    *number = x;
    return 1;
  case MO_COMPARE:
    *number = machine_compare(op->kind, op->type, x, y);
    return op->type < MT_F32;
  case MO_CONVERT:
    return op->kind <= MV_S32 && machine_convert(op->kind, x, number);
  default:
    return op->type < MT_F32 && machine_calculate(op->op, op->type, x, y, number);
  }
}

static int is_simple(const MachineOp *op) {
  return op->op == MO_COPY || op->op == MO_COMPARE ||
         (op->op == MO_CONVERT && op->kind <= MV_S32) ||
         (op->op >= MO_ADD && op->op <= MO_ROTL);
}

static int number_of(const Jumps *j, const Fact *facts, int count, uint32_t reg,
                     int64_t *number) {
  for (int k = count; k-- > 0;) {
    if (facts[k].reg == reg) {
      *number = facts[k].number;
      return facts[k].known;
    }
  }
  *number = j->numbers[reg];
  return j->known_in[reg] == j->stretch;
}

/* If the operations at AT only find out where to go on, and that is known now: there.
 */
static uint32_t passes(const Jumps *j, uint32_t at) {
  MachineFunction *f = j->f;
  Fact facts[MOST_OPERATIONS];
  int count = 0;
  uint32_t first = at, to = MACHINE_NONE;
  int64_t x = 0, y = 0;
  for (;; at++) {
    const MachineOp *op = f->code + at;
    if (at > first && j->label_at[at]) {
      /* Another way in: a loop could need again what came before. */
      to = j->label_at[at] - 1;
      at--;
      break;
    }
    if (op->op == MO_JUMP) {
      to = op->a;
      break;
    }
    if (op->op == MO_BRANCH) {
      if (op->type >= MT_F32 || !number_of(j, facts, count, op->a, &x)) {
        return MACHINE_NONE;
      }
      to = x ? op->b : op->c;
      break;
    }
    if (count == MOST_OPERATIONS) {
      return MACHINE_NONE;
    }
    Fact fact = {.reg = op->to};
    if (op->op == MO_CONST) {
      fact.known = 1;
      fact.number = machine_number(op);
    } else if (is_simple(op)) {
      fact.known = number_of(j, facts, count, op->a, &x) &&
                   (op->b == MACHINE_NONE || number_of(j, facts, count, op->b, &y)) &&
                   evaluate(op, x, y, &fact.number);
    } else {
      return MACHINE_NONE;
    }
    facts[count++] = fact;
  }
  /* Nobody else may need what they calculate. The n-th fact is from operation FIRST +
   * n. Something that reads a register before that needs what is skipped the next time.
   */
  uint32_t reads[MOST_OPERATIONS] = {0};
  for (uint32_t k = first; k <= at; k++) {
    const MachineOp *op = f->code + k;
    for (uint32_t n = 0; n < (uint32_t)count && first + n < k; n++) {
      if (op->op == MO_BRANCH) {
        reads[n] += op->a == facts[n].reg;
      } else if (is_simple(op)) {
        reads[n] += (uint32_t)(op->a == facts[n].reg) + (op->b == facts[n].reg);
      }
    }
  }
  for (int n = 0; n < count; n++) {
    if (reads[n] != j->reads[facts[n].reg]) {
      return MACHINE_NONE;
    }
  }
  return to;
}

static uint32_t destination(Jumps *j, uint32_t label) {
  uint32_t from = label;
  for (int k = 0; k < MOST_JUMPS; k++) {
    uint32_t next = passes(j, j->f->labels[label]);
    if (next == MACHINE_NONE || next == label) {
      break;
    }
    label = next;
  }
  j->changed |= label != from;
  return label;
}

static void now_is(Jumps *j, uint32_t reg, int64_t number) {
  j->known_in[reg] = j->stretch;
  j->numbers[reg] = number;
}

/* Where each way of a branch goes, knowing which way it is. */
static void send_branch(Jumps *j, MachineOp *op) {
  int64_t number = j->numbers[op->a];
  if (op->type >= MT_F32) {
    return;
  }
  if (j->known_in[op->a] != j->stretch) {
    if (j->boolean_in[op->a] == j->stretch) {
      now_is(j, op->a, 1);
      op->b = destination(j, op->b);
    }
    now_is(j, op->a, 0);
    op->c = destination(j, op->c);
    j->known_in[op->a] = 0;
    if (op->b != op->c) {
      return;
    }
    number = 1;
  }
  *op = (MachineOp){.op = MO_JUMP,
                    .line = op->line,
                    .to = MACHINE_NONE,
                    .a = destination(j, number ? op->b : op->c),
                    .b = MACHINE_NONE,
                    .c = MACHINE_NONE};
  j->changed = 1;
}

/* What is known after OP. */
static void note(Jumps *j, const MachineOp *op) {
  int64_t x = 0, y = 0, number;
  if (op->op == MO_CONST) {
    now_is(j, op->to, machine_number(op));
    return;
  }
  int known = is_simple(op) && number_of(j, NULL, 0, op->a, &x) &&
              (op->b == MACHINE_NONE || number_of(j, NULL, 0, op->b, &y)) &&
              evaluate(op, x, y, &number);
  int boolean =
      op->op == MO_COMPARE || (op->op == MO_COPY && j->boolean_in[op->a] == j->stretch);
  if (op->op == MO_OVERFLOW) {
    j->known_in[op->c] = j->boolean_in[op->c] = 0;
  }
  if (op->to != MACHINE_NONE) {
    j->known_in[op->to] = 0;
    j->boolean_in[op->to] = boolean ? j->stretch : 0;
    if (known) {
      now_is(j, op->to, number);
    }
  }
  if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && j->f->calls[op->b].twice) {
    j->stretch++;
  }
}

static MachineOp jump_to(uint32_t line, uint32_t label) {
  return (MachineOp){.op = MO_JUMP,
                     .line = line,
                     .to = MACHINE_NONE,
                     .a = label,
                     .b = MACHINE_NONE,
                     .c = MACHINE_NONE};
}

static void send_jumps(Jumps *j) {
  MachineFunction *f = j->f;
  uint32_t *place = NEW(j->m, uint32_t, f->count + 1);
  j->label_at = NEW(j->m, uint32_t, f->count + 1);
  j->known_in = NEW(j->m, uint32_t, f->register_count + (size_t)1);
  j->boolean_in = NEW(j->m, uint32_t, f->register_count + (size_t)1);
  j->numbers = NEW(j->m, int64_t, f->register_count + (size_t)1);
  j->out = RAW(j->m, MachineOp, 2 * f->count + 1);
  j->stretch = 1;
  for (uint32_t k = 0; k < f->label_count; k++) {
    if (j->references[k]) {
      j->label_at[f->labels[k]] = k + 1;
    }
  }
  for (uint32_t i = 0; i < f->count; i++) {
    place[i] = j->count;
    if (!j->reached[i]) {
      continue;
    }
    if (j->label_at[i]) {
      j->stretch++;
    }
    MachineOp op = f->code[i];
    if (op.op == MO_NOTHING) {
      continue;
    }
    if (op.op == MO_JUMP) {
      op.a = destination(j, op.a);
      uint32_t next = i + 1;
      while (next < f->count && !j->reached[next]) {
        next++;
      }
      if (f->labels[op.a] == next) {
        continue;
      }
    } else if (op.op == MO_BRANCH) {
      send_branch(j, &op);
    } else {
      note(j, &op);
    }
    j->out[j->count++] = op;
    if (!machine_ends(f, &op) && j->label_at[i + 1]) {
      uint32_t label = j->label_at[i + 1] - 1, to = destination(j, label);
      if (to != label) {
        j->out[j->count++] = jump_to(op.line, to);
      }
    }
  }
  if (j->count > f->capacity) {
    f->capacity = j->count;
    f->code = realloc(f->code, j->count * sizeof *f->code);
    if (!f->code) {
      zx_error("out of memory");
    }
  }
  memcpy(f->code, j->out, j->count * sizeof *f->code);
  f->count = j->count;
  for (uint32_t k = 0; k < f->label_count; k++) {
    f->labels[k] = j->references[k] ? place[f->labels[k]] : MACHINE_NONE;
  }
}

/* Forgets the labels that nothing goes to, so that they end no block. */
static void forget_labels(MachineMemory *m, MachineFunction *f) {
  char *used = NEW(m, char, f->label_count + 1);
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->op == MO_JUMP) {
      used[op->a] = 1;
    } else if (op->op == MO_BRANCH) {
      used[op->b] = used[op->c] = 1;
    } else if (op->op == MO_SWITCH) {
      const MachineSwitch *s = f->switches + op->b;
      for (uint32_t k = 0; k < s->count; k++) {
        used[f->cases[s->first + k].label] = 1;
      }
      used[s->other] = 1;
    }
  }
  for (size_t k = 0; k < f->label_count; k++) {
    f->labels[k] = used[k] ? f->labels[k] : MACHINE_NONE;
  }
}

void machine_jumps(MachineMemory *m, MachineFunction *f) {
  for (int round = 0, changed = 1; round < MOST_ROUNDS && changed; round++) {
    MachineMemory mark = *m;
    Jumps j = {.m = m, .f = f};
    find_reached(&j);
    send_jumps(&j);
    changed = j.changed;
    machine_back(m, mark);
  }
  MachineMemory mark = *m;
  forget_labels(m, f);
  machine_back(m, mark);
}

/* Marks the blocks that lie between the start and the end of a loop but only lead out
 * of F. Returns how many operations they have. */
static size_t find_exits(MachineMemory *m, const MachineFunction *f,
                         const MachineFlow *flow, char *exits) {
  uint32_t blocks = flow->count, *sorted = NEW(m, uint32_t, blocks + (size_t)1);
  uint32_t reached = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    if (flow->blocks[k].order) {
      sorted[flow->blocks[k].order - 1] = k;
      reached++;
    }
  }
  /* From the end: what goes only to such blocks is one too. */
  for (uint32_t n = reached; n-- > 0;) {
    const MachineBlock *b = flow->blocks + sorted[n];
    exits[sorted[n]] = 1;
    for (uint32_t e = 0; e < b->next_count; e++) {
      uint32_t to = flow->edges[b->next + e];
      exits[sorted[n]] &= flow->blocks[to].order > b->order && exits[to];
    }
  }
  /* The last block of a loop, seen from each block before it */
  uint32_t *until = NEW(m, uint32_t, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    for (uint32_t e = 0; flow->blocks[k].order && e < flow->blocks[k].next_count; e++) {
      uint32_t to = flow->edges[flow->blocks[k].next + e];
      until[to] = to <= k && k > until[to] ? k : until[to];
    }
  }
  for (uint32_t k = 0, end = 0; k < blocks; k++) {
    end = until[k] > end ? until[k] : end;
    exits[k] &= k < end;
  }
  /* Nothing may run into them or out of them, and none may jump back up. */
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = 0; k < blocks; k++) {
      const MachineBlock *b = flow->blocks + k;
      int stays = !k || (!exits[k - 1] && !machine_ends(f, f->code + b->first - 1)) ||
                  !machine_ends(f, f->code + b->end - 1);
      for (uint32_t e = 0; e < b->next_count; e++) {
        stays |= !exits[flow->edges[b->next + e]];
      }
      if (exits[k] && stays) {
        exits[k] = 0;
        changed = 1;
      }
    }
  }
  size_t count = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    count += exits[k] ? flow->blocks[k].end - flow->blocks[k].first : 0;
  }
  return count;
}

/* `for (;;) { if (x) return y; ... }` jumps over the way out in every turn if that
 * stands there. */
void machine_exits(MachineMemory *m, MachineFunction *f) {
  if (!f->count || !machine_ends(f, f->code + f->count - 1)) {
    return;
  }
  MachineMemory mark = *m;
  MachineFlow flow;
  machine_flow(m, f, &flow);
  char *exits = NEW(m, char, flow.count + (size_t)1);
  size_t moved = find_exits(m, f, &flow, exits);
  if (moved) {
    MachineOp *code = RAW(m, MachineOp, f->count);
    uint32_t *place = NEW(m, uint32_t, flow.count + (size_t)1);
    uint32_t stay = 0, end = (uint32_t)(f->count - moved);
    for (uint32_t k = 0; k < flow.count; k++) {
      const MachineBlock *b = flow.blocks + k;
      uint32_t *at = exits[k] ? &end : &stay, count = b->end - b->first;
      place[k] = *at;
      memcpy(code + *at, f->code + b->first, count * sizeof *code);
      *at += count;
    }
    memcpy(f->code, code, f->count * sizeof *code);
    for (size_t k = 0; k < f->label_count; k++) {
      if (flow.label_block[k] != V_NONE) {
        f->labels[k] = place[flow.label_block[k]];
      }
    }
  }
  machine_back(m, mark);
}
