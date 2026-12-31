/* Writes out a small loop around other loops if all their turns are known:
 *
 *   for (int i = 0; i < 5; i++) for (int j = i + 1; j < 5; j++) meet(p + i, p + j);
 *
 * It goes through the loops the way the program would, and calculates the numbers that
 * decide where to go on. What is left is the work of all turns in one piece, in the
 * same order. There machine_fold keeps in registers what one turn stores for the next
 * one, and pairs.c finds more that it can do at once. */
#include "plan.h"

enum {
  MOST_WALKED = 4096, /* operations on the way through the loops */
  MOST_WRITTEN = 160, /* operations that this leaves, */
  MOST_FLOATS = 640,  /* or if most of them are for floats */
  MOST_ALL = 2048     /* in one function */
};

/* What a register of the program has now: */
typedef enum {
  BEFORE, /* the same as in front of the loops */
  NUMBER, /* a known integer */
  NAMED   /* what is in the register NAME */
} Has;

enum { READ = 1, WRITTEN };

typedef struct {
  Has has;
  uint32_t name;
  int64_t number;
} Now;

typedef struct {
  MachineMemory *m;
  MachineFunction *f;
  const MachineOp *code; /* of the function, before anything changed */
  MachineFlow flow;
  uint32_t registers; /* of the program */
  uint32_t *writes;   /* how many operations write each of them, */
  uint32_t *last;     /* and the last of these */
  /* One loop with all that it contains: */
  uint32_t head, entry; /* its first block, and the one that goes there */
  uint32_t *loop;       /* each block: the head of the loop that it is in plus one */
  Now *now;             /* each register */
  uint32_t *changed;    /* those with an entry there */
  uint32_t changed_count;
  unsigned char *is_changed; /* READ or WRITTEN, or 0 */
  unsigned char *is_read; /* what needs its value behind the loop, or the next time */
  int writes_it;          /* else it only counts */
  uint32_t walked, written, floats;
  /* The function: */
  uint32_t *leaves; /* each head of loops that go: the block behind them plus one */
  uint32_t all;     /* operations that take their place */
} Expand;

/* ---------- registers ---------- */

static void set(Expand *e, uint32_t r, Now now, unsigned char how) {
  if (!e->is_changed[r]) {
    e->changed[e->changed_count++] = r;
  }
  e->is_changed[r] = e->is_changed[r] > how ? e->is_changed[r] : how;
  e->now[r] = now;
}

static void forget(Expand *e) {
  while (e->changed_count) {
    uint32_t r = e->changed[--e->changed_count];
    e->is_changed[r] = 0;
    e->now[r] = (Now){0};
  }
}

/* Whether R has a known number in front of the loops. */
static int is_known_before(const Expand *e, uint32_t r, int64_t *value) {
  if (e->writes[r] == 1 && r >= e->f->parameter_count) {
    const MachineOp *op = e->code + e->last[r];
    *value = machine_number(op);
    return op->op == MO_CONST && op->type < MT_F32;
  }
  const MachineBlock *entry = e->flow.blocks + e->entry;
  for (uint32_t i = entry->end; i-- > entry->first;) {
    const MachineOp *op = e->code + i;
    if (op->to == r || (op->op == MO_OVERFLOW && op->c == r)) {
      *value = machine_number(op);
      return op->op == MO_CONST && op->type < MT_F32;
    }
  }
  return 0;
}

static Now value_of(Expand *e, uint32_t r) {
  Now now = e->now[r];
  if (now.has == BEFORE && e->f->types[r] < MT_F32 &&
      is_known_before(e, r, &now.number)) {
    now.has = NUMBER;
    set(e, r, now, READ);
  }
  if (now.has == BEFORE) {
    e->is_read[r] = 1;
  }
  return now;
}

/* ---------- operations ---------- */

/* What OP gives if that is a known integer. */
static int calculate(Expand *e, const MachineOp *op, int64_t *number) {
  if (op->type >= MT_F32 || op->to == MACHINE_NONE || e->f->types[op->to] > MT_I64) {
    return 0;
  }
  int is_pair = (op->op >= MO_ADD && op->op <= MO_ROTL) || op->op == MO_COMPARE;
  if (op->op == MO_CONST) {
    *number = machine_number(op);
    return 1;
  }
  if (!is_pair && (op->op != MO_CONVERT || op->kind > MV_S32)) {
    return 0;
  }
  Now a = value_of(e, op->a), b = {.has = NUMBER};
  if (is_pair) {
    b = value_of(e, op->b);
  }
  if (a.has != NUMBER || b.has != NUMBER) {
    return 0;
  }
  if (op->op == MO_COMPARE) {
    *number = machine_compare(op->kind, op->type, a.number, b.number);
    return 1;
  }
  return op->op == MO_CONVERT
             ? machine_convert(op->kind, a.number, number)
             : machine_calculate(op->op, op->type, a.number, b.number, number);
}

