/* Lets the outermost of three loops do two of its turns at once:
 *
 *   for (int i = 0; i < n; i++)
 *     for (int k = 0; k < m; k++)
 *       for (int j = 0; j < l; j++) c[i][j] += a[i][k] * b[k][j];
 *
 * In front of it goes a copy whose innermost loop works on two rows of C:
 *
 *   c[i][j] += a[i][k] * b[k][j];
 *   c[i + 1][j] += a[i + 1][k] * b[k][j];
 *
 * so the program goes through B, the largest of them, half as often. jam.c comes next
 * and does several turns of K side by side with both rows. Every float comes from the
 * same ones in the same order as before.
 *
 * What turn I + 1 does is now in between what turn I does, so neither may touch what
 * the other one writes. For each two turns the program finds the first and the last
 * byte of every array that they touch and compares them. For that, an address has to be
 * a sum of products in which each counter of the inner loops occurs at most once: it is
 * lowest and highest where they are at their first or last number. If two ranges
 * overlap, or an index does not fit in its type, the old loop does all turns that are
 * left. The accesses of the new one have a number, see MachineOp.apart, so that jam.c
 * and vectors.c need no tests of their own. */
#include "turns.h"

enum {
  TURNS = 2,
  BOTH = TURNS,          /* instead of the number of a turn */
  MOST_OPERATIONS = 160, /* of all three loops */
  MOST_BLOCKS = 16,
  MOST_LOOPS = 6,    /* and one that is none */
  MOST_INNER = 40,   /* operations of the innermost loop */
  MOST_GROUPS = 10,  /* of accesses with the same register for their address */
  MOST_TESTS = 16,   /* of two ranges */
  MOST_FACTORS = 10, /* registers for floats, if jam.c does two turns */
  LEAST_MIDDLE = 8,  /* turns that are worth the tests */
  LEAST_INNER = 16,
  MOST_NUMBER = 255 /* in MachineOp.apart */
};

/* Where an operation of the outermost loop is: around the middle one or in it. */
typedef enum { FRONT, MIDDLE, BEHIND } Part;

/* Loops by number. The others are in front of the middle one and have none in them. */
enum { NO_LOOP, MIDDLE_LOOP, INNER_LOOP, OTHER_LOOPS };

/* What an integer depends on: the turn of the middle loop, and that of the innermost
 * loop or another one that the operation is in. */
enum { ON_MIDDLE = 1, ON_OWN = 2, CORNERS = 4 };

typedef struct {
  uint32_t from, end;     /* its operations */
  MachineCounter counter; /* with their numbers in Rows.ops */
  uint32_t start;         /* the operation that gives the counter its first number */
  uint32_t least;         /* turns */
  uint32_t first, last;   /* registers in front with its first and last number, i64 */
} Loop;

/* An integer that the program can calculate again in front. */
typedef struct {
  unsigned char known;
  unsigned char depends;
  uint64_t size; /* It is no further from 0 before it is cut to its type. */
} Fact;

/* A register of the function. */
typedef struct {
  uint32_t writes, reads; /* by the operations of the loops */
  uint32_t from;          /* the last of them that writes it plus one */
  unsigned char differs;  /* Each of both turns needs one of its own. */
  unsigned char loop;     /* that it counts the turns of */
  unsigned char is_named;
  uint32_t names[TURNS]; /* in the new loop */
} Register;

/* Loads and stores with the same register for their address. */
typedef struct {
  uint32_t at; /* the first one */
  uint32_t address;
  Part part;
  uint32_t loop;
  int64_t low, high; /* bytes from the address on, and below */
  uint32_t object;   /* the symbol or stack object it is in plus one, or 0 */
  unsigned char is_symbol, is_load, is_store;
  unsigned char is_mixed; /* of several types */
  unsigned char is_made[TURNS + 1];
  uint32_t lowest[TURNS + 1], highest[TURNS + 1]; /* registers in front */
} Group;

/* These may not overlap. */
typedef struct {
  uint32_t group[2], turn[2];
} Test;

typedef struct {
  const MachineUnit *u;
  MachineFunction *f;
  const MachineOp *code; /* the operations of the function before */
  MachineFlow flow;
  uint32_t *writes, *last, *reads; /* of each register in the function */
  uint32_t *inside;                /* MachineTurns.inside, for one loop at a time */
  Register *registers;
  uint32_t numbers; /* that the accesses have so far */

  /* Three loops: */
  uint32_t head, latch; /* the first and the last block */
  MachineNest middle;
  MachineCounter counter; /* of the outermost loop */
  uint32_t block_first[MOST_BLOCKS + 1];
  uint32_t ops[MOST_OPERATIONS], count; /* all but jumps */
  Loop loops[MOST_LOOPS];
  uint32_t loop_count;
  uint32_t skips; /* what decides whether the middle loop runs, or MACHINE_NONE */
  int skips_if;
  uint32_t skips_at; /* the operation that reads it */
  int escapes;       /* Something behind the loops needs what they calculate. */
  /* Each operation: */
  unsigned char part[MOST_OPERATIONS], loop[MOST_OPERATIONS];
  unsigned char differs[MOST_OPERATIONS];
  unsigned char group[MOST_OPERATIONS]; /* plus one */
  Fact facts[MOST_OPERATIONS];
  uint32_t again[MOST_OPERATIONS][TURNS];          /* its result in front plus one */
  uint32_t exact[MOST_OPERATIONS][TURNS][CORNERS]; /* the same as an exact i64 */
  Group groups[MOST_GROUPS];
  uint32_t group_count;
  Test tests[MOST_TESTS];
  uint32_t test_count;
} Rows;

static const MachineOp *op_at(const Rows *r, uint32_t k) {
  return r->code + r->ops[k];
}

static uint32_t block_end(const Rows *r, uint32_t block) {
  return r->block_first[block + 1 - r->head];
}

static uint32_t block_start(const Rows *r, uint32_t block) {
  return r->block_first[block - r->head];
}

static const MachineOp *ends_with(const Rows *r, uint32_t block) {
  return branch_of(r->code, &r->flow, block);
}

