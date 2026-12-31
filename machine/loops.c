/* Moves what is the same in every turn of a loop in front of it, before machine_jumps.
 *
 * A loop that begins with its test may take no turn at all. A copy of the test in front
 * of it then decides first, so that nothing gets read which the program would not read.
 */
#include "plan.h"

enum {
  MOST_TEST = 16, /* operations of a test that is worth a copy */
  MOST_STORES = 24,
  MOST_DEPTH = 6, /* operations between a value and what it comes from */
  MOST_INTEGERS =
      6, /* values that a loop gets from outside, for the registers there are */
  MOST_FLOATS = 8,
  MOST_CALLS_FLOATS = 12, /* The same in a loop that calls something. */
  MOST_CALLS_INTEGERS = 4
};

typedef struct Moved Moved;

struct Moved {
  MachineOp op;
  Moved *next;
};

typedef struct {
  uint32_t header, parent; /* the loop around it, or V_NONE */
  uint32_t first;          /* the block of it that comes first in the code */
  uint32_t entry;          /* a label before it if something goes there, or V_NONE */
  uint32_t copies;         /* blocks that begin with the header and make up the test */
  Moved *moved, **end;
  uint32_t stores[MOST_STORES], store_count;
  unsigned char calls, writes_all; /* any memory may change in it */
  unsigned char loads; /* It divides, or reads memory outside of its header. */
  uint32_t integers, floats;
} Loop;

typedef struct {
  uint32_t op,
      next; /* an operation that writes the register, and the next one plus one */
} Write;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  MachineFlow flow;
  uint32_t *block_of; /* each operation */
  uint32_t *loop_of;  /* each block: the innermost loop, or V_NONE */
  uint32_t *headed;   /* each block: the loop that begins there plus one */
  uint32_t *label_of; /* each block: one of its labels plus one */
  Loop *loops;
  uint32_t count;
  Write *writes;
  uint32_t write_count;
  uint32_t *reads;   /* uses of each register before moving choices */
  uint32_t *written; /* each register: a list in WRITES plus one */
  uint32_t *copy,
      *copy_in;       /* a register before a loop with the same value, and the loop */
  uint32_t *moved_to; /* each operation: the loop before which it is now, plus one */
  uint32_t *same_as;  /* each register: another one with the same value plus one */
  uint32_t same_count;
  uint32_t *origin;       /* each register: the stack object it points into plus one */
  uint32_t origin_count;  /* registers with an entry there */
  unsigned char *escaped; /* each stack object: another address may lead to it */
} Loops;

/* ---------- which loops there are ---------- */

static int contains(const Loops *l, uint32_t loop, uint32_t inner) {
  while (inner != V_NONE && inner != loop) {
    inner = l->loops[inner].parent;
  }
  return inner == loop;
}

static uint32_t outermost(const Loops *l, uint32_t loop) {
  while (l->loops[loop].parent != V_NONE) {
    loop = l->loops[loop].parent;
  }
  return loop;
}

static void find_loop(Loops *l, uint32_t header, uint32_t *list) {
  const MachineFlow *flow = &l->flow;
  const MachineBlock *h = flow->blocks + header;
  uint32_t count = 0, self = l->count;
  for (uint32_t k = 0; k < h->before_count; k++) {
    uint32_t from = flow->edges[h->before + k];
    if (flow->blocks[from].order && machine_dominates(flow, header, from)) {
      list[count++] = from;
    }
  }
  if (!count) {
    return;
  }
  Loop *loop = l->loops + l->count++;
  *loop = (Loop){.header = header, .parent = V_NONE, .first = header, .entry = V_NONE};
  loop->end = &loop->moved;
  l->headed[header] = self + 1;
  while (count) {
    uint32_t block = list[--count], inner = l->loop_of[block];
    if (inner != V_NONE) {
      inner = outermost(l, inner);
      if (inner == self) {
        continue;
      }
      l->loops[inner].parent = self;
      loop->first =
          l->loops[inner].first < loop->first ? l->loops[inner].first : loop->first;
      block = l->loops[inner].header;
    } else {
      l->loop_of[block] = self;
      loop->first = block < loop->first ? block : loop->first;
    }
    if (block == header) {
      continue;
    }
    const MachineBlock *b = flow->blocks + block;
    for (uint32_t k = 0; k < b->before_count; k++) {
      uint32_t from = flow->edges[b->before + k];
      if (flow->blocks[from].order && l->loop_of[from] != self) {
        list[count++] = from;
      }
    }
  }
  l->loop_of[header] = self;
}

/* Finds the loops, inner ones before those around them. */
static void find_loops(Loops *l) {
  MachineFunction *f = l->f;
  machine_flow(l->m, f, &l->flow);
  uint32_t blocks = l->flow.count, edges = 0;
  uint32_t *in_order = NEW(l->m, uint32_t, blocks + 1);
  l->block_of = NEW(l->m, uint32_t, f->count + 1);
  l->loop_of = NEW(l->m, uint32_t, blocks + 1);
  l->headed = NEW(l->m, uint32_t, blocks + 1);
  l->label_of = NEW(l->m, uint32_t, blocks + 1);
  l->loops = NEW(l->m, Loop, blocks + 1);
  l->count = 0;
  for (uint32_t b = 0; b < blocks; b++) {
    const MachineBlock *block = l->flow.blocks + b;
    l->loop_of[b] = V_NONE;
    edges += block->before_count;
    if (block->order) {
      in_order[block->order] = b + 1;
    }
    for (uint32_t i = block->first; i < block->end; i++) {
      l->block_of[i] = b;
    }
  }
  for (uint32_t k = 0; k < f->label_count; k++) {
    if (f->labels[k] != MACHINE_NONE && f->labels[k] < f->count) {
      l->label_of[l->flow.label_block[k]] = k + 1;
    }
  }
  uint32_t *list = NEW(l->m, uint32_t, edges + (size_t)blocks + 1);
  for (uint32_t k = blocks + 1; k-- > 1;) {
    if (in_order[k]) {
      find_loop(l, in_order[k] - 1, list);
    }
  }
}

