/* Lets a loop do four turns at once if each of them goes on until its floats say so:
 *
 *   for (int x = 0; x < width; x++) {
 *     double r = 0, i = 0;
 *     int n = 0;
 *     while (n < 200 && r * r + i * i < 4) { ...; n++; }
 *     total += n;
 *   }
 *
 * Such an inner loop mostly waits, because each float needs the one before it. In front
 * of the loop goes a copy in which four turns share that time, two in each vector, as
 * long as all of them go on. When the first one ends, every turn does the rest alone,
 * from the test that ended it. What comes behind the inner loop is done turn by turn in
 * the old order. Every float comes from the same ones in the same order as before. If
 * there are too few registers, only two turns share the time.
 *
 * All integers of the inner loop have to be the same in the four turns, such as N. The
 * old loop does the last turns, one at least, so that every register has its number. */
#include "turns.h"

enum {
  LANES = 4, /* at most */
  VECTORS = LANES / 2,
  MOST_BLOCKS = 8,  /* of the inner loop, and in front of it */
  MOST_INNER = 48,  /* operations of the inner loop, which is there six times */
  MOST_AROUND = 64, /* of what is in front of it and behind it */
  MOST_OPERATIONS = MOST_INNER + MOST_AROUND + 1,
  MOST_GUARDS = 4,
  LEAST_FLOATS = 4,      /* calculations of the inner loop that are worth it */
  PROCESSOR_FLOATS = 13, /* registers that are free for them */
  /* The new loop stops if the turns share too little: it has START points, pays COST
   * for each few turns, and gets one whenever all of them have gone on. */
  START = 256,
  COST = 2,
  ALL_BYTES = 0xffff
};

/* Where an operation is. The bits say where a register is written. */
enum { FRONT = 1, INNER = 2, BEHIND = 4 };

typedef struct {
  unsigned char written;  /* FRONT and so on */
  unsigned char varies;   /* The turns have different numbers in it in FRONT. */
  unsigned char is_there; /* This turn has written it by now. */
  unsigned char is_late;  /* The inner loop may end before it is written. */
  unsigned char is_read;  /* BEHIND reads what the parts before it wrote. */
  uint32_t reads;         /* by the operations of the loop */
  uint32_t names[LANES];  /* for each turn alone */
  uint32_t wide[VECTORS]; /* for all: two vectors, or an integer in the first */
} Register;

typedef struct {
  MachineFunction *f;
  const MachineOp *code; /* of the function, before anything changed */
  MachineFlow flow;
  uint32_t *writes, *last; /* operations of the function that write each register */
  uint32_t *reads;         /* and how many read it */
  Register *registers;
  /* One loop: */
  uint32_t blocks[MOST_BLOCKS], block_count; /* of the inner loop, from its first on */
  uint32_t front[MOST_BLOCKS], front_count;  /* in front of it, the last one first */
  uint32_t behind, head, top; /* TOP is HEAD if the test is there, or V_NONE. */
  const MachineOp *guards[MOST_GUARDS]; /* skip the inner loop, the last one first */
  uint32_t guard_count;
  uint32_t ops[MOST_OPERATIONS], count;
  uint32_t first, end; /* the inner loop in OPS */
  uint32_t split;      /* its comparison of floats in OPS */
  uint32_t vectors, lanes;
  uint32_t points;  /* register */
  uint32_t *inside; /* each register: the last of OPS that writes it plus one */
  MachineCounter counter;
  uint32_t signs, sizes; /* vectors for MO_NEG and MO_ABS, or MACHINE_NONE */
} Lanes;

static const MachineOp *op_at(const Lanes *l, uint32_t k) {
  return l->code + l->ops[k];
}

static Register *written_by(const Lanes *l, uint32_t k) {
  uint32_t to = op_at(l, k)->to;
  return to == MACHINE_NONE ? NULL : l->registers + to;
}

/* ---------- blocks ---------- */

static int is_in(const uint32_t *list, uint32_t count, uint32_t block) {
  for (uint32_t k = 0; k < count; k++) {
    if (list[k] == block) {
      return 1;
    }
  }
  return 0;
}

/* The only block outside of the inner loop that goes to its first block. */
static uint32_t outside_of(const Lanes *l, uint32_t entry, uint32_t latch) {
  const MachineBlock *b = l->flow.blocks + entry;
  uint32_t x = l->flow.edges[b->before], y = l->flow.edges[b->before + 1];
  return x == latch ? y : y == latch ? x : V_NONE;
}

/* Finds the inner loop that begins with block ENTRY: one block after the other, which
 * all leave it, if they do, for the same one. */