/* ---------- which loops ---------- */

static int add_loop(Rows *r, uint32_t number, uint32_t first, uint32_t last) {
  uint32_t from = block_start(r, first), end = block_end(r, last);
  r->loops[number] = (Loop){.from = from, .end = end, .least = 1};
  for (uint32_t k = from; k < end; k++) {
    if (r->loop[k] != (number == INNER_LOOP ? MIDDLE_LOOP : NO_LOOP)) {
      return 0;
    }
    r->loop[k] = (unsigned char)number;
  }
  return 1;
}

/* Finds a loop in front of the middle one that goes back from block LAST: one block, or
 * one with its test behind it, where it begins. */
static int add_other_loop(Rows *r, uint32_t last) {
  const MachineFlow *flow = &r->flow;
  uint32_t first = flow->label_block[ends_with(r, last)->b];
  if (first < r->head || first > last || last - first > 1 ||
      flow->label_block[ends_with(r, last)->c] != last + 1 ||
      flow->blocks[last].before_count != 2 || r->loop_count == MOST_LOOPS) {
    return 0;
  }
  if (first != last) {
    if (flow->blocks[first].before_count != 1 || ends_with(r, first) ||
        flow->edges[flow->blocks[first].next] != last) {
      return 0;
    }
    for (uint32_t k = block_start(r, last); k < block_end(r, last); k++) {
      if (op_at(r, k)->op == MO_LOAD || op_at(r, k)->op == MO_STORE) {
        return 0;
      }
    }
  }
  return add_loop(r, r->loop_count++, first, last);
}

/* Whether nothing goes into the loops but to their first block, or out of them but from
 * the last one, and all blocks are used. */
static int is_closed(const Rows *r) {
  const MachineFlow *flow = &r->flow;
  for (uint32_t b = r->head; b <= r->latch; b++) {
    const MachineBlock *block = flow->blocks + b;
    if (!block->order) {
      return 0;
    }
    for (uint32_t e = 0; b != r->head && e < block->before_count; e++) {
      uint32_t from = flow->edges[block->before + e];
      if (from < r->head || from > r->latch) {
        return 0;
      }
    }
    for (uint32_t e = 0; b != r->latch && e < block->next_count; e++) {
      uint32_t to = flow->edges[block->next + e];
      if (to <= r->head || to > r->latch) {
        return 0;
      }
    }
  }
  return 1;
}

/* Finds the blocks around the innermost loop, which is only block INNER. In front of
 * the middle loop is one path, with small loops on it, whose end may skip that loop. */
static int find_blocks(Rows *r, uint32_t inner) {
  const MachineFlow *flow = &r->flow;
  if (!machine_nest(r->code, flow, inner, &r->middle)) {
    return 0;
  }
  const MachineNest *m = &r->middle;
  r->latch = flow->label_block[ends_with(r, m->latch)->c];
  const MachineOp *back = ends_with(r, r->latch);
  if (!back) {
    return 0;
  }
  r->head = flow->label_block[back->b];
  if (r->head >= m->head || m->enter > m->head + 1 || inner != m->enter + 1 ||
      m->latch != inner + 1 || r->latch != m->latch + 1 ||
      r->latch - r->head >= MOST_BLOCKS || !is_closed(r) ||
      flow->label_block[back->c] == r->head) {
    return 0;
  }
  r->count = 0;
  r->loop_count = OTHER_LOOPS;
  r->skips = MACHINE_NONE;
  for (uint32_t b = r->head; b <= r->latch; b++) {
    const MachineBlock *block = flow->blocks + b;
    r->block_first[b - r->head] = r->count;
    for (uint32_t i = block->first; i < block->end; i++) {
      if (r->code[i].op == MO_JUMP) {
        continue;
      }
      if (r->count == MOST_OPERATIONS) {
        return 0;
      }
      r->loop[r->count] = NO_LOOP;
      r->part[r->count] = b < m->head ? FRONT : b < r->latch ? MIDDLE : BEHIND;
      r->ops[r->count++] = i;
    }
  }
  r->block_first[r->latch + 1 - r->head] = r->count;
  if (!add_loop(r, MIDDLE_LOOP, m->head, m->latch) ||
      !add_loop(r, INNER_LOOP, inner, inner)) {
    return 0;
  }
  r->loops[MIDDLE_LOOP].least = LEAST_MIDDLE;
  r->loops[INNER_LOOP].least = LEAST_INNER;
  for (uint32_t b = r->head; b < m->head; b++) {
    const MachineOp *end = ends_with(r, b);
    if (!end) {
      continue;
    }
    uint32_t yes = flow->label_block[end->b], no = flow->label_block[end->c];
    if (yes <= b) {
      if (!add_other_loop(r, b)) {
        return 0;
      }
    } else if (r->skips == MACHINE_NONE && b + 2 >= m->head &&
               ((yes == b + 1 && no == r->latch) || (no == b + 1 && yes == r->latch))) {
      r->skips = end->a;
      r->skips_if = yes == r->latch;
      r->skips_at = block_end(r, b) - 1;
    } else {
      return 0;
    }
  }
  /* A block may only jump to the test behind a loop that begins right after it. */
  for (uint32_t b = r->head; b < m->head; b++) {
    uint32_t to = flow->edges[flow->blocks[b].next];
    const MachineOp *test = to < m->head ? ends_with(r, to) : NULL;
    if (!ends_with(r, b) && to != b + 1 &&
        (to < b || !test || flow->label_block[test->b] != b + 1)) {
      return 0;
    }
  }
  return flow->blocks[m->head].before_count == 2 &&
         flow->blocks[r->latch].before_count == (r->skips == MACHINE_NONE ? 1u : 2u);
}

/* ---------- the registers ---------- */

static void count_read(void *data, uint32_t *reg) {
  ((Register *)data)[*reg].reads++;
}