/* ---------- jumps ---------- */

/* Where something in LOOP that goes to LABEL goes now. */
static uint32_t target(const Loops *l, uint32_t label, uint32_t loop) {
  uint32_t headed = l->headed[l->flow.label_block[label]];
  if (headed && l->loops[headed - 1].entry != V_NONE &&
      !contains(l, headed - 1, loop)) {
    return l->loops[headed - 1].entry;
  }
  return label;
}

static void send(const Loops *l, MachineOp *op, uint32_t loop) {
  if (op->op == MO_JUMP) {
    op->a = target(l, op->a, loop);
  } else if (op->op == MO_BRANCH) {
    op->b = target(l, op->b, loop);
    op->c = target(l, op->c, loop);
  } else if (op->op == MO_SWITCH) {
    MachineSwitch *s = l->f->switches + op->b;
    for (uint32_t k = 0; k < s->count; k++) {
      l->f->cases[s->first + k].label =
          target(l, l->f->cases[s->first + k].label, loop);
    }
    s->other = target(l, s->other, loop);
  }
}

static void add(MachineFunction *f, const MachineOp *op) {
  *machine_op(f, op->op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = *op;
}

/* ---------- the test in front ---------- */

/* What the test of a loop does with each register. */
typedef struct {
  uint32_t *reads, *all_reads;    /* how many operations of the test, and of all */
  uint32_t *fresh;                /* the register of the copy plus one */
  unsigned char *written, *older; /* The test reads a value from before it. */
} Test;

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

static void read_in_test(void *data, uint32_t *reg) {
  Test *test = data;
  test->reads[*reg]++;
  test->older[*reg] |= !test->written[*reg];
}

static void forget_read(void *data, uint32_t *reg) {
  Test *test = data;
  test->reads[*reg] = 0;
  test->older[*reg] = 0;
}

static void rename_read(void *data, uint32_t *reg) {
  const Test *test = data;
  *reg = test->fresh[*reg] ? test->fresh[*reg] - 1 : *reg;
}

static int stays_in(const Loops *l, uint32_t loop, uint32_t label) {
  return contains(l, loop, l->loop_of[l->flow.label_block[label]]);
}

/* The label that BLOCK goes to within LOOP, if its last operation decides whether the
 * loop ends and a copy of the block does no harm. */
static uint32_t stay_label(const Loops *l, uint32_t loop, uint32_t block) {
  const MachineBlock *b = l->flow.blocks + block;
  const MachineOp *end = l->f->code + b->end - 1;
  if (end->op != MO_BRANCH) {
    return MACHINE_NONE;
  }
  for (uint32_t i = b->first; i + 1 < b->end; i++) {
    const MachineOp *op = l->f->code + i;
    if (op->op == MO_CALL || op->op == MO_CALL_VALUE || op->op == MO_ATOMIC ||
        op->op == MO_FENCE || op->op > MO_BRANCH || op->is_volatile) {
      return MACHINE_NONE;
    }
  }
  int first = stays_in(l, loop, end->b), second = stays_in(l, loop, end->c);
  return first == second ? MACHINE_NONE : first ? end->b : end->c;
}

/* Finds how many blocks from the header on make up the test of a loop. */
static void find_test(Loops *l, uint32_t index) {
  Loop *loop = l->loops + index;
  uint32_t block = loop->header, count = 0;
  if (!loop->loads || loop->calls) {
    return;
  }
  for (;;) {
    const MachineBlock *b = l->flow.blocks + block;
    uint32_t label = stay_label(l, index, block);
    count += b->end - b->first;
    if (label == MACHINE_NONE || count > MOST_TEST ||
        (loop->copies && b->before_count != 1)) {
      return;
    }
    block = l->flow.label_block[label];
    if (block == loop->header) {
      loop->copies = 0; /* It is at the end already. */
      return;
    }
    loop->copies++;
  }
}

/* Copies the test of LOOP. A register that only the test uses gets another one in the
 * copy, since more is known about a register with one write. */
static void copy_test(Loops *l, uint32_t index, Test *test, const MachineOp *old) {
  MachineFunction *f = l->f;
  const Loop *loop = l->loops + index;
  for (int rounds = 0; rounds < 3; rounds++) {
    uint32_t block = loop->header;
    for (uint32_t k = 0; k < loop->copies; k++) {
      const MachineBlock *b = l->flow.blocks + block;
      const MachineOp *end = old + b->end - 1;
      int first = stays_in(l, index, end->b);
      for (uint32_t i = b->first; i < b->end; i++) {
        MachineOp op = old[i];
        uint32_t extra = op.op == MO_OVERFLOW ? op.c : MACHINE_NONE;
        machine_reads(f, &op,
                      rounds == 0   ? read_in_test
                      : rounds == 1 ? rename_read
                                    : forget_read,
                      test);
        if (rounds != 1) {
          if (op.to != MACHINE_NONE) {
            test->written[op.to] = !rounds;
            test->fresh[op.to] = 0;
          }
          if (extra != MACHINE_NONE) {
            test->written[extra] = !rounds;
          }
          continue;
        }
        if (op.to != MACHINE_NONE && extra == MACHINE_NONE && !test->older[op.to] &&
            test->reads[op.to] == test->all_reads[op.to]) {
          if (!test->fresh[op.to]) {
            test->fresh[op.to] = machine_register(f, f->types[op.to]) + 1;
          }
          op.to = test->fresh[op.to] - 1;
        }
        if (op.op == MO_BRANCH) {
          uint32_t *stay = first ? &op.b : &op.c, *leave = first ? &op.c : &op.b;
          *leave = target(l, *leave, loop->parent);
          *stay = target(l, *stay, index);
          if (k + 1 < loop->copies) {
            *stay = machine_label(f);
            add(f, &op);
            machine_place(f, *stay);
            continue;
          }
        }
        add(f, &op);
      }
      block = l->flow.label_block[first ? end->b : end->c];
    }
  }
}

/* ---------- what is known about registers and memory ---------- */

static void add_write(Loops *l, uint32_t reg, uint32_t op) {
  l->writes[++l->write_count] = (Write){op, l->written[reg]};
  l->written[reg] = l->write_count;
}

static void find_writes(Loops *l) {
  const MachineFunction *f = l->f;
  l->reads = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  l->writes = NEW(l->m, Write, 2 * f->count + 1);
  l->written = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  for (uint32_t i = 0; i < f->count; i++) {
    machine_reads(l->f, f->code + i, count_read, l->reads);
    if (f->code[i].to != MACHINE_NONE) {
      add_write(l, f->code[i].to, i);
    }
    if (f->code[i].op == MO_OVERFLOW) {
      add_write(l, f->code[i].c, i);
    }
  }
}

/* The operation that gives R its only value, or V_NONE. */
static uint32_t definition_of(const Loops *l, uint32_t r) {
  const Write *w = l->writes + l->written[r];
  return l->written[r] && !w->next && r >= l->f->parameter_count ? w->op : V_NONE;
}

/* Whether LOOP writes R. What moved in front of it no longer counts. */
static int writes_register(const Loops *l, uint32_t loop, uint32_t r) {
  int count = 0;
  for (uint32_t k = l->written[r]; k; k = l->writes[k].next) {
    uint32_t op = l->writes[k].op, moved = l->moved_to[op];
    uint32_t place = moved ? l->loops[moved - 1].parent : l->loop_of[l->block_of[op]];
    if (contains(l, loop, place) || ++count > 16) {
      return 1;
    }
  }
  return 0;
}

/* An address as a register, a stack object or a symbol, and a number to add. */
typedef struct {
  unsigned char op; /* MO_NOTHING, MO_STACK or MO_SYMBOL */
  uint32_t base;
  int64_t offset;
} Place;

static Place place_of(const Loops *l, uint32_t loop, uint32_t r, int64_t offset) {
  for (int depth = 0; depth < MOST_DEPTH; depth++) {
    uint32_t d = definition_of(l, r);
    if (d == V_NONE) {
      break;
    }
    const MachineOp *op = l->f->code + d;
    if (op->op == MO_STACK || op->op == MO_SYMBOL) {
      return (Place){op->op, op->a, offset + op->value};
    }
    if (op->op == MO_ADD && op->type == MT_I64) {
      uint32_t e = definition_of(l, op->b);
      if (e == V_NONE || l->f->code[e].op != MO_CONST) {
        break;
      }
      offset += l->f->code[e].value;
    } else if (op->op != MO_COPY) {
      break;
    }
    /* R stands for A only if A has not changed since. */
    if (definition_of(l, op->a) == V_NONE &&
        (writes_register(l, loop, op->a) ||
         !contains(l, loop, l->loop_of[l->block_of[d]]))) {
      break;
    }
    r = op->a;
  }
  return (Place){MO_NOTHING, r, offset};
}

static uint64_t bytes_of(const MachineOp *op) {
  static const unsigned char loads[ML_KINDS] = {1, 1, 2, 2, 4, 8, 4, 8, 16},
                             stores[MS_KINDS] = {1, 2, 4, 8, 4, 8, 16};
  return op->op == MO_LOAD    ? loads[op->kind]
         : op->op == MO_STORE ? stores[op->kind]
                              : (uint64_t)op->value;
}

static int reads_float(const MachineOp *op) {
  return op->kind == ML_F32 || op->kind == ML_F64;
}

static int stores_float(const MachineOp *op) {
  return op->kind == MS_F32 || op->kind == MS_F64;
}

static int is_defined(const Loops *l, const Place *p) {
  return p->op != MO_SYMBOL || l->u->symbols[p->base].place != MD_UNDEFINED;
}

/* The stack object that OP gives an address in, plus one. JOINED says whether OP may
 * also give one somewhere else. */
static uint32_t origin_of(const Loops *l, const MachineOp *op, int *joined) {
  uint32_t a, b;
  *joined = 0;
  switch (op->op) {
  case MO_STACK:
    return op->a + 1;
  case MO_COPY:
    return l->origin[op->a];
  case MO_ADD:
  case MO_SUB:
    a = l->origin[op->a];
    b = l->origin[op->b];
    *joined = a && b;
    return a ? a : b;
  case MO_SELECT:
    a = l->origin[op->b];
    b = l->origin[op->c];
    *joined = a != b;
    return a ? a : b;
  default:
    return 0;
  }
}

static void escape(void *data, uint32_t *reg) {
  const Loops *l = data;
  if (l->origin[*reg]) {
    l->escaped[l->origin[*reg] - 1] = 1;
  }
}

/* Finds the stack objects whose addresses only serve to read and write them here. No
 * other pointer leads to one of these. */
static void find_origins(Loops *l) {
  MachineFunction *f = l->f;
  l->origin_count = f->register_count;
  l->origin = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  l->escaped = NEW(l->m, unsigned char, f->object_count + 1);
  for (int again = f->object_count != 0; again;) {
    again = 0;
    for (size_t i = 0; i < f->count; i++) {
      const MachineOp *op = f->code + i;
      int joined;
      uint32_t from = op->to == MACHINE_NONE ? 0 : origin_of(l, op, &joined);
      if (from && !l->origin[op->to]) {
        l->origin[op->to] = from;
        again = 1;
      }
    }
  }
  for (size_t i = 0; f->object_count && i < f->count; i++) {
    MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      int joined;
      uint32_t from = origin_of(l, op, &joined);
      if (joined) {
        escape(l, op->op == MO_SELECT ? &op->c : &op->a);
        escape(l, &op->b);
      }
      if (from != l->origin[op->to] || op->to < f->parameter_count) {
        escape(l, &op->to);
        if (from) {
          l->escaped[from - 1] = 1;
        }
      }
    }
    switch (op->op) {
    case MO_STACK:
    case MO_COPY:
    case MO_ADD:
    case MO_SUB:
    case MO_LOAD:
    case MO_MOVE:
    case MO_FILL:
    case MO_COMPARE:
    case MO_BRANCH:
      break;
    case MO_SELECT:
      escape(l, &op->a);
      break;
    case MO_STORE:
      escape(l, &op->b);
      break;
    default:
      machine_reads(f, op, escape, l);
    }
  }
}