static int find_inner(Lanes *l, uint32_t entry) {
  const MachineFlow *flow = &l->flow;
  l->block_count = 0;
  l->behind = V_NONE;
  if (!flow->blocks[entry].order || flow->blocks[entry].before_count != 2) {
    return 0;
  }
  uint32_t latch = V_NONE;
  for (uint32_t k = 0; k < 2; k++) {
    uint32_t from = flow->edges[flow->blocks[entry].before + k];
    if (flow->blocks[from].order && machine_dominates(flow, entry, from)) {
      if (latch != V_NONE) {
        return 0;
      }
      latch = from;
    }
  }
  /* From the last block back to the first */
  uint32_t back[MOST_BLOCKS], count = 0;
  for (uint32_t block = latch; block != V_NONE;
       block = flow->edges[flow->blocks[block].before]) {
    if (count == MOST_BLOCKS ||
        (block != entry && flow->blocks[block].before_count != 1)) {
      return 0;
    }
    back[count++] = block;
    if (block == entry) {
      break;
    }
  }
  if (latch == V_NONE) {
    return 0;
  }
  while (count) {
    l->blocks[l->block_count++] = back[--count];
  }
  for (uint32_t k = 0; k < l->block_count; k++) {
    const MachineBlock *b = flow->blocks + l->blocks[k];
    uint32_t next = l->blocks[k + 1 < l->block_count ? k + 1 : 0], leaves = 0;
    for (uint32_t e = 0; e < b->next_count; e++) {
      uint32_t to = flow->edges[b->next + e];
      if (to == next) {
        continue;
      }
      leaves++;
      if (is_in(l->blocks, l->block_count, to) ||
          (l->behind != V_NONE && l->behind != to)) {
        return 0;
      }
      l->behind = to;
    }
    if (b->next_count > 2 || b->next_count != leaves + 1 ||
        (leaves && !branch_of(l->code, flow, l->blocks[k]))) {
      return 0;
    }
  }
  return l->behind != V_NONE;
}

/* Finds the loop around it, whose only other blocks are in front of the inner loop and
 * one behind it, and perhaps one with the test. */
static int find_outer(Lanes *l) {
  const MachineFlow *flow = &l->flow;
  const MachineBlock *behind = flow->blocks + l->behind;
  uint32_t entry = l->blocks[0], exits = 0;
  const MachineOp *end = branch_of(l->code, flow, l->behind);
  l->top = V_NONE;
  if (end) {
    l->head = flow->label_block[end->b];
    if (flow->label_block[end->c] == l->head) {
      return 0;
    }
  } else if (behind->next_count == 1) {
    l->head = l->top = flow->edges[behind->next];
    if (!branch_of(l->code, flow, l->top)) {
      return 0;
    }
  } else {
    return 0;
  }
  if (!machine_dominates(flow, l->head, entry) ||
      is_in(l->blocks, l->block_count, l->head)) {
    return 0;
  }
  l->front_count = 0;
  l->guard_count = 0;
  uint32_t block = outside_of(l, entry, l->blocks[l->block_count - 1]), to = entry;
  for (;;) {
    if (block == V_NONE || !flow->blocks[block].order ||
        l->front_count == MOST_BLOCKS) {
      return 0;
    }
    const MachineBlock *b = flow->blocks + block;
    if (block == l->top) {
      if (l->front_count == 0 || b->next_count != 2) {
        return 0;
      }
      break;
    }
    if (b->next_count == 2) {
      const MachineOp *branch = branch_of(l->code, flow, block);
      if (l->guard_count == MOST_GUARDS || !branch ||
          (flow->label_block[branch->b] == to
               ? flow->label_block[branch->c]
               : flow->label_block[branch->b]) != l->behind) {
        return 0;
      }
      l->guards[l->guard_count++] = branch;
    } else if (b->next_count != 1) {
      return 0;
    }
    l->front[l->front_count++] = block;
    if (block == l->head) {
      break;
    }
    if (b->before_count != 1) {
      return 0;
    }
    to = block;
    block = flow->edges[b->before];
  }
  for (uint32_t k = 0; k < l->block_count; k++) {
    exits += flow->blocks[l->blocks[k]].next_count - 1;
  }
  return behind->before_count == exits + l->guard_count;
}

static int add_block(Lanes *l, uint32_t block) {
  const MachineBlock *b = l->flow.blocks + block;
  for (uint32_t i = b->first; i < b->end; i++) {
    if (l->code[i].op == MO_NOTHING || l->code[i].op == MO_JUMP) {
      continue;
    }
    if (l->count == MOST_OPERATIONS) {
      return 0;
    }
    l->ops[l->count++] = i;
  }
  return 1;
}

/* ---------- what the operations do ---------- */

typedef struct {
  Lanes *l;
  int part;
  int is_fine, varies, has_floats;
} Reading;

typedef struct {
  uint32_t reg;
  int found;
} Search;

static void look(void *data, uint32_t *reg) {
  Search *search = data;
  search->found |= *reg == search->reg;
}