static int note_registers(Rows *r) {
  int fine = 1;
  for (uint32_t k = 0; k < r->count; k++) {
    MachineOp op = *op_at(r, k);
    fine &= op.op == MO_BRANCH || is_plain(&op);
    machine_reads(r->f, &op, count_read, r->registers);
    if (op.to != MACHINE_NONE) {
      r->registers[op.to].writes++;
      r->registers[op.to].from = k + 1;
    }
  }
  return fine;
}

static void forget_register(void *data, uint32_t *reg) {
  ((Register *)data)[*reg] = (Register){0};
}

static void forget(Rows *r) {
  for (uint32_t k = 0; k < r->count; k++) {
    MachineOp op = *op_at(r, k);
    machine_reads(r->f, &op, forget_register, r->registers);
    if (op.to != MACHINE_NONE) {
      r->registers[op.to] = (Register){0};
    }
  }
}

/* Finds the counter of the loop of operations FROM to END. */
static int find_counter(Rows *r, uint32_t from, uint32_t end, MachineCounter *c) {
  MachineTurns turns = {.f = r->f,
                        .code = r->code,
                        .ops = r->ops + from,
                        .count = end - from,
                        .inside = r->inside,
                        .writes = r->writes,
                        .last = r->last};
  for (uint32_t k = from; k < end; k++) {
    if (op_at(r, k)->to != MACHINE_NONE) {
      r->inside[op_at(r, k)->to] = k - from + 1;
    }
  }
  int found = machine_counter(&turns, c);
  for (uint32_t k = from; k < end; k++) {
    if (op_at(r, k)->to != MACHINE_NONE) {
      r->inside[op_at(r, k)->to] = 0;
    }
  }
  c->advance += from;
  c->written += from;
  c->test += from;
  return found && (c->next == c->turn || r->registers[c->next].writes == 1);
}

/* Finds all counters, and where those of the inner loops get their first number: in the
 * loop around theirs, right in front of it. The new loop has a test of its own, so
 * nothing else may need the result of the old one. */
static int find_counters(Rows *r) {
  uint32_t behind = block_start(r, r->latch);
  const MachineCounter *outer = &r->counter;
  if (!find_counter(r, 0, r->count, &r->counter) || outer->advance < behind ||
      outer->written < behind || outer->test < behind ||
      r->registers[outer->turn].writes != 1 ||
      r->registers[op_at(r, outer->test)->to].reads != 1) {
    return 0;
  }
  for (uint32_t n = MIDDLE_LOOP; n < r->loop_count; n++) {
    Loop *loop = r->loops + n;
    MachineCounter *c = &loop->counter;
    uint32_t around = n == INNER_LOOP ? MIDDLE_LOOP : NO_LOOP;
    if (!find_counter(r, loop->from, loop->end, c) ||
        r->registers[c->turn].writes != 2 || r->registers[c->turn].loop) {
      return 0;
    }
    r->registers[c->turn].loop = (unsigned char)n;
    loop->start = MACHINE_NONE;
    for (uint32_t k = 0; k < loop->from; k++) {
      if (op_at(r, k)->to == c->turn && r->loop[k] == around) {
        loop->start = k;
      }
    }
    if (loop->start == MACHINE_NONE) {
      return 0;
    }
  }
  return !r->registers[outer->turn].loop;
}

typedef struct {
  uint32_t reg;
  int found;
} Search;

static void look(void *data, uint32_t *reg) {
  Search *search = data;
  search->found |= *reg == search->reg;
}

static int reads_register(const Rows *r, uint32_t k, uint32_t reg) {
  MachineOp op = *op_at(r, k);
  Search search = {reg, 0};
  machine_reads(r->f, &op, look, &search);
  return search.found;
}

/* Whether something may read REG before a turn of the outermost loop writes it. */
static int comes_from_before(const Rows *r, uint32_t reg) {
  uint32_t seen = 1, waiting = 1;
  while (waiting) {
    uint32_t n = 0;
    while (!(waiting >> n & 1)) {
      n++;
    }
    waiting &= waiting - 1;
    uint32_t b = r->head + n, k = block_start(r, b);
    int is_written = 0;
    for (; k < block_end(r, b) && !is_written; k++) {
      if (reads_register(r, k, reg)) {
        return 1;
      }
      is_written = op_at(r, k)->to == reg;
    }
    if (is_written) {
      continue;
    }
    if (b == r->latch) {
      if (r->reads[reg] != r->registers[reg].reads) {
        return 1;
      }
      continue;
    }
    const MachineBlock *block = r->flow.blocks + b;
    for (uint32_t e = 0; e < block->next_count; e++) {
      uint32_t bit = 1u << (r->flow.edges[block->next + e] - r->head);
      waiting |= bit & ~seen;
      seen |= bit;
    }
  }
  return 0;
}

static int is_independent(Rows *r) {
  r->escapes = 0;
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to == MACHINE_NONE || to == r->counter.turn) {
      continue;
    }
    r->escapes |= r->reads[to] != r->registers[to].reads;
    if (r->registers[to].from == k + 1 && comes_from_before(r, to)) {
      return 0;
    }
  }
  return 1;
}

typedef struct {
  const Register *registers;
  int differs;
} Difference;

static void read_difference(void *data, uint32_t *reg) {
  Difference *difference = data;
  difference->differs |= difference->registers[*reg].differs;
}

/* Whether operation K has to be done for each turn whatever it reads. What the middle
 * loop loads from one place is the same for both, as nothing writes there. The turns do
 * the parts around it one after another, and turn 1 still reads what the middle loop
 * gave when turn 0 is already behind it. */
static int is_for_each(const Rows *r, uint32_t k) {
  const MachineOp *op = op_at(r, k);
  return op->op == MO_STORE || (op->op == MO_LOAD && r->part[k] != MIDDLE) ||
         (r->part[k] == BEHIND && op->to != MACHINE_NONE &&
          r->registers[op->to].writes > 1);
}