/* Whether A and B can point to the same bytes, as far as their stack objects tell. */
static int may_meet(const Loops *l, uint32_t a, uint32_t b) {
  if (a >= l->origin_count || b >= l->origin_count || l->origin[a] == l->origin[b]) {
    return 1;
  }
  return (!l->origin[a] || l->escaped[l->origin[a] - 1]) &&
         (!l->origin[b] || l->escaped[l->origin[b] - 1]);
}

static const MachineOp *producer(const Loops *l, uint32_t reg) {
  uint32_t at = definition_of(l, reg);
  return at == V_NONE ? NULL : l->f->code + at;
}

/* Match base + widened_i32 * stride. Even for mixed signed and unsigned
 * indices the distance between any two such products is less than 2^64
 * with room for a whole record, so wrapping cannot make fields coincide. */
static uint32_t record_stride(const Loops *l, const Place *p, uint32_t *base) {
  if (p->op != MO_NOTHING || p->offset < 0) {
    return 0;
  }
  const MachineOp *add = producer(l, p->base);
  if (!add || add->op != MO_ADD || add->type != MT_I64) {
    return 0;
  }
  const MachineOp *mul = producer(l, add->b);
  if (!mul || mul->op != MO_MUL || mul->type != MT_I64) {
    return 0;
  }
  const MachineOp *index = producer(l, mul->a), *size = producer(l, mul->b);
  if (!index || index->op != MO_CONVERT || index->type != MT_I32 ||
      (index->kind != MV_SIGN && index->kind != MV_ZERO) || !size ||
      size->op != MO_CONST || size->value <= 0 || size->value > INT32_MAX) {
    return 0;
  }
  const MachineOp *object = producer(l, add->a);
  if (!object || object->op != MO_STACK || object->value) {
    return 0;
  }
  *base = object->a;
  return (uint32_t)size->value;
}