static int is_allowed(const MachineOp *op) {
  if (op->is_volatile) {
    return 0;
  }
  switch (op->op) {
  case MO_OVERFLOW:
  case MO_MOVE:
  case MO_FILL:
    return 0;
  case MO_VECTOR:
    return 1;
  default:
    return op->op <= MO_FILL;
  }
}

/* A register that has what the program reads in R. */
static uint32_t read_now(Expand *e, uint32_t r) {
  Now now = value_of(e, r);
  if (now.has == BEFORE) {
    return r;
  }
  if (now.has == NAMED) {
    return now.name;
  }
  unsigned type = e->f->types[r];
  uint32_t to = machine_register(e->f, type);
  machine_op(e->f, MO_CONST, type, to, MACHINE_NONE, MACHINE_NONE)->value = now.number;
  return to;
}

static void rename_read(void *data, uint32_t *reg) {
  *reg = read_now(data, *reg);
}

/* Addresses become a part of the loads and stores. */
static int is_free(Expand *e, const MachineOp *op) {
  if (op->op == MO_CONST || op->op == MO_SYMBOL || op->op == MO_STACK) {
    return 1;
  }
  return op->op == MO_ADD && op->type == MT_I64 &&
         (value_of(e, op->a).has == NUMBER || value_of(e, op->b).has == NUMBER);
}