/* Finds what is not the same in both turns. */
static void find_differences(Rows *r) {
  r->registers[r->counter.turn].differs = 1;
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t k = 0; k < r->count; k++) {
      MachineOp op = *op_at(r, k);
      Difference difference = {r->registers, is_for_each(r, k)};
      machine_reads(r->f, &op, read_difference, &difference);
      if (op.to != MACHINE_NONE) {
        difference.differs |= r->registers[op.to].differs;
        changed |= difference.differs && !r->registers[op.to].differs;
        r->registers[op.to].differs = difference.differs != 0;
      }
      changed |= difference.differs && !r->differs[k];
      r->differs[k] = difference.differs != 0;
    }
  }
}

/* ---------- integers in front ---------- */

static int is_in(const Rows *r, uint32_t loop, uint32_t k) {
  return k >= r->loops[loop].from && k < r->loops[loop].end;
}

/* The size of an i32, also of an unsigned one. Those of an i64 do not matter. */
#define NARROW (UINT64_C(1) << 32)
#define MOST_SIZE ((uint64_t)INT64_MAX)

/* What operation K reads in REG. */
static Fact fact_of(const Rows *r, uint32_t k, uint32_t reg) {
  const Register *known = r->registers + reg;
  const Fact plain = {.known = 1, .size = NARROW / 2};
  if (r->f->types[reg] > MT_I64) {
    return (Fact){0};
  }
  if (reg == r->counter.turn || !known->writes) {
    return plain;
  }
  if (known->loop) {
    int is_unsigned = r->loops[known->loop].counter.compare == MC_ULT;
    return is_in(r, known->loop, k)
               ? (Fact){1, known->loop == MIDDLE_LOOP ? ON_MIDDLE : ON_OWN,
                        is_unsigned ? NARROW : NARROW / 2}
               : (Fact){0};
  }
  if (known->writes != 1 || known->from > k) {
    return (Fact){0};
  }
  uint32_t from = known->from - 1;
  Fact fact = r->facts[from];
  if ((fact.depends & ON_OWN && r->loop[from] != r->loop[k]) ||
      (fact.depends & ON_MIDDLE && r->part[k] != MIDDLE)) {
    return (Fact){0}; /* of the last turn of a loop that is over */
  }
  return fact;
}

/* The number that REG is in operation K, if it is one. */
static int constant_in(const Rows *r, uint32_t reg, int64_t *value) {
  const Register *known = r->registers + reg;
  const MachineOp *op =
      known->writes == 1 ? op_at(r, known->from - 1)
      : !known->writes && r->writes[reg] == 1 && reg >= r->f->parameter_count
          ? r->code + r->last[reg]
          : NULL;
  if (!op || op->op != MO_CONST) {
    return 0;
  }
  *value = machine_number(op);
  return 1;
}

/* Whether and how the integer that operation K gives depends on the counters. */
static Fact follow(const Rows *r, uint32_t k) {
  const MachineOp *op = op_at(r, k);
  if (op->to == MACHINE_NONE || r->f->types[op->to] > MT_I64 || !is_simple(op) ||
      (has_operands(op) && op->type > MT_I64)) {
    return (Fact){0};
  }
  Fact a = {.known = 1, .size = NARROW / 2}, b = a;
  if (has_operands(op) && op->a != MACHINE_NONE) {
    a = fact_of(r, k, op->a);
  }
  if (has_operands(op) && op->b != MACHINE_NONE) {
    b = fact_of(r, k, op->b);
  }
  if (!a.known || !b.known) {
    return (Fact){0};
  }
  Fact made = {1, a.depends | b.depends, NARROW / 2};
  if (!made.depends) {
    return made;
  }
  int64_t count = 0;
  switch (op->op) {
  case MO_COPY:
    made.size = a.size;
    break;
  case MO_ADD:
  case MO_SUB:
    made.size = a.size + b.size;
    break;
  case MO_SHL:
    if (b.depends || !constant_in(r, op->b, &count) || count < 0 || count > 20) {
      return (Fact){0};
    }
    b.size = UINT64_C(1) << count;
    /* fall through */
  case MO_MUL:
    if (a.depends & b.depends) {
      return (Fact){0};
    }
    made.size = a.size > MOST_SIZE / b.size ? MOST_SIZE + 1 : a.size * b.size;
    break;
  case MO_CONVERT:
    if (op->type != MT_I32 || op->result != MT_I64 || op->kind > MV_ZERO) {
      return (Fact){0};
    }
    break;
  default:
    return (Fact){0};
  }
  /* An i64 is an address or nearly one. At all corners it is one that the program
   * really uses, and so is everything between. */
  if (r->f->types[op->to] == MT_I64) {
    made.size = NARROW / 2;
  }
  return made.size > MOST_SIZE ? (Fact){0} : made;
}

/* Whether REG is the same in all turns, as operation K reads it. */
static int is_fixed_in(const Rows *r, uint32_t k, uint32_t reg) {
  Fact fact = fact_of(r, k, reg);
  return fact.known && !fact.depends && !r->registers[reg].differs;
}

/* Whether the program knows in front how often each loop runs, and both turns do the
 * same in the middle one. */
static int has_known_turns(Rows *r) {
  for (uint32_t k = 0; k < r->count; k++) {
    r->facts[k] = follow(r, k);
    if (op_at(r, k)->op == MO_BRANCH && r->part[k] == MIDDLE && r->differs[k]) {
      return 0;
    }
  }
  if (!is_fixed_in(r, r->counter.test, r->counter.bound) ||
      (r->skips != MACHINE_NONE && !is_fixed_in(r, r->skips_at, r->skips)) ||
      (r->middle.skips != MACHINE_NONE &&
       !is_fixed_in(r, block_end(r, r->middle.head) - 1, r->middle.skips))) {
    return 0;
  }
  for (uint32_t n = MIDDLE_LOOP; n < r->loop_count; n++) {
    const Loop *loop = r->loops + n;
    const MachineOp *start = op_at(r, loop->start);
    int64_t first, bound;
    if (!r->facts[loop->start].known || r->facts[loop->start].depends ||
        r->differs[loop->start] ||
        !is_fixed_in(r, loop->counter.test, loop->counter.bound)) {
      return 0;
    }
    if (start->op == MO_CONST && constant_in(r, loop->counter.bound, &bound)) {
      first = machine_number(start);
      if (!machine_compare(loop->counter.compare, start->type, first, bound) ||
          (uint64_t)bound - (uint64_t)first < loop->least) {
        return 0;
      }
    }
  }
  return 1;
}