/* Different elements of one array cannot overlap. For equal indices the
 * byte intervals must be disjoint, including partial and unaligned stores. */
static int separate_fields(const Loops *l, const Place *a, const Place *b,
                           uint64_t read, uint64_t written) {
  uint32_t first, second;
  uint32_t stride = record_stride(l, a, &first);
  if (!stride || record_stride(l, b, &second) != stride || first != second ||
      a->offset >= stride || b->offset >= stride || read > stride || written > stride) {
    return 0;
  }
  uint64_t end_a = (uint64_t)a->offset + read, end_b = (uint64_t)b->offset + written;
  return end_a <= stride && end_b <= stride &&
         (end_a <= (uint64_t)b->offset || end_b <= (uint64_t)a->offset);
}

static int may_overlap(const Loops *l, uint32_t loop, const Place *a,
                       const MachineOp *load, const MachineOp *store) {
  if (store->op == MO_STORE && !store->aliases && !load->aliases &&
      (bytes_of(store) != bytes_of(load) || reads_float(load) != stores_float(store))) {
    return 0; /* objects of different types */
  }
  if (!may_meet(l, load->a, store->a)) {
    return 0;
  }
  Place b = place_of(l, loop, store->a, store->op == MO_STORE ? store->value : 0);
  if (a->op != b.op || a->base != b.base) {
    if (a->op == MO_NOTHING && b.op == MO_NOTHING &&
        separate_fields(l, a, &b, bytes_of(load), bytes_of(store))) {
      return 0;
    }
    /* Symbols of other units can be two names of one place. */
    return a->op == MO_NOTHING || b.op == MO_NOTHING ||
           !(is_defined(l, a) || is_defined(l, &b));
  }
  if (a->op == MO_NOTHING && writes_register(l, loop, a->base)) {
    return 1;
  }
  return a->offset < b.offset + (int64_t)bytes_of(store) &&
         b.offset < a->offset + (int64_t)bytes_of(load);
}

/* Whether nothing in LOOP changes what LOAD reads, and it is certain to be there. */
static int same_in(const Loops *l, uint32_t index, const MachineOp *load,
                   int *is_there) {
  const Loop *loop = l->loops + index;
  Place place = place_of(l, index, load->a, load->value);
  uint64_t size = place.op == MO_STACK    ? l->f->objects[place.base].size
                  : place.op == MO_SYMBOL ? l->u->symbols[place.base].size
                                          : 0;
  *is_there = place.offset >= 0 && (uint64_t)place.offset + bytes_of(load) <= size;
  if (place.op == MO_SYMBOL && l->u->symbols[place.base].place == MD_CONST) {
    return 1;
  }
  if (loop->writes_all) {
    return 0;
  }
  for (uint32_t k = 0; k < loop->store_count; k++) {
    if (may_overlap(l, index, &place, load, l->f->code + loop->stores[k])) {
      return 0;
    }
  }
  return 1;
}