/* What this turn has not written yet comes from outside, or from the turn before. */
static void see_read(void *data, uint32_t *reg) {
  Reading *s = data;
  Lanes *l = s->l;
  Register *r = l->registers + *reg;
  r->reads++;
  s->has_floats |= l->f->types[*reg] >= MT_F32;
  if (*reg == l->counter.turn) {
    s->varies = 1;
  } else if (r->is_there) {
    s->varies |= r->varies;
    r->is_read |= s->part == BEHIND;
    s->is_fine &= s->part != BEHIND || !r->is_late;
  } else if (r->written) {
    s->is_fine &= s->part == BEHIND && r->written == BEHIND;
  }
}

static int is_float_test(const MachineOp *op) {
  return op->op == MO_COMPARE && op->type == MT_F64;
}

/* Whether the operation of the inner loop can be done on vectors, or on an integer
 * that is the same in all turns. */
static int is_possible(const Lanes *l, const MachineOp *op, const Reading *s) {
  if (op->op == MO_BRANCH) {
    return !s->has_floats &&
           (!s->varies || (l->split != V_NONE && op->a == op_at(l, l->split)->to));
  }
  if (!is_plain(op) || op->op == MO_LOAD || op->op == MO_STORE || op->op == MO_VECTOR ||
      op->to == MACHINE_NONE) {
    return 0;
  }
  unsigned type = l->f->types[op->to];
  if (type < MT_F32) {
    return is_float_test(op) ||
           (!s->has_floats && !s->varies && !l->registers[op->to].varies);
  }
  if (type != MT_F64) {
    return 0;
  }
  switch (op->op) {
  case MO_CONVERT:
    return !s->has_floats && !s->varies &&
           (op->kind == MV_SIGNED || op->kind == MV_UNSIGNED);
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_DIV:
  case MO_SQRT:
  case MO_NEG:
  case MO_ABS:
  case MO_COPY:
  case MO_CONST:
    return 1;
  default:
    return 0;
  }
}

/* A turn can get behind the inner loop from operation AT: what comes after that has
 * no number then. */
static void note_late(Lanes *l, uint32_t at) {
  for (uint32_t k = at; k < l->end; k++) {
    Register *r = written_by(l, k);
    if (r && !r->is_there) {
      r->is_late = 1;
    }
  }
}

static int op_is_guard(const Lanes *l, uint32_t k) {
  for (uint32_t n = 0; n < l->guard_count; n++) {
    if (op_at(l, k) == l->guards[n]) {
      return 1;
    }
  }
  return 0;
}

/* Whether nothing happens if OP is done for a turn that does not need it. */
static int is_harmless(const MachineOp *op) {
  return op->op != MO_LOAD && op->op != MO_VECTOR &&
         (op->type >= MT_F32 || op->op < MO_DIV || op->op > MO_UREM);
}

/* Whether no turn loads in front of the inner loop what another one may have stored
 * behind it. */
static int are_free(const Lanes *l) {
  for (uint32_t k = l->end; k < l->count; k++) {
    for (uint32_t n = 0; n < l->first && op_at(l, k)->op == MO_STORE; n++) {
      if (op_at(l, n)->op == MO_LOAD && !are_apart(op_at(l, n), op_at(l, k))) {
        return 0;
      }
    }
  }
  return 1;
}

/* How long the next float waits for OP, compared with an addition. */
static int weight_of(const MachineFunction *f, const MachineOp *op) {
  if (op->to == MACHINE_NONE || f->types[op->to] != MT_F64) {
    return 0;
  }
  return op->op == MO_DIV || op->op == MO_SQRT ? 4
                                               : op->op >= MO_ADD && op->op <= MO_MUL;
}

/* Looks at the operations in the order in which a turn does them. */
static int check_operations(Lanes *l) {
  MachineFunction *f = l->f;
  int floats = 0, is_guarded = 0;
  l->split = V_NONE;
  for (uint32_t k = 0; k < l->count; k++) {
    Register *r = written_by(l, k);
    if (r) {
      r->written |= k < l->first ? FRONT : k < l->end ? INNER : BEHIND;
    }
  }
  for (uint32_t k = 0; k < l->count; k++) {
    MachineOp op = *op_at(l, k);
    Reading s = {.l = l,
                 .part = k < l->first ? FRONT
                         : k < l->end ? INNER
                                      : BEHIND,
                 .is_fine = 1};
    machine_reads(f, &op, see_read, &s);
    if (!s.is_fine || (op.op != MO_BRANCH && !is_plain(&op))) {
      return 0;
    }
    Register *r = written_by(l, k);
    if (is_guarded && s.part == FRONT && (!is_harmless(&op) || (r && r->is_there))) {
      return 0;
    }
    if (op.op == MO_BRANCH && (s.part == INNER || op_is_guard(l, k))) {
      note_late(l, k);
      is_guarded = 1;
    }
    if (s.part == INNER) {
      if (!is_possible(l, &op, &s)) {
        return 0;
      }
      if (is_float_test(&op)) {
        if (l->split != V_NONE || l->reads[op.to] != 1) {
          return 0;
        }
        l->split = k;
      }
      floats += weight_of(f, &op);
    } else {
      if (s.part == FRONT && op.op == MO_STORE) {
        return 0;
      }
    }
    if (r) {
      r->varies |= s.varies || op.op == MO_LOAD;
      r->is_there = 1;
    }
  }
  /* The branch of the comparison is the end of its block. */
  uint32_t branch = l->split;
  while (branch != V_NONE && branch < l->end && op_at(l, branch)->op != MO_BRANCH) {
    branch++;
  }
  return l->split != V_NONE && branch < l->end &&
         op_at(l, branch)->a == op_at(l, l->split)->to && floats >= LEAST_FLOATS &&
         are_free(l);
}

