/* Calculates two floats at once that go to neighbouring places in memory, such as x and
 * y of a point. From the two stores it follows what they store as long as both sides do
 * the same. Where they part, or where something else needs a side alone, two registers
 * become a vector. */
#include "facts.h"

enum {
  MOST_BACK = 64,  /* operations between two stores or a load and its store */
  MOST_DEEP = 8,   /* operations on the way to a value */
  MOST_KNOWN = 32, /* vectors of one block */
  NEVER = -1000
};

/* Two floats that are a vector since the store at AT. */
typedef struct {
  uint32_t low, high, vector, at;
} Pair;

/* Operations in front of another one, in Pairs.added. */
typedef struct {
  uint32_t first, count;
} Addition;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  MachineFacts facts; /* What is written is the function itself. */
  uint32_t *reads;
  uint32_t block, earlier, at; /* the first operation of the block, and both stores */
  Pair known[MOST_KNOWN];
  uint32_t known_count;
  MachineOp *added;
  size_t added_count, added_capacity;
  Addition *additions; /* for each operation of the function */
} Pairs;

/* How to get a vector of two floats. */
enum { KNOWN, TWICE, LOADED, CALCULATED, APART };

/* The operation of this block that gives R, if nothing else ever writes it. */
static const MachineOp *source(const Pairs *p, uint32_t r) {
  uint32_t d = p->facts.def[r];
  return p->facts.writes[r] == 1 && d != V_NONE && d >= p->block && d < p->at
             ? p->facts.out + d
             : NULL;
}

static int is_same_value(const Pairs *p, uint32_t a, uint32_t b) {
  int64_t x, y;
  return a == b ||
         (is_number(&p->facts, a, &x) && is_number(&p->facts, b, &y) && x == y);
}

/* Whether the load or store K can happen at the second store as well. The first store
 * does, and that nothing reads its place until then is for its own turn here. */
static int can_wait(const Pairs *p, uint32_t k) {
  const MachineOp *op = p->facts.out + k;
  if (p->at - k > MOST_BACK || op->is_volatile || !unchanged(&p->facts, op->a, k)) {
    return 0;
  }
  for (uint32_t n = k + 1; n < p->at; n++) {
    const MachineOp *other = p->facts.out + n;
    switch (other->op) {
    case MO_STORE:
      if (n != p->earlier && machine_overlap(&p->facts, p->u, n, op, k)) {
        return 0;
      }
      break;
    case MO_LOAD:
      if (op->op == MO_STORE && machine_overlap(&p->facts, p->u, k, other, n)) {
        return 0;
      }
      break;
    case MO_MOVE:
    case MO_FILL:
    case MO_ATOMIC:
    case MO_FENCE:
    case MO_PAUSE:
    case MO_CALL:
    case MO_CALL_VALUE:
    case MO_VA_START:
    case MO_SAVED_REGISTERS:
      return 0;
    default:
      break;
    }
  }
  return 1;
}

/* How many bytes the place of X is behind that of Y, if both have the same base. */
static int64_t apart(const MachineOp *x, const MachineOp *y) {
  return (int64_t)((uint64_t)x->value - (uint64_t)y->value);
}

static int calculates(const MachineOp *op) {
  return op->type == MT_F64 &&
         (op->op == MO_ADD || op->op == MO_SUB || op->op == MO_MUL || op->op == MO_DIV);
}

static uint32_t known_pair(const Pairs *p, uint32_t low, uint32_t high) {
  for (uint32_t n = 0; n < p->known_count; n++) {
    const Pair *known = p->known + n;
    if (is_same_value(p, known->low, low) && is_same_value(p, known->high, high) &&
        unchanged(&p->facts, known->low, known->at) &&
        unchanged(&p->facts, known->high, known->at)) {
      return known->vector;
    }
  }
  return MACHINE_NONE;
}

static unsigned way_to(const Pairs *p, uint32_t low, uint32_t high, int depth) {
  if (known_pair(p, low, high) != MACHINE_NONE) {
    return KNOWN;
  }
  if (is_same_value(p, low, high)) {
    return TWICE;
  }
  const MachineOp *x = source(p, low), *y = source(p, high);
  if (!x || !y || !depth || p->reads[low] != 1 || p->reads[high] != 1 ||
      x->op != y->op) {
    return APART;
  }
  uint32_t at = (uint32_t)(x - p->facts.out), then = (uint32_t)(y - p->facts.out);
  if (x->op == MO_LOAD) {
    return x->kind == ML_F64 && y->kind == ML_F64 && x->a == y->a && apart(y, x) == 8 &&
                   can_wait(p, at) && can_wait(p, then)
               ? LOADED
               : APART;
  }
  return calculates(x) && calculates(y) && unchanged(&p->facts, x->a, at) &&
                 unchanged(&p->facts, x->b, at) && unchanged(&p->facts, y->a, then) &&
                 unchanged(&p->facts, y->b, then)
             ? CALCULATED
             : APART;
}