static int divides(const MachineOp *op) {
  return op->op >= MO_DIV && op->op <= MO_UREM;
}

/* What each loop does to memory. */
static void find_effects(Loops *l) {
  const MachineFunction *f = l->f;
  find_origins(l);
  for (uint32_t b = 0; b < l->flow.count; b++) {
    const MachineBlock *block = l->flow.blocks + b;
    for (uint32_t at = l->loop_of[b]; at != V_NONE; at = l->loops[at].parent) {
      Loop *loop = l->loops + at;
      for (uint32_t i = block->first; i < block->end; i++) {
        const MachineOp *op = f->code + i;
        switch (op->op) {
        case MO_CALL:
        case MO_CALL_VALUE:
          loop->calls = 1;
          loop->writes_all = 1;
          break;
        case MO_ATOMIC:
        case MO_FENCE:
        case MO_VA_START:
        case MO_SAVED_REGISTERS:
        case MO_SWITCH_STACK:
        case MO_ALLOCATE:
          loop->writes_all = 1;
          break;
        case MO_STORE:
        case MO_MOVE:
        case MO_FILL:
          if (loop->store_count == MOST_STORES) {
            loop->writes_all = 1;
          } else {
            loop->stores[loop->store_count++] = i;
          }
          break;
        case MO_LOAD:
          loop->loads |= b != loop->header && !op->is_volatile;
          break;
        default:
          loop->loads |= divides(op);
        }
      }
    }
  }
}

/* ---------- what moves ---------- */

/* The last block that every turn of LOOP goes through, also the last turn. */
static uint32_t common_block(const Loops *l, uint32_t index) {
  uint32_t common = V_NONE;
  for (uint32_t b = 0; b < l->flow.count; b++) {
    const MachineBlock *block = l->flow.blocks + b;
    if (!contains(l, index, l->loop_of[b])) {
      continue;
    }
    int ends = !block->next_count;
    for (uint32_t k = 0; k < block->next_count; k++) {
      uint32_t to = l->flow.edges[block->next + k];
      ends |= to == l->loops[index].header || !contains(l, index, l->loop_of[to]);
    }
    if (ends) {
      common = common == V_NONE ? b : common;
      while (!machine_dominates(&l->flow, common, b)) {
        common = l->flow.blocks[common].dominator;
      }
    }
  }
  return common;
}

static void move(Loops *l, uint32_t loop, const MachineOp *op) {
  Moved *moved = NEW(l->m, Moved, 1);
  moved->op = *op;
  *l->loops[loop].end = moved;
  l->loops[loop].end = &moved->next;
}

static int is_cheap(const MachineOp *op) {
  return op->op == MO_CONST || op->op == MO_SYMBOL || op->op == MO_STACK ||
         op->op == MO_COPY || op->op == MO_COMPARE || op->op == MO_CONVERT ||
         op->op == MO_ADD || op->op == MO_SUB || op->op == MO_MUL ||
         (op->op >= MO_AND && op->op <= MO_NOT);
}

/* Whether R has one value in LOOP that can also be had in front of it. */
static int is_same(const Loops *l, uint32_t loop, uint32_t r, int depth) {
  if (!writes_register(l, loop, r)) {
    return 1;
  }
  uint32_t d = definition_of(l, r);
  if (d == V_NONE || depth >= MOST_DEPTH) {
    return 0;
  }
  const MachineOp *op = l->f->code + d;
  return is_cheap(op) &&
         (op->op == MO_CONST || op->op == MO_SYMBOL || op->op == MO_STACK ||
          (is_same(l, loop, op->a, depth + 1) &&
           (op->op == MO_COPY || op->op == MO_CONVERT || op->op == MO_NEG ||
            op->op == MO_NOT || is_same(l, loop, op->b, depth + 1))));
}

/* A register with the value of R in front of LOOP. The operations that it takes stay in
 * the loop too, and machine_fold removes them if nothing there needs them. */
static uint32_t bring(Loops *l, uint32_t loop, uint32_t r) {
  if (!writes_register(l, loop, r)) {
    return r;
  }
  if (l->copy[r] && l->copy_in[r] == loop) {
    return l->copy[r] - 1;
  }
  MachineOp op = l->f->code[definition_of(l, r)];
  if (op.op != MO_CONST && op.op != MO_SYMBOL && op.op != MO_STACK) {
    op.a = bring(l, loop, op.a);
    if (op.op != MO_COPY && op.op != MO_CONVERT && op.op != MO_NEG && op.op != MO_NOT) {
      op.b = bring(l, loop, op.b);
    }
  }
  op.to = machine_register(l->f, l->f->types[r]);
  move(l, loop, &op);
  l->copy[r] = op.to + 1;
  l->copy_in[r] = loop;
  return op.to;
}

/* Numbers that take an instruction of their own, or memory. */
static int is_large_number(const MachineOp *op) {
  return op->op == MO_CONST &&
         (op->type >= MT_F32 ? op->value != 0
                             : op->type == MT_I64 && op->value != (int32_t)op->value &&
                                   op->value != (int64_t)(uint32_t)op->value);
}

/* Replicate an invariant scalar once, even in a nested vector loop. */
static int broadcasts(const MachineOp *op) {
  return op->op == MO_VECTOR &&
         (op->kind == MX_SET1_8 || op->kind == MX_SET1_32 || op->kind == MX_SET1_64 ||
          op->kind == MX_SET1_F32 || op->kind == MX_SET1_F64);
}

/* Sums of floats, and their sizes, which then stay in memory if registers run out. */
static int adds_floats(const MachineOp *op) {
  return op->type >= MT_F32 &&
         (op->op == MO_ADD || op->op == MO_SUB || op->op == MO_ABS);
}