/* Does operation I. Returns 0 if it cannot be here. */
static int walk_operation(Expand *e, uint32_t i) {
  MachineOp op = e->code[i];
  Now now = {0};
  if (op.op == MO_NOTHING) {
    return 1;
  }
  if (!is_allowed(&op)) {
    return 0;
  }
  if (calculate(e, &op, &now.number)) {
    now.has = NUMBER;
    set(e, op.to, now, WRITTEN);
    return 1;
  }
  if (op.op == MO_COPY) {
    now = value_of(e, op.a);
    if (now.has == BEFORE) {
      now = (Now){.has = NAMED, .name = op.a};
    }
    set(e, op.to, now, WRITTEN);
    return 1;
  }
  /* What is the same everywhere is only there once. */
  int is_fixed = op.op == MO_CONST || op.op == MO_SYMBOL || op.op == MO_STACK;
  if (is_fixed && e->writes[op.to] == 1 && e->now[op.to].has == NAMED) {
    return 1;
  }
  if (!is_free(e, &op)) {
    e->written++;
    e->floats += op.op == MO_STORE ? op.type >= MT_F32 : e->f->types[op.to] >= MT_F32;
  }
  now = (Now){.has = NAMED, .name = op.to};
  if (e->writes_it) {
    e->f->line = op.line;
    machine_reads(e->f, &op, rename_read, e);
    if (op.to != MACHINE_NONE) {
      now.name = op.to = machine_register(e->f, e->f->types[op.to]);
    }
    *machine_op(e->f, MO_NOTHING, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
  }
  if (op.to != MACHINE_NONE) {
    set(e, e->code[i].to, now, WRITTEN);
  }
  return 1;
}

/* ---------- loops ---------- */

/* Where the program goes from block K, or V_NONE if that is not known. */
static uint32_t next_of(Expand *e, uint32_t k) {
  const MachineBlock *b = e->flow.blocks + k;
  const MachineOp *end = e->code + b->end - 1;
  if (end->op == MO_BRANCH && end->type < MT_F32) {
    Now test = value_of(e, end->a);
    return test.has == NUMBER ? e->flow.label_block[test.number ? end->b : end->c]
                              : V_NONE;
  }
  return b->next_count == 1 ? e->flow.edges[b->next] : V_NONE;
}

static int is_inside(const Expand *e, uint32_t block) {
  return e->loop[block] == e->head + 1;
}

/* Goes through the loop. Returns the block behind it, or V_NONE if it cannot tell. */
static uint32_t walk(Expand *e, int writes_it) {
  e->writes_it = writes_it;
  e->walked = e->written = e->floats = 0;
  uint32_t k = e->head;
  while (k != V_NONE && is_inside(e, k)) {
    const MachineBlock *b = e->flow.blocks + k;
    e->walked += b->end - b->first;
    if (e->walked > MOST_WALKED || e->written > MOST_FLOATS) {
      return V_NONE;
    }
    for (uint32_t i = b->first; i < b->end; i++) {
      if (!machine_ends(e->f, e->code + i) && !walk_operation(e, i)) {
        return V_NONE;
      }
    }
    k = next_of(e, k);
  }
  return k;
}

/* The only block outside of the loop with block HEAD that goes there, or V_NONE. */
static uint32_t entry_of(const Expand *e, uint32_t head) {
  const MachineFlow *flow = &e->flow;
  const MachineBlock *h = flow->blocks + head;
  uint32_t found = V_NONE;
  for (uint32_t k = 0; k < h->before_count; k++) {
    uint32_t from = flow->edges[h->before + k];
    if (flow->blocks[from].order && !machine_dominates(flow, head, from)) {
      if (found != V_NONE) {
        return V_NONE;
      }
      found = from;
    }
  }
  return found;
}

/* Marks the blocks of the loop that begins with block HEAD, if there is one. Returns
 * whether there is another loop in it. LIST has room for all edges. */
static int find_loop(Expand *e, uint32_t head, uint32_t *list) {
  const MachineFlow *flow = &e->flow;
  const MachineBlock *h = flow->blocks + head;
  uint32_t count = 0;
  if (e->loop[head] || (e->entry = entry_of(e, head)) == V_NONE) {
    return 0;
  }
  for (uint32_t k = 0; k < h->before_count; k++) {
    uint32_t from = flow->edges[h->before + k];
    if (flow->blocks[from].order && machine_dominates(flow, head, from)) {
      list[count++] = from;
    }
  }
  if (!count) {
    return 0;
  }
  int has_loop = 0;
  e->head = head;
  e->loop[head] = head + 1;
  while (count) {
    uint32_t block = list[--count];
    if (is_inside(e, block)) {
      continue;
    }
    e->loop[block] = head + 1;
    const MachineBlock *b = flow->blocks + block;
    for (uint32_t k = 0; k < b->before_count; k++) {
      uint32_t from = flow->edges[b->before + k];
      if (flow->blocks[from].order) {
        has_loop |= machine_dominates(flow, block, from);
        list[count++] = from;
      }
    }
  }
  return has_loop;
}

/* Whether the loop that `find_loop` marked goes. */
static int is_worth_it(Expand *e) {
  uint32_t behind = walk(e, 0);
  forget(e);
  if (behind == V_NONE ||
      e->written > (2 * e->floats > e->written ? MOST_FLOATS : MOST_WRITTEN) ||
      e->all + e->written > MOST_ALL) {
    return 0;
  }
  e->all += e->written;
  e->leaves[e->head] = behind + 1;
  return 1;
}

/* Finds the loops that go, outer ones first. */
static int choose(Expand *e) {
  uint32_t blocks = e->flow.count, edges = 0, any = 0;
  uint32_t *in_order = NEW(e->m, uint32_t, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    edges += e->flow.blocks[k].before_count;
    if (e->flow.blocks[k].order) {
      in_order[e->flow.blocks[k].order - 1] = k + 1;
    }
  }
  uint32_t *list = NEW(e->m, uint32_t, (size_t)edges + blocks + 1);
  for (uint32_t n = 0; n < blocks && in_order[n]; n++) {
    uint32_t head = in_order[n] - 1;
    if (find_loop(e, head, list) && is_worth_it(e)) {
      any = 1;
      continue;
    }
    /* One inside of it may still go. */
    for (uint32_t k = 0; e->loop[head] == head + 1 && k < blocks; k++) {
      e->loop[k] = e->loop[k] == head + 1 && k != head ? 0 : e->loop[k];
    }
    e->loop[head] = e->loop[head] == head + 1 ? 0 : e->loop[head];
  }
  return (int)any;
}

/* ---------- writing ---------- */

static void see_read(void *data, uint32_t *reg) {
  ((unsigned char *)data)[*reg] = 1;
}

/* Gives the registers what the loop leaves in them, if something behind it reads that.
 */
static void write_results(Expand *e) {
  MachineFunction *f = e->f;
  uint32_t count = 0;
  uint32_t *results = NEW(e->m, uint32_t, e->changed_count + (size_t)1);
  for (uint32_t k = 0; k < e->flow.count; k++) {
    for (uint32_t i = e->flow.blocks[k].first;
         i < e->flow.blocks[k].end && !is_inside(e, k); i++) {
      MachineOp op = e->code[i];
      machine_reads(f, &op, see_read, e->is_read);
    }
  }
  /* None of these registers may change before all of them are read. */
  for (uint32_t n = 0; n < e->changed_count; n++) {
    uint32_t r = e->changed[n];
    Now *now = e->now + r;
    if (e->is_changed[r] != WRITTEN || !e->is_read[r]) {
      continue;
    }
    results[count++] = r;
    if (now->has == NAMED && now->name < e->registers) {
      uint32_t to = machine_register(f, f->types[r]);
      machine_op(f, MO_COPY, f->types[r], to, now->name, MACHINE_NONE);
      now->name = to;
    }
  }
  for (uint32_t n = 0; n < count; n++) {
    uint32_t r = results[n];
    const Now *now = e->now + r;
    if (now->has == NUMBER) {
      machine_op(f, MO_CONST, f->types[r], r, MACHINE_NONE, MACHINE_NONE)->value =
          now->number;
    } else {
      machine_op(f, MO_COPY, f->types[r], r, now->name, MACHINE_NONE);
    }
  }
}

static void write_loop(Expand *e, uint32_t head, uint32_t behind) {
  e->head = head;
  e->entry = entry_of(e, head);
  e->f->line = e->code[e->flow.blocks[head].first].line;
  memset(e->is_read, 0, e->registers);
  if (walk(e, 1) == V_NONE) {
    zx_error("a loop has other turns the second time");
  }
  write_results(e);
  forget(e);
  machine_op(e->f, MO_JUMP, MT_VOID, MACHINE_NONE, behind, MACHINE_NONE);
}

static void rewrite(Expand *e) {
  MachineFunction *f = e->f;
  uint32_t count = (uint32_t)f->count, blocks = e->flow.count;
  size_t label_count = f->label_count;
  uint32_t *places = NEW(e->m, uint32_t, blocks + (size_t)1);
  uint32_t *behind = NEW(e->m, uint32_t, blocks + (size_t)1);
  for (uint32_t k = 0; k < blocks; k++) {
    if (e->leaves[k] && !behind[e->leaves[k] - 1]) {
      behind[e->leaves[k] - 1] = machine_label(f) + 1;
    }
  }
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    places[k] = (uint32_t)f->count;
    if (e->leaves[k]) {
      write_loop(e, k, behind[e->leaves[k] - 1] - 1);
      continue;
    }
    if (behind[k]) {
      machine_place(f, behind[k] - 1);
    }
    for (uint32_t i = e->flow.blocks[k].first; i < e->flow.blocks[k].end && !e->loop[k];
         i++) {
      *machine_op(f, MO_NOTHING, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) =
          e->code[i];
    }
  }
  for (size_t n = 0; n < label_count; n++) {
    uint32_t k = f->labels[n] < count ? e->flow.label_block[n] : V_NONE;
    f->labels[n] =
        k == V_NONE || (e->loop[k] && !e->leaves[k]) ? MACHINE_NONE : places[k];
  }
}