/* The operands of two operations that belong together. X + Y and Y + X are the same. */
static void operands(const Pairs *p, uint32_t low, uint32_t high, int depth,
                     uint32_t sides[4]) {
  const MachineOp *x = source(p, low), *y = source(p, high);
  int swaps = (x->op == MO_ADD || x->op == MO_MUL) &&
              way_to(p, x->a, y->a, depth - 1) == APART &&
              way_to(p, x->a, y->b, depth - 1) != APART;
  sides[0] = x->a;
  sides[1] = swaps ? y->b : y->a;
  sides[2] = x->b;
  sides[3] = swaps ? y->a : y->b;
}

/* How many half operations a vector of LOW and HIGH saves. CALCULATIONS counts those on
 * floats that it does at once. */
static int saved_by(const Pairs *p, uint32_t low, uint32_t high, int depth,
                    int *calculations) {
  uint32_t sides[4];
  switch (way_to(p, low, high, depth)) {
  case KNOWN:
    return 0;
  case LOADED:
    return 1; /* A single float is often a part of the next operation. */
  case CALCULATED:
    ++*calculations;
    operands(p, low, high, depth, sides);
    return 2 + saved_by(p, sides[0], sides[1], depth - 1, calculations) +
           saved_by(p, sides[2], sides[3], depth - 1, calculations);
  default:
    return -2;
  }
}

static MachineOp *add(Pairs *p, unsigned op, uint32_t a, uint32_t b) {
  p->added = machine_longer(p->m, p->added, p->added_count, &p->added_capacity,
                            sizeof *p->added);
  MachineOp *made = p->added + p->added_count++;
  *made = (MachineOp){.op = (unsigned char)op,
                      .type = MT_V128,
                      .line = p->facts.out[p->at].line,
                      .to = machine_register(p->f, MT_V128),
                      .a = a,
                      .b = b,
                      .c = MACHINE_NONE};
  return made;
}

static uint32_t vector_of(Pairs *p, uint32_t low, uint32_t high, int depth) {
  unsigned way = way_to(p, low, high, depth);
  uint32_t sides[4];
  MachineOp *made;
  if (way == KNOWN) {
    return known_pair(p, low, high);
  }
  if (way == TWICE) {
    made = add(p, MO_VECTOR, low, MACHINE_NONE);
    made->kind = MX_SET1_F64;
  } else if (way == LOADED) {
    made = add(p, MO_LOAD, source(p, low)->a, MACHINE_NONE);
    made->kind = ML_V128;
    made->value = source(p, low)->value;
    made->aliases = 1;
  } else if (way == CALCULATED) {
    unsigned op = source(p, low)->op;
    operands(p, low, high, depth, sides);
    uint32_t a = vector_of(p, sides[0], sides[1], depth - 1);
    uint32_t b = vector_of(p, sides[2], sides[3], depth - 1);
    made = add(p, MO_VECTOR, a, b);
    made->kind = op == MO_ADD   ? MX_ADD_F64
                 : op == MO_SUB ? MX_SUB_F64
                 : op == MO_MUL ? MX_MUL_F64
                                : MX_DIV_F64;
  } else {
    made = add(p, MO_VECTOR, low, high);
    made->kind = MX_PAIR_F64;
  }
  uint32_t vector = made->to;
  if (p->known_count < MOST_KNOWN && p->facts.writes[low] == 1 &&
      p->facts.writes[high] == 1) {
    p->known[p->known_count++] = (Pair){low, high, vector, p->at};
  }
  return vector;
}

static int is_wanted(const MachineOp *op) {
  return op->op == MO_STORE && op->kind == MS_F64 && !op->is_volatile;
}

/* Lets the store at AT do what an earlier one does as well. Returns whether there is
 * one that is worth it. */