/* An integer or another float as a float. */
static int makes_float(const Loops *l, const MachineOp *op) {
  return op->op == MO_CONVERT && l->f->types[op->to] >= MT_F32;
}

/* What an operation in front of LOOP gives that is the same as OP, or MACHINE_NONE. */
static uint32_t already_there(const Loops *l, uint32_t loop, const MachineOp *op) {
  for (const Moved *moved = l->loops[loop].moved; moved; moved = moved->next) {
    const MachineOp *old = &moved->op;
    if (old->op == op->op && old->type == op->type && old->value == op->value &&
        (op->op == MO_CONST ||
         (old->kind == op->kind && old->result == op->result && old->a == op->a &&
          old->b == op->b && (op->op != MO_SELECT || old->c == op->c) &&
          !old->is_volatile))) {
      return old->to;
    }
  }
  return MACHINE_NONE;
}

static int can_move(const Loops *l, uint32_t index, uint32_t at, uint32_t common) {
  const MachineOp *op = l->f->code + at;
  const Loop *loop = l->loops + index;
  int is_there = 1;
  if (l->f->types[op->to] >= MT_F32
          ? loop->floats >= (loop->calls ? MOST_CALLS_FLOATS : MOST_FLOATS)
          : loop->integers >= MOST_INTEGERS) {
    return 0;
  }
  if (loop->calls) {
    /* No float stays in a register across a call, but the next instruction reads a sum
     * from memory just as well. A number is there already. */
    return adds_floats(op) && l->loop_of[l->block_of[at]] == index &&
           is_same(l, index, op->a, 0) &&
           (op->op == MO_ABS || is_same(l, index, op->b, 0));
  }
  if (is_large_number(op)) {
    return 1;
  }
  if (!is_same(l, index, op->a, 0)) {
    return 0;
  }
  if (op->op == MO_LOAD) {
    if (!same_in(l, index, op, &is_there)) {
      return 0;
    }
  } else if (makes_float(l, op) || broadcasts(op) || op->op == MO_ABS) {
    return 1;
  } else if (!is_same(l, index, op->b, 0)) {
    return 0;
  } else if (divides(op) && op->type < MT_F32) {
    uint32_t d = definition_of(l, op->b);
    int64_t by = d != V_NONE && l->f->code[d].op == MO_CONST ? l->f->code[d].value : 0;
    is_there = by && (int32_t)by != -1;
  }
  return is_there || machine_dominates(&l->flow, l->block_of[at], common);
}

/* The register with what OP gives in front of LOOP. */
static uint32_t put_before(Loops *l, uint32_t loop, MachineOp op) {
  uint32_t same = already_there(l, loop, &op);
  if (same != MACHINE_NONE) {
    return same;
  }
  unsigned type = op.op == MO_COMPARE ? MT_I32 : op.type;
  op.to = machine_register(l->f, type);
  move(l, loop, &op);
  Loop *in = l->loops + loop;
  if (op.op == MO_SELECT) {
    *(type >= MT_F32 ? &in->floats : &in->integers) += 1;
  }
  return op.to;
}

/* The only thing that block B does: it writes one register, with a number or a copy. */
static MachineOp *only_write(const Loops *l, uint32_t b) {
  const MachineBlock *block = l->flow.blocks + b;
  MachineOp *op = l->f->code + block->first, *end = l->f->code + block->end;
  if (block->before_count != 1 || block->next_count != 1 || op == end) {
    return NULL;
  }
  end -= end[-1].op == MO_JUMP;
  if (end - op == 2 && (op->op == MO_CONST || op->op == MO_COPY) &&
      op[1].op == MO_COPY && op[1].a == op->to && l->reads[op->to] == 1 &&
      definition_of(l, op->to) == (uint32_t)(op - l->f->code)) {
    op++;
  }
  return end - op == 1 && (op->op == MO_CONST || op->op == MO_COPY) ? op : NULL;
}

/* The register that R is a copy of and that has the same value in front of LOOP, or a
 * new one. Equal values get the same register if they are numbers or come from outside.
 */
static uint32_t bring_original(Loops *l, uint32_t loop, uint32_t r) {
  while (writes_register(l, loop, r)) {
    const MachineOp *op = l->f->code + definition_of(l, r);
    if (op->op == MO_CONST) {
      return put_before(l, loop, *op);
    }
    if (op->op != MO_COPY) {
      return bring(l, loop, r);
    }
    r = op->a;
  }
  return r;
}

/* c ? x : y at the end of block B, where none of the three changes in the loop: chooses
 * once in front of it. */