/* ---------- what the turns touch ---------- */

static int add_access(Rows *r, uint32_t k) {
  const MachineOp *op = op_at(r, k);
  if (!fact_of(r, k, op->a).known || op->value > 1 << 20 || op->value < -(1 << 20)) {
    return 0;
  }
  uint32_t n = 0;
  while (n < r->group_count &&
         (r->groups[n].address != op->a || r->groups[n].part != (Part)r->part[k] ||
          r->groups[n].loop != r->loop[k])) {
    n++;
  }
  if (n == MOST_GROUPS) {
    return 0;
  }
  Group *g = r->groups + n;
  int64_t end = op->value + machine_bytes(op);
  if (n == r->group_count) {
    MachineTurns turns = {
        .f = r->f, .code = r->code, .writes = r->writes, .last = r->last};
    r->group_count++;
    *g = (Group){.at = k,
                 .address = op->a,
                 .part = r->part[k],
                 .loop = r->loop[k],
                 .low = op->value,
                 .high = end};
    g->object = machine_base(&turns, op->a, &g->is_symbol);
  }
  const MachineOp *first = op_at(r, g->at);
  g->is_mixed |= op->aliases || first->aliases || first->type != op->type ||
                 machine_bytes(first) != machine_bytes(op);
  g->low = op->value < g->low ? op->value : g->low;
  g->high = end > g->high ? end : g->high;
  g->is_store |= op->op == MO_STORE;
  g->is_load |= op->op == MO_LOAD;
  r->group[k] = (unsigned char)(n + 1);
  return 1;
}

static int is_defined(const Rows *r, const Group *g) {
  return !g->is_symbol || r->u->symbols[g->object - 1].place != MD_UNDEFINED;
}

/* Whether the types or the names of two arrays tell that they never overlap. */
static int never_meet(const Rows *r, const Group *a, const Group *b) {
  return (!a->is_mixed && !b->is_mixed &&
          are_apart(op_at(r, a->at), op_at(r, b->at))) ||
         (a->object && b->object &&
          (a->is_symbol != b->is_symbol ||
           (a->object != b->object && (is_defined(r, a) || is_defined(r, b)))));
}

static int add_test(Rows *r, uint32_t a, uint32_t of_a, uint32_t b, uint32_t of_b) {
  if (r->test_count == MOST_TESTS) {
    return 0;
  }
  r->tests[r->test_count++] = (Test){{a, b}, {of_a, of_b}};
  return 1;
}

/* Finds the ranges that may not overlap. Those of the middle loop may not even in one
 * turn, for jam.c and vectors.c. */
static int find_tests(Rows *r) {
  r->group_count = r->test_count = 0;
  for (uint32_t k = 0; k < r->count; k++) {
    const MachineOp *op = op_at(r, k);
    r->group[k] = 0;
    if ((op->op == MO_LOAD || op->op == MO_STORE) && !add_access(r, k)) {
      return 0;
    }
  }
  for (uint32_t a = 0; a < r->group_count; a++) {
    const Group *x = r->groups + a;
    if (x->part == MIDDLE && x->is_store &&
        (!r->registers[x->address].differs || !add_test(r, a, 0, a, 1))) {
      return 0;
    }
    for (uint32_t b = 0; b < r->group_count; b++) {
      const Group *y = r->groups + b;
      int is_middle = x->part == MIDDLE && y->part == MIDDLE;
      /* Turn 1 does Y, but turn 0 does X later. */
      if ((is_middle ? a >= b : y->part >= x->part) || (!x->is_store && !y->is_store) ||
          never_meet(r, x, y)) {
        continue;
      }
      if (!add_test(r, a, is_middle ? BOTH : 0, b, is_middle ? BOTH : 1)) {
        return 0;
      }
    }
  }
  return 1;
}

/* ---------- whether it is worth it ---------- */

typedef struct {
  const Rows *r;
  uint32_t at, seen[3 * MOST_INNER], count, factors;
  int is_sum;
} Pressure;

static void count_factor(void *data, uint32_t *reg) {
  Pressure *p = data;
  const Rows *r = p->r;
  const Register *known = r->registers + *reg;
  uint32_t from = known->from - 1;
  if (known->writes && known->loop != INNER_LOOP && is_in(r, INNER_LOOP, from)) {
    p->is_sum |= from >= p->at;
    return;
  }
  for (uint32_t n = 0; n < p->count; n++) {
    if (p->seen[n] == *reg) {
      return;
    }
  }
  if (r->f->types[*reg] >= MT_F32) {
    p->seen[p->count++] = *reg;
    p->factors += known->differs ? 2 * TURNS : 2;
  }
}

/* Whether the innermost loop adds floats to a row that is the same in all turns of the
 * middle one, so that jam.c can do several of those, and reads another row that both
 * turns share. */
static int is_worth_it(const Rows *r) {
  const Loop *inner = r->loops + INNER_LOOP;
  Pressure pressure = {.r = r};
  int shares = 0, adds = 0;
  if (inner->end - inner->from > MOST_INNER) {
    return 0;
  }
  for (uint32_t k = inner->from; k < inner->end; k++) {
    MachineOp op = *op_at(r, k);
    pressure.at = k;
    machine_reads(r->f, &op, count_factor, &pressure);
    shares |= op.op == MO_LOAD && op.type >= MT_F32 && !r->differs[k] &&
              fact_of(r, k, op.a).depends & ON_OWN;
  }
  for (uint32_t n = 0; n < r->group_count; n++) {
    const Group *g = r->groups + n;
    const MachineOp *op = op_at(r, g->at);
    if (g->loop == INNER_LOOP && g->is_store) {
      adds |= g->is_load && op->type >= MT_F32;
      if (fact_of(r, g->at, g->address).depends != ON_OWN) {
        return 0;
      }
    }
  }
  return shares && adds && !pressure.is_sum && pressure.factors <= MOST_FACTORS;
}