static int join(Pairs *p, uint32_t at) {
  MachineOp *code = p->f->code;
  uint32_t least = at - p->block > MOST_BACK ? at - MOST_BACK : p->block;
  p->at = at;
  for (uint32_t k = at; k-- > least;) {
    int64_t distance = apart(code + k, code + at);
    if (!is_wanted(code + k) || code[k].a != code[at].a ||
        (distance != 8 && distance != -8)) {
      continue;
    }
    p->earlier = k;
    int calculations = 0;
    uint32_t low = distance < 0 ? code[k].b : code[at].b;
    uint32_t high = distance < 0 ? code[at].b : code[k].b;
    if (!can_wait(p, k) || !unchanged(&p->facts, code[k].b, k) ||
        2 + saved_by(p, low, high, MOST_DEEP, &calculations) < 2 || !calculations) {
      continue;
    }
    p->additions[at].first = (uint32_t)p->added_count;
    uint32_t vector = vector_of(p, low, high, MOST_DEEP);
    p->additions[at].count = (uint32_t)p->added_count - p->additions[at].first;
    code[at].kind = MS_V128;
    code[at].type = MT_V128;
    code[at].aliases = 1;
    code[at].b = vector;
    code[at].value -= distance < 0 ? 8 : 0;
    code[k] = (MachineOp){.op = MO_NOTHING,
                          .line = code[k].line,
                          .to = MACHINE_NONE,
                          .a = MACHINE_NONE,
                          .b = MACHINE_NONE,
                          .c = MACHINE_NONE};
    return 1;
  }
  return 0;
}

/* Puts the additions into the function. */
static void write_all(Pairs *p) {
  MachineFunction *f = p->f;
  MachineOp *old = f->code;
  size_t count = f->count;
  uint32_t *places = NEW(p->m, uint32_t, count + 1);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (size_t i = 0; i < count; i++) {
    places[i] = (uint32_t)f->count;
    for (uint32_t n = 0; n < p->additions[i].count; n++) {
      *machine_op(f, MO_NOTHING, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) =
          p->added[p->additions[i].first + n];
    }
    *machine_op(f, MO_NOTHING, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = old[i];
  }
  places[count] = (uint32_t)f->count;
  for (size_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = f->labels[k] <= count ? places[f->labels[k]] : MACHINE_NONE;
    }
  }
  free(old);
}

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether F has two stores that could become one. */
static int look(Pairs *p) {
  MachineFunction *f = p->f;
  uint32_t wanted = 0;
  for (uint32_t r = 0; r < f->parameter_count; r++) {
    p->facts.writes[r] = 1;
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    wanted += is_wanted(op);
    machine_reads(f, op, count_read, p->reads);
    if (op->to != MACHINE_NONE) {
      p->facts.writes[op->to]++;
    }
    if (op->op == MO_OVERFLOW) {
      p->facts.writes[op->c]++;
    }
  }
  return wanted > 1;
}

/* Returns whether it changed F. */
int machine_pairs(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Pairs p = {.m = m, .u = u, .f = f, .facts = {.function = f, .out = f->code}};
  p.facts.writes = NEW(m, uint32_t, registers);
  p.reads = NEW(m, uint32_t, registers);
  int any = 0;
  if (look(&p)) {
    machine_flow(m, f, &p.facts.flow);
    const MachineFlow *flow = &p.facts.flow;
    p.facts.def = RAW(m, uint32_t, registers);
    memset(p.facts.def, 0xff, registers * sizeof *p.facts.def);
    p.facts.def_block = NEW(m, uint32_t, registers);
    p.additions = NEW(m, Addition, f->count + 1);
    uint32_t *sorted = NEW(m, uint32_t, flow->count + (size_t)1), count = 0;
    for (uint32_t k = 0; k < flow->count; k++) {
      if (flow->blocks[k].order) {
        sorted[flow->blocks[k].order - 1] = k;
        count++;
      }
    }
    for (uint32_t n = 0; n < count; n++) {
      const MachineBlock *b = flow->blocks + sorted[n];
      p.facts.block = sorted[n];
      p.facts.block_start = p.block = b->first;
      p.known_count = 0;
      for (uint32_t i = b->first; i < b->end; i++) {
        const MachineOp *op = f->code + i;
        any |= is_wanted(op) && join(&p, i);
        if (op->to != MACHINE_NONE) {
          now_writes(&p.facts, op->to, i);
        }
        if (op->op == MO_OVERFLOW) {
          now_writes(&p.facts, op->c, i);
        }
      }
    }
    if (any) {
      write_all(&p);
    }
  }
  machine_back(m, mark);
  return any;
}