static void move_choice(Loops *l, uint32_t b) {
  MachineOp *code = l->f->code;
  const MachineBlock *block = l->flow.blocks + b;
  uint32_t loop = l->loop_of[b];
  if (block->end == block->first || code[block->end - 1].op != MO_BRANCH) {
    return;
  }
  MachineOp *branch = code + block->end - 1;
  uint32_t yes = l->flow.label_block[branch->b], no = l->flow.label_block[branch->c];
  if (yes == no || l->loop_of[yes] != loop || l->loop_of[no] != loop ||
      l->f->types[branch->a] != MT_I32) {
    return;
  }
  MachineOp *x = only_write(l, yes), *y = only_write(l, no);
  if (!x || !y || x->to != y->to || x->type != y->type ||
      l->flow.edges[l->flow.blocks[yes].next] !=
          l->flow.edges[l->flow.blocks[no].next]) {
    return;
  }
  const Loop *in = l->loops + loop;
  if (l->f->types[x->to] >= MT_F32
          ? in->floats >= (in->calls ? MOST_CALLS_FLOATS : MOST_FLOATS)
          : in->integers >= (in->calls ? MOST_CALLS_INTEGERS : MOST_INTEGERS)) {
    return;
  }
  uint32_t best = V_NONE;
  for (uint32_t at = loop; at != V_NONE && is_same(l, at, branch->a, 0) &&
                           (x->op == MO_CONST || is_same(l, at, x->a, 0)) &&
                           (y->op == MO_CONST || is_same(l, at, y->a, 0));
       at = in->calls ? V_NONE : l->loops[at].parent) {
    best = at;
  }
  if (best == V_NONE) {
    return;
  }
  uint32_t condition = branch->a;
  if (writes_register(l, best, condition)) {
    MachineOp test = code[definition_of(l, condition)];
    if (test.op == MO_COMPARE) {
      test.a = bring_original(l, best, test.a);
      test.b = bring_original(l, best, test.b);
      condition = put_before(l, best, test);
    } else {
      condition = bring_original(l, best, condition);
    }
  }
  MachineOp choice = {
      .op = MO_SELECT,
      .type = l->f->types[x->to],
      .line = branch->line,
      .to = MACHINE_NONE,
      .a = condition,
      .b = x->op == MO_CONST ? put_before(l, best, *x) : bring_original(l, best, x->a),
      .c = y->op == MO_CONST ? put_before(l, best, *y) : bring_original(l, best, y->a)};
  uint32_t made = put_before(l, best, choice);
  /* The other arm is never reached, and its operations go. */
  *x = (MachineOp){.op = MO_COPY,
                   .type = x->type,
                   .line = x->line,
                   .to = x->to,
                   .a = made,
                   .b = MACHINE_NONE,
                   .c = MACHINE_NONE};
  *branch = (MachineOp){.op = MO_JUMP,
                        .line = branch->line,
                        .to = MACHINE_NONE,
                        .a = branch->b,
                        .b = MACHINE_NONE,
                        .c = MACHINE_NONE};
}

static void read_same(void *data, uint32_t *reg) {
  const Loops *l = data;
  if (*reg < l->same_count && l->same_as[*reg]) {
    *reg = l->same_as[*reg] - 1;
  }
}

/* 2 as a double is a number of its own. */
static void make_number(const Loops *l, MachineOp *op) {
  uint32_t d = definition_of(l, op->a);
  const MachineOp *from = d == V_NONE ? NULL : l->f->code + d;
  int64_t value;
  if (from && from->op == MO_CONST &&
      machine_float(op, machine_number(from), l->f->types[op->to], &value)) {
    *op = (MachineOp){.op = MO_CONST,
                      .type = l->f->types[op->to],
                      .line = op->line,
                      .to = op->to,
                      .a = MACHINE_NONE,
                      .b = MACHINE_NONE,
                      .c = MACHINE_NONE,
                      .value = value};
  }
}

static void move_out(Loops *l) {
  MachineFunction *f = l->f;
  uint32_t *in_order = NEW(l->m, uint32_t, l->flow.count + 1);
  uint32_t *common = NEW(l->m, uint32_t, l->count + 1);
  l->copy = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  l->copy_in = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  l->same_count = f->register_count;
  l->same_as = NEW(l->m, uint32_t, l->same_count + (size_t)1);
  for (uint32_t k = 0; k < l->count; k++) {
    common[k] = l->loops[k].calls ? 0 : common_block(l, k);
  }
  for (uint32_t b = 0; b < l->flow.count; b++) {
    if (l->flow.blocks[b].order) {
      in_order[l->flow.blocks[b].order] = b + 1;
    }
  }
  for (uint32_t k = 1; k <= l->flow.count; k++) {
    uint32_t b = in_order[k] - 1;
    if (!in_order[k] || l->loop_of[b] == V_NONE) {
      continue;
    }
    move_choice(l, b);
    for (uint32_t i = l->flow.blocks[b].first; i < l->flow.blocks[b].end; i++) {
      if (makes_float(l, f->code + i)) {
        make_number(l, f->code + i);
      }
      MachineOp op = f->code[i];
      uint32_t best = V_NONE;
      if (!(op.op == MO_LOAD && !op.is_volatile) && op.op != MO_MUL &&
          !adds_floats(&op) && !divides(&op) && !is_large_number(&op) &&
          !makes_float(l, &op) && !broadcasts(&op)) {
        continue;
      }
      if (definition_of(l, op.to) != i) {
        continue;
      }
      for (uint32_t at = l->loop_of[b]; at != V_NONE && can_move(l, at, i, common[at]);
           at = l->loops[at].parent) {
        best = at;
      }
      if (best == V_NONE) {
        continue;
      }
      if (op.op != MO_CONST) {
        op.a = bring_original(l, best, op.a);
        op.b = op.op == MO_LOAD || op.op == MO_CONVERT || op.op == MO_ABS ||
                       broadcasts(&op)
                   ? op.b
                   : bring_original(l, best, op.b);
      }
      l->moved_to[i] = best + 1;
      machine_reads(f, &op, read_same, l);
      uint32_t same = already_there(l, best, &op);
      if (same != MACHINE_NONE) {
        l->same_as[op.to] = same + 1;
        continue;
      }
      move(l, best, &op);
      for (uint32_t at = l->loop_of[b]; at != l->loops[best].parent;
           at = l->loops[at].parent) {
        *(l->f->types[op.to] >= MT_F32 ? &l->loops[at].floats
                                       : &l->loops[at].integers) += 1;
      }
    }
  }
  for (uint32_t i = 0; i < f->count; i++) {
    machine_reads(f, f->code + i, read_same, l);
  }
  for (uint32_t k = 0; k < l->count; k++) {
    for (Moved *moved = l->loops[k].moved; moved; moved = moved->next) {
      machine_reads(f, &moved->op, read_same, l);
    }
  }
}