/* Returns whether it changed F. */
int machine_expand(MachineMemory *m, MachineFunction *f) {
  MachineMemory mark = *m;
  Expand e = {.m = m, .f = f, .code = f->code};
  machine_flow(m, f, &e.flow);
  e.registers = f->register_count;
  e.writes = NEW(m, uint32_t, e.registers + (size_t)1);
  e.last = NEW(m, uint32_t, e.registers + (size_t)1);
  e.now = NEW(m, Now, e.registers + (size_t)1);
  e.changed = NEW(m, uint32_t, e.registers + (size_t)1);
  e.is_changed = NEW(m, unsigned char, e.registers + (size_t)1);
  e.is_read = NEW(m, unsigned char, e.registers + (size_t)1);
  e.loop = NEW(m, uint32_t, e.flow.count + (size_t)1);
  e.leaves = NEW(m, uint32_t, e.flow.count + (size_t)1);
  int fine = 1;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      fine = 0;
    }
    if (op->to != MACHINE_NONE) {
      e.writes[op->to]++;
      e.last[op->to] = i;
    }
    if (op->op == MO_OVERFLOW) {
      e.writes[op->c] += 2;
    }
  }
  int any = fine && choose(&e);
  if (any) {
    MachineOp *old = f->code;
    rewrite(&e);
    free(old);
  }
  machine_back(m, mark);
  return any;
}