/* Nothing outside of the loop may read what a turn may not have written. */
static int check_results(const Lanes *l) {
  for (uint32_t k = 0; k < l->end; k++) {
    const Register *r = written_by(l, k);
    if (r && r->is_late && l->reads[op_at(l, k)->to] != r->reads) {
      return 0;
    }
  }
  return 1;
}

static int check_counter(Lanes *l) {
  uint32_t order[MOST_OPERATIONS], count = 0, top = 0;
  if (l->top != V_NONE) { /* The test is at the end for machine_counter. */
    const MachineBlock *b = l->flow.blocks + l->top;
    while (top < l->count && l->ops[top] >= b->first && l->ops[top] < b->end) {
      top++;
    }
  }
  for (uint32_t k = 0; k < l->count; k++) {
    order[count++] = l->ops[(k + top) % l->count];
  }
  for (uint32_t k = 0; k < count; k++) {
    uint32_t to = l->code[order[k]].to;
    if (to != MACHINE_NONE) {
      l->inside[to] = k + 1;
    }
  }
  MachineTurns turns = {.f = l->f,
                        .code = l->code,
                        .ops = order,
                        .count = count,
                        .inside = l->inside,
                        .writes = l->writes,
                        .last = l->last};
  int fine =
      l->code[order[count - 1]].op == MO_BRANCH && machine_counter(&turns, &l->counter);
  uint32_t changes = 0;
  for (uint32_t k = 0; k < count; k++) {
    uint32_t to = l->code[order[k]].to;
    changes += to == l->counter.turn;
    if (to != MACHINE_NONE) {
      l->inside[to] = 0;
    }
    if (fine && to == l->counter.bound) {
      fine = l->writes[to] == 1 && l->code[order[k]].op == MO_CONST;
    }
  }
  return fine && changes == 1;
}

static void clear(void *data, uint32_t *reg) {
  ((Register *)data)[*reg] = (Register){0};
}

/* Forgets the loop. */
static void forget(Lanes *l) {
  for (uint32_t k = 0; k < l->count; k++) {
    MachineOp op = *op_at(l, k);
    machine_reads(l->f, &op, clear, l->registers);
    if (op.to != MACHINE_NONE) {
      clear(l->registers, &op.to);
    }
  }
  l->count = 0;
}

/* Whether K is the first operation of the inner loop that writes its register. */
static int is_first(const Lanes *l, uint32_t k) {
  uint32_t n = l->first;
  while (op_at(l, n)->to != op_at(l, k)->to) {
    n++;
  }
  return n == k;
}

/* Whether the inner loop, or what is behind it, reads what REG has at operation FROM
 * of it. */
static int is_needed(const Lanes *l, uint32_t reg, uint32_t from) {
  Search search = {reg, 0};
  for (uint32_t n = 0, k = from; n < l->end - l->first; n++) {
    MachineOp op = *op_at(l, k);
    machine_reads(l->f, &op, look, &search);
    if (search.found || (op.op == MO_BRANCH && l->registers[reg].is_read)) {
      return 1;
    }
    if (op.to == reg) {
      return 0;
    }
    k = k + 1 < l->end ? k + 1 : l->first;
  }
  return 0;
}

/* How many floats that the inner loop writes a turn needs at once. The others can wait
 * in memory, because no calculation waits for them. */
static uint32_t count_floats(const Lanes *l) {
  uint32_t most = 0;
  for (uint32_t at = l->first; at < l->end; at++) {
    uint32_t count = 0;
    for (uint32_t k = l->first; k < l->end; k++) {
      uint32_t to = op_at(l, k)->to;
      count += to != MACHINE_NONE && l->f->types[to] == MT_F64 && is_first(l, k) &&
               is_needed(l, to, at);
    }
    most = count > most ? count : most;
  }
  return most;
}