static int study(Rows *r, uint32_t inner) {
  if (!find_blocks(r, inner)) {
    return 0;
  }
  memset(r->differs, 0, sizeof r->differs);
  if (note_registers(r) && find_counters(r) && is_independent(r)) {
    find_differences(r);
    if (has_known_turns(r) && find_tests(r) && is_worth_it(r)) {
      return 1;
    }
  }
  forget(r);
  return 0;
}

/* ---------- in front of two turns ---------- */

static uint32_t name_of(const Rows *r, uint32_t reg, uint32_t turn) {
  return r->registers[reg].is_named ? r->registers[reg].names[turn] : reg;
}

static uint32_t calculate_again(Rows *r, uint32_t k, uint32_t turn);

/* What REG is in turn TURN, which no counter of an inner loop changes. */
static uint32_t in_front(Rows *r, uint32_t reg, uint32_t turn) {
  const Register *known = r->registers + reg;
  return reg == r->counter.turn ? known->names[turn]
         : !known->writes       ? reg
                                : calculate_again(r, known->from - 1, turn);
}

static uint32_t calculate_again(Rows *r, uint32_t k, uint32_t turn) {
  uint32_t *made = &r->again[k][r->differs[k] ? turn : 0];
  if (!*made) {
    MachineOp op = *op_at(r, k);
    if (has_operands(&op)) {
      op.a = op.a == MACHINE_NONE ? op.a : in_front(r, op.a, turn);
      op.b = op.b == MACHINE_NONE ? op.b : in_front(r, op.b, turn);
    }
    op.to = machine_register(r->f, r->f->types[op.to]);
    *machine_op(r->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    *made = op.to + 1;
  }
  return *made - 1;
}

static uint32_t widened(Rows *r, uint32_t reg, unsigned kind) {
  return r->f->types[reg] == MT_I32 ? converted(r->f, kind, MT_I64, reg) : reg;
}

static unsigned kind_of(const MachineCounter *c) {
  return c->compare == MC_ULT ? MV_ZERO : MV_SIGN;
}

static uint32_t exactly(Rows *r, uint32_t k, uint32_t turn, uint32_t corner,
                        uint32_t old);

/* What operation K reads in REG at a corner, as an i64 that is not cut to its type:
 * where the loops of CORNER, bits of ON_, are in their last turn and the others in
 * their first one. */
static uint32_t exact_operand(Rows *r, uint32_t k, uint32_t reg, uint32_t turn,
                              uint32_t corner, uint32_t old) {
  const Register *known = r->registers + reg;
  if (known->loop) {
    const Loop *loop = r->loops + known->loop;
    return corner & (known->loop == MIDDLE_LOOP ? ON_MIDDLE : ON_OWN) ? loop->last
                                                                      : loop->first;
  }
  return fact_of(r, k, reg).depends ? exactly(r, known->from - 1, turn, corner, old)
                                    : widened(r, in_front(r, reg, turn), MV_SIGN);
}

/* The same for the result of operation K. Goes to OLD if an index does not fit. */
static uint32_t exactly(Rows *r, uint32_t k, uint32_t turn, uint32_t corner,
                        uint32_t old) {
  MachineFunction *f = r->f;
  const MachineOp *op = op_at(r, k);
  uint32_t *made = &r->exact[k][r->differs[k] ? turn : 0][corner & r->facts[k].depends];
  if (*made) {
    return *made - 1;
  }
  uint32_t a = exact_operand(r, k, op->a, turn, corner, old), to = a;
  if (op->op == MO_CONVERT) {
    uint32_t loop = r->registers[op->a].loop;
    if (!loop || op->kind != kind_of(&r->loops[loop].counter)) {
      uint32_t cut = converted(f, op->kind, MT_I64, converted(f, MV_WRAP, MT_I32, a));
      need(f, MC_EQ, MT_I64, a, cut, old);
    }
  } else if (op->op == MO_SHL) {
    int64_t count = 0;
    constant_in(r, op->b, &count);
    to = calculated(f, MO_SHL, MT_I64, a, number(f, MT_I32, count));
  } else if (op->op != MO_COPY) {
    uint32_t b = exact_operand(r, k, op->b, turn, corner, old);
    to = calculated(f, op->op, MT_I64, a, b);
  }
  *made = to + 1;
  return to;
}

/* The lower address of A and B, or the higher one. */
static uint32_t choose(MachineFunction *f, unsigned kind, uint32_t a, uint32_t b) {
  uint32_t flag = machine_register(f, MT_I32), to = machine_register(f, MT_I64);
  machine_op(f, MO_COMPARE, MT_I64, flag, a, b)->kind = (unsigned char)kind;
  machine_op(f, MO_SELECT, MT_I64, to, flag, a)->c = b;
  return to;
}

/* Finds what the accesses of G touch in turn TURN, or in both. */
static void find_range(Rows *r, Group *g, uint32_t turn, uint32_t old) {
  MachineFunction *f = r->f;
  if (g->is_made[turn]) {
    return;
  }
  uint32_t low = MACHINE_NONE, high = MACHINE_NONE;
  if (turn == BOTH) {
    find_range(r, g, 0, old);
    find_range(r, g, 1, old);
    low = g->lowest[0];
    high = g->highest[0];
    if (r->registers[g->address].differs) {
      low = choose(f, MC_ULT, low, g->lowest[1]);
      high = choose(f, MC_UGT, high, g->highest[1]);
    }
  } else if (turn && !r->registers[g->address].differs) {
    find_range(r, g, 0, old);
    low = g->lowest[0];
    high = g->highest[0];
  } else {
    uint32_t depends = fact_of(r, g->at, g->address).depends;
    for (uint32_t corner = 0; corner < CORNERS; corner++) {
      if (corner & ~depends) {
        continue;
      }
      uint32_t at = exact_operand(r, g->at, g->address, turn, corner, old);
      low = low == MACHINE_NONE ? at : choose(f, MC_ULT, low, at);
      high = high == MACHINE_NONE ? at : choose(f, MC_UGT, high, at);
    }
    low = calculated(f, MO_ADD, MT_I64, low, number(f, MT_I64, g->low));
    high = calculated(f, MO_ADD, MT_I64, high, number(f, MT_I64, g->high));
  }
  g->is_made[turn] = 1;
  g->lowest[turn] = low;
  g->highest[turn] = high;
}

/* Goes to OLD if the turns touch something that they may not. */
static void test_ranges(Rows *r, uint32_t old) {
  MachineFunction *f = r->f;
  for (uint32_t n = 0; n < r->test_count; n++) {
    const Test *t = r->tests + n;
    Group *a = r->groups + t->group[0], *b = r->groups + t->group[1];
    uint32_t x = t->turn[0], y = t->turn[1];
    find_range(r, a, x, old);
    find_range(r, b, y, old);
    uint32_t below = machine_register(f, MT_I32), above = machine_register(f, MT_I32);
    machine_op(f, MO_COMPARE, MT_I64, below, a->highest[x], b->lowest[y])->kind =
        MC_ULE;
    machine_op(f, MO_COMPARE, MT_I64, above, b->highest[y], a->lowest[x])->kind =
        MC_ULE;
    uint32_t on = machine_label(f), either = calculated(f, MO_OR, MT_I32, below, above);
    machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, either, on)->c = old;
    machine_place(f, on);
  }
}