static uint32_t packed_op(Loops *l, uint32_t loop, unsigned kind, uint32_t a,
                          uint32_t b, int value) {
  uint32_t r = machine_register(l->f, MT_I32);
  move(l, loop,
       &(MachineOp){.op = kind,
                    .type = MT_I32,
                    .to = r,
                    .a = a,
                    .b = b,
                    .c = MACHINE_NONE,
                    .value = value});
  return r;
}

/* A small memcpy from a local byte array can become four stores after
 * machine_objects. Pack invariant bytes once in little-endian order so
 * machine_vectors can also widen the resulting unaligned word store. */
static void pack_stores(Loops *l) {
  for (uint32_t b = 0; b < l->flow.count; b++) {
    uint32_t loop = l->loop_of[b];
    const MachineBlock *block = l->flow.blocks + b;
    if (loop == V_NONE || !block->order || l->loops[loop].calls) {
      continue;
    }
    for (uint32_t i = block->first; i + 3 < block->end; i++) {
      MachineOp *p = l->f->code + i;
      unsigned k = 0;
      while (k < 4 && p[k].op == MO_STORE && p[k].kind == MS_I8 &&
             p[k].type == MT_I32 && p[k].aliases && !p[k].is_volatile &&
             p[k].a == p->a && (uint64_t)p[k].value == (uint64_t)p->value + k &&
             p[k].b < l->same_count && !writes_register(l, loop, p[k].b)) {
        k++;
      }
      if (k != 4) {
        continue;
      }
      uint32_t mask = packed_op(l, loop, MO_CONST, V_NONE, V_NONE, 255);
      uint32_t shift = packed_op(l, loop, MO_CONST, V_NONE, V_NONE, 8);
      uint32_t word = p[3].b;
      for (int j = 2; j >= 0; j--) {
        uint32_t byte = packed_op(l, loop, MO_AND, p[j].b, mask, 0);
        word = packed_op(l, loop, MO_SHL, word, shift, 0);
        word = packed_op(l, loop, MO_OR, word, byte, 0);
        l->moved_to[i + j + 1] = loop + 1;
      }
      p->kind = MS_I32;
      p->b = word;
      i += 3;
    }
  }
}

/* ---------- the new code ---------- */

/* Puts what goes in front of each loop before the first of its blocks. */
static void rewrite(Loops *l, Test *test) {
  MachineFunction *f = l->f;
  MachineOp *old = f->code;
  size_t count = f->count, label_count = f->label_count;
  uint32_t *new_place = NEW(l->m, uint32_t, count + 1);
  uint32_t *before = NEW(l->m, uint32_t, l->flow.count + (size_t)1);
  uint32_t *next = NEW(l->m, uint32_t, l->count + (size_t)1);
  for (uint32_t k = 0; k < l->count; k++) {
    if (l->loops[k].copies || l->loops[k].moved) {
      l->loops[k].entry = machine_label(f);
      next[k] = before[l->loops[k].first];
      before[l->loops[k].first] = k + 1; /* The ones around it come first. */
    }
  }
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t i = 0; i < count; i++) {
    uint32_t block = l->block_of[i];
    if (i == l->flow.blocks[block].first) {
      for (uint32_t k = before[block]; k; k = next[k - 1]) {
        const Loop *loop = l->loops + k - 1;
        f->line = old[i].line;
        machine_place(f, loop->entry);
        if (loop->copies) {
          copy_test(l, k - 1, test, old);
          continue;
        }
        for (const Moved *moved = loop->moved; moved; moved = moved->next) {
          add(f, &moved->op);
        }
        machine_op(f, MO_JUMP, 0, MACHINE_NONE, l->label_of[loop->header] - 1,
                   MACHINE_NONE);
      }
    }
    new_place[i] = (uint32_t)f->count;
    if (l->moved_to && l->moved_to[i]) {
      continue;
    }
    MachineOp op = old[i];
    send(l, &op, l->loop_of[block]);
    add(f, &op);
  }
  new_place[count] = (uint32_t)f->count;
  for (size_t k = 0; k < label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = new_place[f->labels[k]];
    }
  }
  free(old);
}

static int has_loop(const MachineFunction *f) {
  int back = 0;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0; /* What was written before a longjmp has to be in its place. */
    }
    back |= (op->op == MO_JUMP && f->labels[op->a] <= i) ||
            (op->op == MO_BRANCH && (f->labels[op->b] <= i || f->labels[op->c] <= i)) ||
            op->op == MO_SWITCH;
  }
  return back;
}

void machine_loops(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  Loops l = {.m = m, .u = u, .f = f};
  if (!has_loop(f)) {
    return;
  }
  find_loops(&l);
  if (!l.count) {
    return;
  }
  find_effects(&l);
  int any = 0;
  for (uint32_t k = 0; k < l.count; k++) {
    find_test(&l, k);
    any |= l.loops[k].copies != 0;
  }
  if (any) {
    size_t registers = f->register_count + (size_t)1;
    Test test = {NEW(m, uint32_t, registers), NEW(m, uint32_t, registers),
                 NEW(m, uint32_t, registers), NEW(m, unsigned char, registers),
                 NEW(m, unsigned char, registers)};
    for (size_t i = 0; i < f->count; i++) {
      machine_reads(f, f->code + i, count_read, test.all_reads);
    }
    rewrite(&l, &test);
    find_loops(&l);
    find_effects(&l);
  }
  l.moved_to = NEW(m, uint32_t, f->count + 1);
  l.write_count = 0;
  find_writes(&l);
  move_out(&l);
  pack_stores(&l);
  any = 0;
  for (uint32_t k = 0; k < l.count; k++) {
    l.loops[k].copies = 0;
    any |= l.loops[k].moved != NULL;
  }
  if (any) {
    rewrite(&l, NULL);
  }
}