/* Finds out about the loops whose inner one begins with block ENTRY. */
static int study(Lanes *l, uint32_t entry) {
  l->count = 0;
  if (!find_inner(l, entry) || !find_outer(l)) {
    return 0;
  }
  int fine = l->top == V_NONE || add_block(l, l->top);
  for (uint32_t k = l->front_count; k-- > 0 && fine;) {
    fine = add_block(l, l->front[k]);
  }
  l->first = l->count;
  for (uint32_t k = 0; k < l->block_count && fine; k++) {
    fine = add_block(l, l->blocks[k]);
  }
  l->end = l->count;
  fine = fine && add_block(l, l->behind) && l->end - l->first <= MOST_INNER &&
         l->count - (l->end - l->first) <= MOST_AROUND && check_counter(l) &&
         check_operations(l) && check_results(l);
  if (!fine) {
    forget(l);
    return 0;
  }
  l->vectors = VECTORS * count_floats(l) <= PROCESSOR_FLOATS ? VECTORS : 1;
  l->lanes = 2 * l->vectors;
  return 1;
}

/* ---------- writing ---------- */

/* What stands for REG in turn LANE, alone. */
static uint32_t alone(const Lanes *l, uint32_t reg, uint32_t lane, int part) {
  const Register *r = l->registers + reg;
  if (reg == l->counter.turn ? part != BEHIND : (r->written & (FRONT | INNER)) != 0) {
    return r->names[lane];
  }
  return reg;
}

typedef struct {
  const Lanes *l;
  uint32_t lane;
  int part;
} Naming;

static void rename_alone(void *data, uint32_t *reg) {
  const Naming *n = data;
  *reg = alone(n->l, *reg, n->lane, n->part);
}

static void rename_shared(void *data, uint32_t *reg) {
  const Lanes *l = data;
  const Register *r = l->registers + *reg;
  *reg = r->written & INNER ? r->wide[0] : alone(l, *reg, 0, INNER);
}

static void put(MachineFunction *f, MachineOp op) {
  *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
}

static void copy_alone(Lanes *l, uint32_t k, uint32_t lane, int part) {
  MachineOp op = *op_at(l, k);
  Naming naming = {l, lane, part};
  machine_reads(l->f, &op, rename_alone, &naming);
  if (op.to != MACHINE_NONE) {
    op.to = alone(l, op.to, lane, part);
  }
  put(l->f, op);
}

static void vector_to(MachineFunction *f, uint32_t to, unsigned kind, uint32_t a,
                      uint32_t b) {
  machine_op(f, MO_VECTOR, MT_V128, to, a, b)->kind = (unsigned char)kind;
}

static uint32_t vector(MachineFunction *f, unsigned kind, uint32_t a, uint32_t b) {
  uint32_t to = machine_register(f, MT_V128);
  vector_to(f, to, kind, a, b);
  return to;
}

static void jump(MachineFunction *f, uint32_t label) {
  machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, label, MACHINE_NONE);
}

/* Calls VISIT for each register once that the inner loop writes. */
typedef void Visit(Lanes *, uint32_t reg, uint32_t data);

static void each_written(Lanes *l, Visit *visit, uint32_t data) {
  for (uint32_t k = l->first; k < l->end; k++) {
    uint32_t to = op_at(l, k)->to;
    if (to != MACHINE_NONE && is_first(l, k)) {
      visit(l, to, data);
    }
  }
}

/* Names what the turns write. What is the same in all of them has one name, unless one
 * that is alone changes it. */
static void name_registers(Lanes *l) {
  MachineFunction *f = l->f;
  for (uint32_t lane = 0; lane < l->lanes; lane++) {
    l->registers[l->counter.turn].names[lane] =
        machine_register(f, f->types[l->counter.turn]);
  }
  for (uint32_t k = 0; k < l->count; k++) {
    Register *r = written_by(l, k);
    if (!r || r->names[0] || !(r->written & (FRONT | INNER))) {
      continue;
    }
    unsigned type = f->types[op_at(l, k)->to];
    for (uint32_t lane = 0; lane < l->lanes; lane++) {
      r->names[lane] = lane && !r->varies && r->written == FRONT
                           ? r->names[0]
                           : machine_register(f, type);
    }
    if (r->written & INNER) {
      r->wide[0] = machine_register(f, type == MT_F64 ? MT_V128 : type);
      r->wide[1] = type == MT_F64 ? machine_register(f, MT_V128) : r->wide[0];
    }
  }
}

/* Vectors of a float that the inner loop reads and does not write. IN_FRONT says
 * whether it is one from outside of both loops. */
static void write_vectors(Lanes *l, int is_outside) {
  MachineFunction *f = l->f;
  for (uint32_t k = l->first; k < l->end; k++) {
    const MachineOp *op = op_at(l, k);
    uint32_t used[2] = {op->a, op->b};
    for (int n = 0; n < 2 && has_operands(op); n++) {
      Register *r = used[n] == MACHINE_NONE ? NULL : l->registers + used[n];
      if (!r || f->types[used[n]] != MT_F64 || (r->written & INNER) || r->wide[0] ||
          is_outside == ((r->written & FRONT) != 0)) {
        continue;
      }
      for (uint32_t v = 0; v < l->vectors; v++) {
        r->wide[v] =
            r->varies ? vector(f, MX_PAIR_F64, r->names[2 * v], r->names[2 * v + 1])
            : v       ? r->wide[0]
                : vector(f, MX_SET1_F64, alone(l, used[n], 0, INNER), MACHINE_NONE);
      }
    }
  }
}