/* Goes to OLD if an inner loop has too few turns, and notes its first and last one. */
static void find_turns(Rows *r, uint32_t old) {
  MachineFunction *f = r->f;
  for (uint32_t n = MIDDLE_LOOP; n < r->loop_count; n++) {
    Loop *loop = r->loops + n;
    const MachineCounter *c = &loop->counter;
    unsigned type = f->types[c->turn];
    uint32_t first = calculate_again(r, loop->start, 0);
    uint32_t bound = in_front(r, c->bound, 0);
    need(f, c->compare, type, first, bound, old);
    if (loop->least > 1) {
      need(f, MC_UGE, type, calculated(f, MO_SUB, type, bound, first),
           number(f, type, loop->least), old);
    }
    loop->first = widened(r, first, kind_of(c));
    loop->last = calculated(f, MO_SUB, MT_I64, widened(r, bound, kind_of(c)),
                            number(f, MT_I64, 1));
  }
}

/* Goes to OLD if REG says that a loop does not run. */
static void need_loop(Rows *r, uint32_t reg, int skips_if, uint32_t old) {
  MachineFunction *f = r->f;
  if (reg != MACHINE_NONE) {
    uint32_t in = machine_label(f), flag = in_front(r, reg, 0);
    machine_op(f, MO_BRANCH, f->types[flag], MACHINE_NONE, flag, skips_if ? old : in)
        ->c = skips_if ? in : old;
    machine_place(f, in);
  }
}

/* ---------- the new loop ---------- */

typedef struct {
  const Rows *r;
  uint32_t turn;
} Naming;

static void rename_read(void *data, uint32_t *reg) {
  const Naming *naming = data;
  *reg = name_of(naming->r, *reg, naming->turn);
}

static void name_registers(Rows *r) {
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to == MACHINE_NONE || r->registers[to].is_named) {
      continue;
    }
    Register *known = r->registers + to;
    known->is_named = 1;
    for (uint32_t turn = 0; turn < TURNS; turn++) {
      known->names[turn] = turn && !known->differs
                               ? known->names[0]
                               : machine_register(r->f, r->f->types[to]);
    }
  }
}

static void copy_op(Rows *r, uint32_t k, uint32_t turn) {
  MachineOp op = *op_at(r, k);
  Naming naming = {r, turn};
  machine_reads(r->f, &op, rename_read, &naming);
  if (op.to != MACHINE_NONE) {
    op.to = name_of(r, op.to, turn);
  }
  if (r->group[k] && r->part[k] == MIDDLE) {
    uint32_t own = r->differs[k] ? turn : 0;
    op.apart = (unsigned char)(r->numbers + TURNS * (r->group[k] - 1u) + own + 1);
  }
  *machine_op(r->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
}

/* Whether what waits for operation K has to be done before it: it changes what one of
 * the operations from FIRST on reads, or it counts, whose test then is at the end. */
static int is_due(const Rows *r, uint32_t first, uint32_t k) {
  uint32_t to = op_at(r, k)->to;
  if (k == r->loops[MIDDLE_LOOP].counter.advance ||
      k == r->loops[INNER_LOOP].counter.advance) {
    return 1;
  }
  for (uint32_t n = first; n < k && to != MACHINE_NONE && !r->differs[k]; n++) {
    if (r->differs[n] && reads_register(r, n, to)) {
      return 1;
    }
  }
  return 0;
}

/* Copies a block of the middle loop without its branch: what both turns share with what
 * turn 0 does, and turn 1 behind it as far as it can wait. */
static void copy_both(Rows *r, uint32_t block) {
  uint32_t from = block_start(r, block), end = block_end(r, block), waiting = from;
  for (uint32_t k = from; k <= end; k++) {
    for (; (k == end || is_due(r, waiting, k)) && waiting < k; waiting++) {
      if (r->differs[waiting]) {
        copy_op(r, waiting, 1);
      }
    }
    if (k < end && op_at(r, k)->op != MO_BRANCH) {
      copy_op(r, k, 0);
    }
  }
}

static void branch_back(Rows *r, uint32_t block, uint32_t turn, uint32_t to) {
  uint32_t flag = name_of(r, op_at(r, block_end(r, block) - 1)->a, turn);
  uint32_t on = machine_label(r->f);
  machine_op(r->f, MO_BRANCH, r->f->types[flag], MACHINE_NONE, flag, to)->c = on;
  machine_place(r->f, on);
}

/* Whether turn 1 needs operation K in front of the middle loop again. */
static int is_again(const Rows *r, uint32_t k) {
  uint32_t to = op_at(r, k)->to;
  return r->differs[k] || r->loop[k] ||
         (to != MACHINE_NONE && r->registers[to].writes > 1 &&
          r->registers[to].loop != MIDDLE_LOOP);
}

/* Does what is in front of the middle loop for turn TURN. */
static void copy_front(Rows *r, uint32_t turn) {
  MachineFunction *f = r->f;
  const MachineFlow *flow = &r->flow;
  uint32_t labels[MOST_BLOCKS];
  for (uint32_t b = r->head; b < r->middle.head; b++) {
    labels[b - r->head] = MACHINE_NONE;
  }
  for (uint32_t b = r->head; b < r->middle.head; b++) {
    const MachineOp *end = ends_with(r, b);
    if (r->loop[block_start(r, b)] && block_start(r, b) < block_end(r, b)) {
      if (labels[b - r->head] == MACHINE_NONE) {
        labels[b - r->head] = machine_label(f);
      }
      machine_place(f, labels[b - r->head]);
    }
    for (uint32_t k = block_start(r, b); k < block_end(r, b); k++) {
      if (op_at(r, k)->op != MO_BRANCH && (!turn || is_again(r, k))) {
        copy_op(r, k, turn);
      }
    }
    if (end && flow->label_block[end->b] <= b) {
      branch_back(r, b, turn, labels[flow->label_block[end->b] - r->head]);
    } else if (!end && flow->edges[flow->blocks[b].next] != b + 1) {
      uint32_t to = flow->edges[flow->blocks[b].next] - r->head;
      if (labels[to] == MACHINE_NONE) {
        labels[to] = machine_label(f);
      }
      machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, labels[to], MACHINE_NONE);
    }
  }
}