/* Gives the inner loop what the operations in front of it have written to REG. */
static void begin_register(Lanes *l, uint32_t reg, uint32_t data) {
  const Register *r = l->registers + reg;
  (void)data;
  if (!(r->written & FRONT) || !is_needed(l, reg, l->first)) {
    return;
  }
  if (l->f->types[reg] < MT_F32) {
    machine_op(l->f, MO_COPY, l->f->types[reg], r->wide[0], r->names[0], MACHINE_NONE);
    return;
  }
  for (uint32_t v = 0; v < l->vectors; v++) {
    vector_to(l->f, r->wide[v], MX_PAIR_F64, r->names[2 * v], r->names[2 * v + 1]);
  }
}

/* Gives every turn its own REG for operation AT, or for what is behind the inner loop
 * if that is V_NONE. */
static void part_register(Lanes *l, uint32_t reg, uint32_t at) {
  MachineFunction *f = l->f;
  const Register *r = l->registers + reg;
  if (at == V_NONE ? !r->is_read : !is_needed(l, reg, at)) {
    return;
  }
  for (uint32_t lane = 0; lane < l->lanes; lane++) {
    if (f->types[reg] < MT_F32) {
      machine_op(f, MO_COPY, f->types[reg], r->names[lane], r->wide[0], MACHINE_NONE);
      continue;
    }
    uint32_t from = r->wide[lane / 2];
    if (lane % 2) {
      from = vector(f, MX_HIGH_F64, from, from);
    }
    machine_op(f, MO_VECTOR, MT_V128, r->names[lane], from, MACHINE_NONE)->kind =
        MX_FIRST_F64;
  }
}

/* Whether the inner loop goes on if the branch at K reads something else than 0. */
static int goes_on_if(const Lanes *l, uint32_t k) {
  uint32_t to = l->flow.label_block[op_at(l, k)->b];
  return is_in(l->blocks, l->block_count, to);
}

/* Goes to label OTHERWISE unless all turns go on. */
static void write_split(Lanes *l, uint32_t otherwise) {
  /* cmppd: equal, less, less or equal, not equal */
  static const unsigned char how[] = {
      [MC_EQ] = 0, [MC_NE] = 4, [MC_LT] = 1, [MC_LE] = 2, [MC_GT] = 1, [MC_GE] = 2};
  MachineFunction *f = l->f;
  const MachineOp *op = op_at(l, l->split);
  uint32_t branch = l->split, all = MACHINE_NONE;
  while (op_at(l, branch)->op != MO_BRANCH) {
    branch++;
  }
  int goes_on = goes_on_if(l, branch), swaps = op->kind == MC_GT || op->kind == MC_GE;
  for (uint32_t v = 0; v < l->vectors; v++) {
    uint32_t a = l->registers[op->a].wide[v], b = l->registers[op->b].wide[v];
    uint32_t is = vector(f, MX_COMPARE_F64, swaps ? b : a, swaps ? a : b);
    f->code[f->count - 1].value = how[op->kind];
    all = v ? vector(f, goes_on ? MX_AND : MX_OR, all, is) : is;
  }
  uint32_t mask = machine_register(f, MT_I32);
  machine_op(f, MO_VECTOR, MT_V128, mask, all, MACHINE_NONE)->kind = MX_MASK_8;
  need(f, MC_EQ, MT_I32, mask, number(f, MT_I32, goes_on ? ALL_BYTES : 0), otherwise);
}

/* Does an operation of the inner loop for all turns. */
static void copy_wide(Lanes *l, uint32_t k) {
  MachineFunction *f = l->f;
  MachineOp op = *op_at(l, k);
  if (f->types[op.to] < MT_F32) {
    machine_reads(f, &op, rename_shared, l);
    op.to = l->registers[op.to].wide[0];
    put(f, op);
    return;
  }
  const uint32_t *to = l->registers[op.to].wide;
  if (op.op == MO_CONST || op.op == MO_CONVERT) {
    machine_reads(f, &op, rename_shared, l);
    op.to = machine_register(f, MT_F64);
    put(f, op);
    vector_to(f, to[0], MX_SET1_F64, op.to, MACHINE_NONE);
    if (l->vectors > 1) {
      machine_op(f, MO_COPY, MT_V128, to[1], to[0], MACHINE_NONE);
    }
    return;
  }
  const uint32_t *a = l->registers[op.a].wide;
  for (uint32_t v = 0; v < l->vectors; v++) {
    if (op.op == MO_COPY) {
      machine_op(f, MO_COPY, MT_V128, to[v], a[v], MACHINE_NONE);
    } else if (op.op == MO_SQRT) {
      vector_to(f, to[v], MX_SQRT_F64, a[v], MACHINE_NONE);
    } else if (op.op == MO_NEG) {
      vector_to(f, to[v], MX_XOR, a[v], l->signs);
    } else if (op.op == MO_ABS) {
      vector_to(f, to[v], MX_AND, a[v], l->sizes);
    } else {
      vector_to(f, to[v], (unsigned)(MX_ADD_F64 + (op.op - MO_ADD)), a[v],
                l->registers[op.b].wide[v]);
    }
  }
}

/* The inner loop for all turns. It ends at SPLIT if one of them ends there, or at DONE
 * if all of them do. */
static void write_wide(Lanes *l, uint32_t split, uint32_t done) {
  MachineFunction *f = l->f;
  uint32_t start = machine_label(f), test = op_at(l, l->split)->to;
  machine_place(f, start);
  for (uint32_t k = l->first; k < l->end; k++) {
    MachineOp op = *op_at(l, k);
    f->line = op.line;
    if (k == l->split) {
      write_split(l, split);
    } else if (op.op != MO_BRANCH) {
      copy_wide(l, k);
    } else if (op.a != test) {
      uint32_t on = machine_label(f);
      int goes_on = goes_on_if(l, k);
      rename_shared(l, &op.a);
      op.b = goes_on ? on : done;
      op.c = goes_on ? done : on;
      put(f, op);
      machine_place(f, on);
    }
  }
  machine_op(f, MO_ADD, MT_I64, l->points, l->points, number(f, MT_I64, 1));
  jump(f, start);
}

/* The rest of the inner loop for one turn, which begins at label RESUME before the
 * comparison or at START, and ends at label END. */
static void write_alone(Lanes *l, uint32_t lane, uint32_t start, uint32_t resume,
                        uint32_t end) {
  MachineFunction *f = l->f;
  machine_place(f, start);
  for (uint32_t k = l->first; k < l->end; k++) {
    if (k == l->split) {
      machine_place(f, resume);
    }
    MachineOp op = *op_at(l, k);
    if (op.op != MO_BRANCH) {
      copy_alone(l, k, lane, INNER);
      continue;
    }
    uint32_t on = machine_label(f);
    int goes_on = goes_on_if(l, k);
    op.a = alone(l, op.a, lane, INNER);
    op.b = goes_on ? on : end;
    op.c = goes_on ? end : on;
    put(f, op);
    machine_place(f, on);
  }
  jump(f, start);
}

/* Goes to OTHERWISE if turn LANE skips the inner loop. */
static void write_guards(Lanes *l, uint32_t lane, uint32_t otherwise) {
  for (uint32_t n = l->guard_count; n-- > 0;) {
    MachineOp op = *l->guards[n];
    uint32_t on = machine_label(l->f);
    int skips = l->flow.label_block[op.b] == l->behind;
    op.a = alone(l, op.a, lane, INNER);
    op.b = skips ? otherwise : on;
    op.c = skips ? on : otherwise;
    put(l->f, op);
    machine_place(l->f, on);
  }
}

/* Masks for the signs, in front of the loop. */
static void write_masks(Lanes *l) {
  MachineFunction *f = l->f;
  l->signs = l->sizes = MACHINE_NONE;
  for (uint32_t k = l->first; k < l->end; k++) {
    const MachineOp *op = op_at(l, k);
    if (op->op == MO_NEG && f->types[op->to] == MT_F64 && l->signs == MACHINE_NONE) {
      l->signs = vector(f, MX_SET1_64, number(f, MT_I64, INT64_MIN), MACHINE_NONE);
    }
    if (op->op == MO_ABS && f->types[op->to] == MT_F64 && l->sizes == MACHINE_NONE) {
      l->sizes = vector(f, MX_SET1_64, number(f, MT_I64, INT64_MAX), MACHINE_NONE);
    }
  }
}