static void write_new(void *data, uint32_t inner, uint32_t old, uint32_t leave) {
  Rows *r = data;
  MachineFunction *f = r->f;
  if (!study(r, inner)) {
    return;
  }
  const MachineCounter *c = &r->counter;
  unsigned type = f->types[c->turn];
  uint32_t left = TURNS + (r->escapes != 0);
  memset(r->again, 0, sizeof r->again);
  memset(r->exact, 0, sizeof r->exact);
  if (r->numbers + TURNS * MOST_GROUPS > MOST_NUMBER) {
    r->numbers = 0;
  }
  name_registers(r);
  uint32_t bound = in_front(r, c->bound, 0);
  need(f, c->compare, type, c->turn, bound, old);
  need(f, MC_UGE, type, calculated(f, MO_SUB, type, bound, c->turn),
       number(f, type, left), old);
  need_loop(r, r->skips, r->skips_if, old);
  need_loop(r, r->middle.skips, r->middle.skips_if, old);
  find_turns(r, old);
  uint32_t limit = calculated(f, MO_SUB, type, bound, number(f, type, left - 1));
  uint32_t head = machine_label(f), middle = machine_label(f), row = machine_label(f);
  machine_place(f, head);
  const uint32_t *turns = r->registers[c->turn].names;
  machine_op(f, MO_COPY, type, turns[0], c->turn, MACHINE_NONE);
  machine_op(f, MO_ADD, type, turns[1], c->turn, number(f, type, 1));
  test_ranges(r, old);
  for (uint32_t turn = 0; turn < TURNS; turn++) {
    copy_front(r, turn);
  }
  machine_place(f, middle);
  copy_both(r, r->middle.head);
  if (r->middle.enter != r->middle.head) {
    copy_both(r, r->middle.enter);
  }
  machine_place(f, row);
  copy_both(r, inner);
  branch_back(r, inner, 0, row);
  copy_both(r, r->middle.latch);
  branch_back(r, r->middle.latch, 0, middle);
  for (uint32_t turn = 0; turn < TURNS; turn++) {
    for (uint32_t k = block_start(r, r->latch); k + 1 < r->count; k++) {
      if (k != c->written && k != c->test) {
        copy_op(r, k, turn);
      }
    }
  }
  machine_op(f, MO_ADD, type, c->turn, c->turn, number(f, type, TURNS));
  uint32_t flag = machine_register(f, MT_I32), end = machine_label(f);
  machine_op(f, MO_COMPARE, type, flag, c->turn, limit)->kind =
      (unsigned char)c->compare;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, head)->c = end;
  machine_place(f, end);
  if (!r->escapes) {
    need(f, c->compare, type, c->turn, bound, leave);
  }
  r->numbers += TURNS * r->group_count;
  forget(r);
}

/* ---------- the function ---------- */

/* Whether F jumps back three times, and nothing in it returns twice. */
static int has_loops(const MachineFunction *f) {
  uint32_t back = 0;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    back += op->op == MO_BRANCH && f->labels[op->b] <= i;
  }
  return back > 2;
}

static void count_all(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

int machine_rows(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  if (!has_loops(f)) {
    return 0;
  }
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Rows *r = NEW(m, Rows, 1);
  r->u = u;
  r->f = f;
  r->code = f->code;
  machine_flow(m, f, &r->flow);
  r->writes = NEW(m, uint32_t, registers);
  r->last = NEW(m, uint32_t, registers);
  r->reads = NEW(m, uint32_t, registers);
  r->inside = NEW(m, uint32_t, registers);
  r->registers = NEW(m, Register, registers);
  for (uint32_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, count_all, r->reads);
    if (op->to != MACHINE_NONE) {
      r->writes[op->to]++;
      r->last[op->to] = i;
    }
    if (op->op == MO_OVERFLOW) {
      r->writes[op->c] += 2;
    }
  }
  MachineInsertion *news = NEW(m, MachineInsertion, r->flow.count + (size_t)1);
  int any = 0;
  for (uint32_t b = 0; b < r->flow.count; b++) {
    if (study(r, b)) {
      news[r->head] = (MachineInsertion){1, r->latch, b};
      any = 1;
      forget(r);
    }
  }
  if (any) {
    machine_insert(m, f, &r->flow, news, write_new, r);
  }
  machine_back(m, mark);
  return any;
}