static void write_new(void *data, uint32_t entry, uint32_t old, uint32_t leave) {
  Lanes *l = data;
  MachineFunction *f = l->f;
  (void)leave;
  if (!study(l, entry)) {
    zx_error("a loop looks different the second time");
  }
  const MachineCounter *c = &l->counter;
  unsigned type = f->types[c->turn];
  const Register *turn = l->registers + c->turn;
  name_registers(l);
  uint32_t bound = l->registers[c->bound].written
                       ? number(f, type, l->code[l->last[c->bound]].value)
                       : c->bound;
  need(f, c->compare, type, c->turn, bound, old);
  need(f, MC_UGT, type, calculated(f, MO_SUB, type, bound, c->turn),
       number(f, type, l->lanes), old);
  write_masks(l);
  write_vectors(l, 1);
  uint32_t head = machine_label(f), split = machine_label(f), done = machine_label(f);
  uint32_t behind = machine_label(f), enter[LANES + 1], start[LANES], resume[LANES];
  for (uint32_t lane = 0; lane < l->lanes; lane++) {
    enter[lane] = machine_label(f);
    start[lane] = machine_label(f);
    resume[lane] = machine_label(f);
  }
  enter[l->lanes] = behind;
  l->points = number(f, MT_I64, START);
  machine_place(f, head);
  machine_op(f, MO_SUB, MT_I64, l->points, l->points, number(f, MT_I64, COST));
  machine_op(f, MO_COPY, type, turn->names[0], c->turn, MACHINE_NONE);
  for (uint32_t lane = 1; lane < l->lanes; lane++) {
    machine_op(f, MO_ADD, type, turn->names[lane], c->turn, number(f, type, lane));
  }
  for (uint32_t k = 0; k < l->first; k++) {
    const Register *r = written_by(l, k);
    for (uint32_t lane = 0; r && lane < l->lanes; lane++) {
      if (!lane || r->names[lane] != r->names[0]) {
        copy_alone(l, k, lane, FRONT);
      }
    }
  }
  /* 1 if the turns begin alone, because one of them skips the inner loop */
  uint32_t begins = l->guard_count ? machine_register(f, MT_I32) : MACHINE_NONE;
  if (l->guard_count) {
    machine_op(f, MO_CONST, MT_I32, begins, MACHINE_NONE, MACHINE_NONE)->value = 1;
    for (uint32_t lane = 0; lane < l->lanes; lane++) {
      write_guards(l, lane, enter[0]);
    }
  }
  write_vectors(l, 0);
  each_written(l, begin_register, 0);
  write_wide(l, split, done);
  machine_place(f, done);
  each_written(l, part_register, V_NONE);
  jump(f, behind);
  machine_place(f, split);
  each_written(l, part_register, l->split);
  if (l->guard_count) {
    machine_op(f, MO_CONST, MT_I32, begins, MACHINE_NONE, MACHINE_NONE)->value = 0;
  }
  jump(f, resume[0]);
  for (uint32_t lane = 0; lane < l->lanes; lane++) {
    machine_place(f, enter[lane]);
    if (l->guard_count) {
      uint32_t first = machine_label(f);
      machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, begins, first)->c = resume[lane];
      machine_place(f, first);
      write_guards(l, lane, enter[lane + 1]);
    } else {
      jump(f, resume[lane]);
    }
    write_alone(l, lane, start[lane], resume[lane], enter[lane + 1]);
  }
  machine_place(f, behind);
  for (uint32_t lane = 0; lane < l->lanes; lane++) {
    for (uint32_t k = l->end; k < l->count; k++) {
      if (op_at(l, k)->op != MO_BRANCH) {
        copy_alone(l, k, lane, BEHIND);
      }
    }
  }
  need(f, MC_GE, MT_I64, l->points, number(f, MT_I64, 0), old);
  uint32_t flag = machine_register(f, MT_I32), end = machine_label(f);
  machine_op(f, MO_COMPARE, type, flag, calculated(f, MO_SUB, type, bound, c->turn),
             number(f, type, l->lanes))
      ->kind = MC_UGT;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, head)->c = end;
  machine_place(f, end);
  forget(l);
}

/* ---------- the function ---------- */

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether F compares floats, and nothing in it returns twice. */
static int is_possible_in(const MachineFunction *f) {
  int any = 0;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    any |= is_float_test(op);
  }
  return any;
}

int machine_lanes(MachineMemory *m, MachineFunction *f) {
  if (!is_possible_in(f)) {
    return 0;
  }
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Lanes *l = NEW(m, Lanes, 1);
  l->f = f;
  l->code = f->code;
  machine_flow(m, f, &l->flow);
  l->writes = NEW(m, uint32_t, registers);
  l->last = NEW(m, uint32_t, registers);
  l->reads = NEW(m, uint32_t, registers);
  l->inside = NEW(m, uint32_t, registers);
  l->registers = NEW(m, Register, registers);
  for (uint32_t i = 0; i < f->count; i++) {
    MachineOp op = f->code[i];
    machine_reads(f, &op, count_read, l->reads);
    if (op.to != MACHINE_NONE) {
      l->writes[op.to]++;
      l->last[op.to] = i;
    }
    if (op.op == MO_OVERFLOW) {
      l->writes[op.c] += 2;
    }
  }
  MachineInsertion *news = NEW(m, MachineInsertion, l->flow.count + (size_t)1);
  int any = 0;
  for (uint32_t b = 0; b < l->flow.count; b++) {
    if (study(l, b)) {
      news[l->head] = (MachineInsertion){1, l->behind, b};
      any = 1;
      forget(l);
    }
  }
  if (any) {
    machine_insert(m, f, &l->flow, news, write_new, l);
  }
  machine_back(m, mark);
  return any;
}
