/* Calculates two floats at once, in the two lanes of a vector.
 *
 * It starts at two stores to neighbouring places, such as x and y of a point, and at
 * two divisions or square roots that do not need each other. From there it goes back
 * through what they calculate as long as both sides do the same. Where they part, two
 * registers become a vector, and where something else needs a side alone, it takes that
 * out again. All this has to cost less than it saves.
 *
 * The operations of a block then get a new order, in which nothing comes before what it
 * needs. Divisions and square roots begin as early as they can, since the processor has
 * other work to do until they are done. */
#include "facts.h"

enum {
  MOST_OPS = 1024,     /* operations that get a new order together */
  MOST_ACCESSES = 256, /* loads and stores among them */
  MOST_APART = 256,    /* operations between two sides */
  MOST_DEEP = 40,      /* operations on the way to a value */
  MOST_EARLY = 16,     /* slow operations that begin before the others */
  MOST_KNOWN = 48, /* vectors that are looked through for one that is there already */
  NOWHERE = -1000
};

/* What an operation reads: the result of another one of the window, or what a register
 * has in front of it. */
typedef struct {
  uint32_t from; /* the operation plus one, or 0 */
  uint32_t reg;
} Value;

/* The two values that become a vector. */
typedef struct {
  Value low, high;
} Lanes;

/* Two operations that become one. */
typedef struct {
  uint32_t ops[2]; /* for the low and the high lane */
  Lanes sides[2];  /* its operands */
  uint32_t vector; /* the register with the results once it is written, */
  uint32_t second; /* and one with the high lane in both, or MACHINE_NONE */
} Pair;

typedef struct {
  uint32_t op, next; /* the next one plus one */
  int is_result;     /* It is needed for its result, not only for the order. */
} Link;

typedef struct {
  Lanes lanes;
  uint32_t vector;
} Known;

/* The new operations of a block, in Pairs.made, if there are some. */
typedef struct {
  uint32_t first, end;
} Written;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  MachineFacts facts; /* What is written is the function itself. */
  uint32_t *reads;    /* how many operations read each register */
  MachineOp *made;
  size_t made_count, made_capacity;
  /* The window: some operations of a block that can change their order. */
  const MachineOp *ops;
  uint32_t first, count;
  uint32_t window;      /* its number, */
  uint32_t *seen_in;    /* and the last one that saw each register */
  uint32_t *written_at; /* there: the operation that wrote it plus one */
  uint32_t *readers;    /* there: who read it since, in LINKS plus one */
  uint32_t accesses[MOST_ACCESSES], access_count;
  uint32_t needs[MOST_OPS];           /* what each one needs, in LINKS plus one */
  uint32_t users[MOST_OPS];           /* who reads its result, in LINKS plus one */
  Value operands[MOST_OPS][2];        /* a and b */
  unsigned char is_outside[MOST_OPS]; /* Something behind the window reads it. */
  unsigned char is_done[MOST_OPS];
  uint32_t pair_of[MOST_OPS]; /* plus one */
  uint32_t mark[MOST_OPS], marks;
  Link *links;
  size_t link_count, link_capacity;
  Pair pairs[MOST_OPS / 2];
  uint32_t pair_count;
  Known known[MOST_OPS];
  uint32_t known_count;
} Pairs;

/* ---------- the window ---------- */

static void link_to(Pairs *p, uint32_t *list, uint32_t op, int is_result) {
  p->links = machine_longer(p->m, p->links, p->link_count, &p->link_capacity,
                            sizeof *p->links);
  p->links[p->link_count++] = (Link){op, *list, is_result};
  *list = (uint32_t)p->link_count;
}

static void see(Pairs *p, uint32_t r) {
  if (p->seen_in[r] != p->window) {
    p->seen_in[r] = p->window;
    p->written_at[r] = p->readers[r] = 0;
  }
}

typedef struct {
  Pairs *p;
  uint32_t op;
} Reader;

static void see_read(void *data, uint32_t *reg) {
  const Reader *reader = data;
  Pairs *p = reader->p;
  see(p, *reg);
  uint32_t from = p->written_at[*reg];
  if (from) {
    link_to(p, p->needs + reader->op, from - 1, 1);
    link_to(p, p->users + (from - 1), reader->op, 1);
  }
  link_to(p, p->readers + *reg, reader->op, 1);
}

static Value value_in(Pairs *p, uint32_t r) {
  if (r == MACHINE_NONE) {
    return (Value){0, r};
  }
  see(p, r);
  return (Value){p->written_at[r], r};
}

/* Operation I writes R: after all that need what was there. */
static void see_write(Pairs *p, uint32_t r, uint32_t i) {
  see(p, r);
  uint32_t before = p->written_at[r];
  if (before) {
    link_to(p, p->needs + i, before - 1, 0);
    /* Who reads the register later gets another value. */
    p->is_outside[before - 1] = 0;
  }
  for (uint32_t k = p->readers[r]; k; k = p->links[k - 1].next) {
    if (p->links[k - 1].op != i) {
      link_to(p, p->needs + i, p->links[k - 1].op, 0);
    }
  }
  p->readers[r] = 0;
  p->written_at[r] = i + 1;
  p->is_outside[i] = 1;
}

/* Operation I comes after all loads and stores that touch the same bytes, unless both
 * only read them. */
static void see_access(Pairs *p, uint32_t i) {
  const MachineOp *op = p->ops + i;
  for (uint32_t k = 0; k < p->access_count; k++) {
    uint32_t at = p->accesses[k];
    const MachineOp *other = p->ops + at;
    int meet;
    if (other->op == MO_STORE) {
      meet = machine_overlap(&p->facts, p->u, p->first + at, op, V_NONE);
    } else {
      meet = op->op == MO_STORE &&
             machine_overlap(&p->facts, p->u, p->first + i, other, p->first + at);
    }
    if (meet) {
      link_to(p, p->needs + i, at, 0);
    }
  }
  p->accesses[p->access_count++] = i;
}

/* Reads the COUNT operations of the function from FIRST on. */
static void see_window(Pairs *p, uint32_t first, uint32_t count) {
  p->ops = p->f->code + first;
  p->first = first;
  p->count = count;
  p->window++;
  p->marks = p->pair_count = p->known_count = p->access_count = 0;
  p->link_count = 0;
  memset(p->needs, 0, count * sizeof *p->needs);
  memset(p->users, 0, count * sizeof *p->users);
  memset(p->pair_of, 0, count * sizeof *p->pair_of);
  memset(p->mark, 0, count * sizeof *p->mark);
  memset(p->is_done, 0, count);
  memset(p->is_outside, 0, count);
  for (uint32_t i = 0; i < count; i++) {
    MachineOp op = p->ops[i];
    Reader reader = {p, i};
    p->operands[i][0] = p->operands[i][1] = (Value){0, MACHINE_NONE};
    if (op.op == MO_LOAD || op.op == MO_STORE || op.op == MO_SQRT ||
        (op.op >= MO_ADD && op.op <= MO_DIV)) {
      p->operands[i][0] = value_in(p, op.a);
      p->operands[i][1] = value_in(p, op.b);
    }
    machine_reads(p->f, &op, see_read, &reader);
    if (op.op == MO_LOAD || op.op == MO_STORE) {
      see_access(p, i);
    }
    if (op.to != MACHINE_NONE) {
      see_write(p, op.to, i);
      now_writes(&p->facts, op.to, first + i);
    }
    if (op.op == MO_OVERFLOW) {
      see_write(p, op.c, i);
      now_writes(&p->facts, op.c, first + i);
    }
  }
  /* A result that all operations find here is not needed behind the window. */
  for (uint32_t i = 0; i < count; i++) {
    uint32_t r = p->ops[i].to, here = 0;
    for (uint32_t k = p->users[i]; k; k = p->links[k - 1].next) {
      here++;
    }
    if (r != MACHINE_NONE && p->facts.writes[r] == 1 && here == p->reads[r]) {
      p->is_outside[i] = 0;
    }
  }
}

/* ---------- what can go together ---------- */

/* The bits of the number that V is, if it is one. */
static int is_constant(const Pairs *p, Value v, int64_t *bits) {
  uint32_t d = v.from ? p->first + v.from - 1 : p->facts.def[v.reg];
  if (d == V_NONE || (!v.from && p->facts.writes[v.reg] != 1) ||
      p->f->code[d].op != MO_CONST) {
    return 0;
  }
  *bits = p->f->code[d].value;
  return 1;
}

static int is_same(const Pairs *p, Value a, Value b) {
  int64_t x, y;
  return (a.from == b.from && a.reg == b.reg) ||
         (is_constant(p, a, &x) && is_constant(p, b, &y) && x == y);
}

/* The symbol or stack object that V is an address in, or NULL. */
static const MachineOp *object_of(const Pairs *p, Value v) {
  uint32_t d = p->facts.def[v.reg];
  const MachineOp *op = d == V_NONE ? NULL : p->f->code + d;
  return op && p->facts.writes[v.reg] == 1 &&
                 (op->op == MO_SYMBOL || op->op == MO_STACK)
             ? op
             : NULL;
}

/* How many bytes the place of the load or store Y is behind that of X, or NOWHERE. */
static int64_t distance(const Pairs *p, uint32_t x, uint32_t y) {
  Value a = p->operands[x][0], b = p->operands[y][0];
  uint64_t apart = (uint64_t)p->ops[y].value - (uint64_t)p->ops[x].value;
  if (a.from == b.from && a.reg == b.reg) {
    return (int64_t)apart;
  }
  const MachineOp *of_a = object_of(p, a), *of_b = object_of(p, b);
  if (!of_a || !of_b || of_a->op != of_b->op || of_a->a != of_b->a) {
    return NOWHERE;
  }
  return (int64_t)(apart + (uint64_t)of_b->value - (uint64_t)of_a->value);
}

static int is_slow(const MachineOp *op) {
  return op->type == MT_F64 && (op->op == MO_DIV || op->op == MO_SQRT);
}

/* Whether operations X and Y, for the low and the high lane, do the same. */
static int is_alike(const Pairs *p, uint32_t x, uint32_t y) {
  const MachineOp *a = p->ops + x, *b = p->ops + y;
  if (x == y || a->op != b->op || p->pair_of[x] || p->pair_of[y] ||
      (x < y ? y - x : x - y) > MOST_APART) {
    return 0;
  }
  switch (a->op) {
  case MO_LOAD:
    return a->kind == ML_F64 && b->kind == ML_F64 && distance(p, x, y) == 8;
  case MO_STORE:
    return a->kind == MS_F64 && b->kind == MS_F64 && distance(p, x, y) == 8;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_DIV:
  case MO_SQRT:
    return a->type == MT_F64 && b->type == MT_F64;
  default:
    return 0;
  }
}

/* Whether what operation I needs leads to one with the mark GOAL. */
static int leads_to(Pairs *p, uint32_t i, uint32_t goal) {
  for (uint32_t k = p->needs[i]; k; k = p->links[k - 1].next) {
    uint32_t need = p->links[k - 1].op;
    if (p->mark[need] == goal) {
      return 1;
    }
    if (p->mark[need] == goal + 1) {
      continue;
    }
    p->mark[need] = goal + 1;
    if (leads_to(p, need, goal)) {
      return 1;
    }
    if (p->pair_of[need]) {
      const Pair *pair = p->pairs + p->pair_of[need] - 1;
      uint32_t other = pair->ops[pair->ops[0] == need];
      if (p->mark[other] != goal + 1) {
        if (p->mark[other] == goal) {
          return 1;
        }
        p->mark[other] = goal + 1;
        if (leads_to(p, other, goal)) {
          return 1;
        }
      }
    }
  }
  return 0;
}

/* Whether neither X nor Y has to come before the other one. */
static int is_apart(Pairs *p, uint32_t x, uint32_t y) {
  uint32_t goal = p->marks + 1;
  p->marks += 2;
  p->mark[x] = p->mark[y] = goal;
  return !leads_to(p, x, goal) && !leads_to(p, y, goal);
}

/* ---------- what it saves ---------- */

/* The pair whose lanes these are, or NULL. */
static const Pair *pair_with(const Pairs *p, Lanes lanes) {
  uint32_t n = lanes.low.from ? p->pair_of[lanes.low.from - 1] : 0;
  const Pair *pair = p->pairs + n - 1;
  return n && lanes.high.from && pair->ops[0] == lanes.low.from - 1 &&
                 pair->ops[1] == lanes.high.from - 1
             ? pair
             : NULL;
}

/* Whether another pair needs the same vector. */
static int is_wanted(const Pairs *p, Lanes lanes) {
  uint32_t least = p->pair_count > MOST_KNOWN ? p->pair_count - MOST_KNOWN : 0;
  for (uint32_t n = p->pair_count; n-- > least;) {
    for (int k = 0; k < 2; k++) {
      Lanes side = p->pairs[n].sides[k];
      if (side.low.reg != MACHINE_NONE && is_same(p, side.low, lanes.low) &&
          is_same(p, side.high, lanes.high)) {
        return 1;
      }
    }
  }
  return 0;
}

static int join(Pairs *p, uint32_t x, uint32_t y, int depth);

/* What it saves, in half operations, to have LANES as a vector. */
static int save_side(Pairs *p, Lanes lanes, int depth) {
  enum { TO_BUILD = -2 }; /* a vector of two registers */

  int64_t bits;
  if (pair_with(p, lanes) || is_wanted(p, lanes)) {
    return 0;
  }
  if (is_same(p, lanes.low, lanes.high)) {
    return is_constant(p, lanes.low, &bits) ? TO_BUILD / 2 : TO_BUILD;
  }
  if (!depth || !lanes.low.from || !lanes.high.from ||
      !is_alike(p, lanes.low.from - 1, lanes.high.from - 1)) {
    return TO_BUILD;
  }
  uint32_t before = p->pair_count;
  int saved = join(p, lanes.low.from - 1, lanes.high.from - 1, depth - 1);
  if (saved > TO_BUILD) {
    return saved;
  }
  while (p->pair_count > before) {
    const Pair *pair = p->pairs + --p->pair_count;
    p->pair_of[pair->ops[0]] = p->pair_of[pair->ops[1]] = 0;
  }
  return TO_BUILD;
}

/* Whether the operands of X go better with those of Y the other way around. */
static int swaps(const Pairs *p, uint32_t x, uint32_t y) {
  const Value *a = p->operands[x], *b = p->operands[y];
  if (p->ops[x].op != MO_ADD && p->ops[x].op != MO_MUL) {
    return 0;
  }
  int fits[2];
  for (int k = 0; k < 2; k++) {
    Lanes lanes = {a[0], b[k]};
    fits[k] = pair_with(p, lanes) || is_same(p, a[0], b[k]) ||
              (a[0].from && b[k].from && is_alike(p, a[0].from - 1, b[k].from - 1));
  }
  return !fits[0] && fits[1];
}

/* Makes a pair of X and Y and of what they need. Returns how many half operations that
 * saves, or NOWHERE. */
static int join(Pairs *p, uint32_t x, uint32_t y, int depth) {
  enum { SLOW = 6, LOADED = 1, CALCULATED = 2 };

  if (p->pair_count == MOST_OPS / 2 || !is_apart(p, x, y)) {
    return NOWHERE;
  }
  uint32_t n = p->pair_count++;
  const MachineOp *op = p->ops + x;
  const Value *a = p->operands[x], *b = p->operands[y];
  Lanes none = {{0, MACHINE_NONE}, {0, MACHINE_NONE}};
  p->pairs[n] = (Pair){{x, y}, {none, none}, MACHINE_NONE, MACHINE_NONE};
  p->pair_of[x] = p->pair_of[y] = n + 1;
  if (op->op == MO_LOAD) {
    return LOADED; /* A single float is often a part of the next operation. */
  }
  int saved = is_slow(op) ? SLOW : CALCULATED;
  Lanes sides[2] = {none, none};
  if (op->op == MO_STORE) {
    sides[0] = (Lanes){a[1], b[1]};
  } else if (op->op == MO_SQRT) {
    sides[0] = (Lanes){a[0], b[0]};
  } else {
    int crossed = swaps(p, x, y);
    sides[0] = (Lanes){a[0], b[crossed]};
    sides[1] = (Lanes){a[1], b[!crossed]};
  }
  for (int k = 0; k < 2; k++) {
    if (sides[k].low.reg != MACHINE_NONE) {
      saved += save_side(p, sides[k], depth);
      p->pairs[n].sides[k] = sides[k];
    }
  }
  return saved;
}

/* The lane of a pair that V is in plus one, or 0. */
static unsigned lane_of(const Pairs *p, Value v) {
  uint32_t n = v.from ? p->pair_of[v.from - 1] : 0;
  return n ? 1u + (p->pairs[n - 1].ops[1] == v.from - 1) : 0;
}

/* Whether a vector of LANES comes from vectors alone. */
static int is_shuffled(const Pairs *p, Lanes lanes) {
  unsigned low = lane_of(p, lanes.low), high = lane_of(p, lanes.high);
  return pair_with(p, lanes) || (low && low == high);
}

/* Whether operation I needs the result of FROM in a register of its own. */
static int takes_alone(const Pairs *p, uint32_t i, uint32_t from) {
  if (!p->pair_of[i]) {
    return 1;
  }
  const Pair *pair = p->pairs + p->pair_of[i] - 1;
  if (p->ops[i].op == MO_LOAD) {
    return 1;
  }
  for (int k = 0; k < 2; k++) {
    Lanes side = pair->sides[k];
    if ((side.low.from == from + 1 || side.high.from == from + 1) &&
        !is_shuffled(p, side)) {
      return 1;
    }
  }
  return 0;
}

static int is_alone(const Pairs *p, uint32_t i) {
  if (p->is_outside[i]) {
    return 1;
  }
  for (uint32_t k = p->users[i]; k; k = p->links[k - 1].next) {
    if (takes_alone(p, p->links[k - 1].op, i)) {
      return 1;
    }
  }
  return 0;
}

/* Joins X and Y if that saves something. */
static int try_pair(Pairs *p, uint32_t x, uint32_t y) {
  enum { TO_TAKE_OUT = 2, LEAST = 2 };

  uint32_t before = p->pair_count;
  if (!is_alike(p, x, y)) {
    return 0;
  }
  int saved = join(p, x, y, MOST_DEEP), calculates = 0;
  for (uint32_t n = before; n < p->pair_count; n++) {
    uint32_t high = p->pairs[n].ops[1];
    if (p->ops[high].op != MO_STORE && is_alone(p, high)) {
      saved -= TO_TAKE_OUT;
    }
    calculates |= p->ops[high].op != MO_STORE && p->ops[high].op != MO_LOAD;
  }
  if (saved >= LEAST && calculates) {
    return 1;
  }
  while (p->pair_count > before) {
    const Pair *pair = p->pairs + --p->pair_count;
    p->pair_of[pair->ops[0]] = p->pair_of[pair->ops[1]] = 0;
  }
  return 0;
}

static void find_pairs(Pairs *p) {
  for (uint32_t i = 0; i < p->count; i++) {
    if (p->ops[i].op != MO_STORE || p->ops[i].kind != MS_F64) {
      continue;
    }
    uint32_t least = i > MOST_APART ? i - MOST_APART : 0;
    for (uint32_t k = i; k-- > least && !p->pair_of[i];) {
      if (p->ops[k].op == MO_STORE && !p->pair_of[k]) {
        int64_t apart = distance(p, k, i);
        if (apart == 8 || apart == -8) {
          try_pair(p, apart < 0 ? i : k, apart < 0 ? k : i);
        }
      }
    }
  }
  static const unsigned char slow[2] = {MO_DIV, MO_SQRT};
  for (int which = 0; which < 2; which++) {
    for (uint32_t i = 0; i < p->count; i++) {
      if (p->ops[i].op != slow[which] || p->ops[i].type != MT_F64) {
        continue;
      }
      for (uint32_t k = i + 1; k < p->count && k - i <= MOST_APART && !p->pair_of[i];
           k++) {
        if (p->ops[k].op == slow[which]) {
          try_pair(p, i, k);
        }
      }
    }
  }
}

/* ---------- writing ---------- */

static MachineOp *write(Pairs *p, MachineOp op) {
  p->made =
      machine_longer(p->m, p->made, p->made_count, &p->made_capacity, sizeof *p->made);
  p->made[p->made_count] = op;
  return p->made + p->made_count++;
}

static uint32_t write_vector(Pairs *p, uint32_t line, unsigned kind, uint32_t a,
                             uint32_t b) {
  uint32_t to = machine_register(p->f, MT_V128);
  write(p, (MachineOp){.op = MO_VECTOR,
                       .type = MT_V128,
                       .kind = (unsigned char)kind,
                       .line = line,
                       .to = to,
                       .a = a,
                       .b = b,
                       .c = MACHINE_NONE});
  return to;
}

static uint32_t write_shuffle(Pairs *p, uint32_t line, uint32_t vector, int64_t how) {
  uint32_t to = write_vector(p, line, MX_SHUFFLE_32, vector, MACHINE_NONE);
  p->made[p->made_count - 1].value = how;
  return to;
}

/* A vector with the high lane of PAIR in both. */
static uint32_t second_of(Pairs *p, uint32_t line, Pair *pair) {
  enum { HIGH_TWICE = 0xee };

  if (pair->second == MACHINE_NONE) {
    pair->second = write_shuffle(p, line, pair->vector, HIGH_TWICE);
  }
  return pair->second;
}

/* A register whose lowest lane is V. */
static uint32_t alone(Pairs *p, uint32_t line, Value v) {
  unsigned lane = lane_of(p, v);
  if (!lane) {
    return v.reg;
  }
  Pair *pair = p->pairs + p->pair_of[v.from - 1] - 1;
  return lane == 1 ? pair->vector : second_of(p, line, pair);
}

static uint32_t make_vector(Pairs *p, uint32_t line, Lanes lanes) {
  enum { LOW_TWICE = 0x44 };

  unsigned low = lane_of(p, lanes.low), high = lane_of(p, lanes.high);
  Pair *a = low ? p->pairs + p->pair_of[lanes.low.from - 1] - 1 : NULL;
  Pair *b = high ? p->pairs + p->pair_of[lanes.high.from - 1] - 1 : NULL;
  if (is_same(p, lanes.low, lanes.high)) {
    return low == 2   ? second_of(p, line, a)
           : low == 1 ? write_shuffle(p, line, a->vector, LOW_TWICE)
                      : write_vector(p, line, MX_SET1_F64, lanes.low.reg, MACHINE_NONE);
  }
  if (low == 2 && high == 2) {
    return write_vector(p, line, MX_HIGH_F64, a->vector, b->vector);
  }
  return write_vector(p, line, MX_PAIR_F64, alone(p, line, lanes.low),
                      alone(p, line, lanes.high));
}

/* A register with LANES. */
static uint32_t vector_of(Pairs *p, uint32_t line, Lanes lanes) {
  const Pair *pair = pair_with(p, lanes);
  if (pair) {
    return pair->vector;
  }
  uint32_t least = p->known_count > MOST_KNOWN ? p->known_count - MOST_KNOWN : 0;
  for (uint32_t n = p->known_count; n-- > least;) {
    if (is_same(p, p->known[n].lanes.low, lanes.low) &&
        is_same(p, p->known[n].lanes.high, lanes.high)) {
      return p->known[n].vector;
    }
  }
  uint32_t vector = make_vector(p, line, lanes);
  if (p->known_count < MOST_OPS) {
    p->known[p->known_count++] = (Known){lanes, vector};
  }
  return vector;
}

static void write_pair(Pairs *p, Pair *pair) {
  static const unsigned char kinds[] = {MX_ADD_F64, MX_SUB_F64, MX_MUL_F64, MX_DIV_F64};

  MachineOp op = p->ops[pair->ops[0]];
  uint32_t sides[2] = {MACHINE_NONE, MACHINE_NONE};
  for (int k = 0; k < 2; k++) {
    if (pair->sides[k].low.reg != MACHINE_NONE) {
      sides[k] = vector_of(p, op.line, pair->sides[k]);
    }
  }
  if (op.op == MO_STORE) {
    op.b = sides[0];
    op.kind = MS_V128;
    op.type = MT_V128;
    op.aliases = 1;
    write(p, op);
    return;
  }
  if (op.op == MO_LOAD) {
    op.to = pair->vector = machine_register(p->f, MT_V128);
    op.kind = ML_V128;
    op.type = MT_V128;
    op.aliases = 1;
    write(p, op);
  } else {
    pair->vector =
        write_vector(p, op.line, op.op == MO_SQRT ? MX_SQRT_F64 : kinds[op.op - MO_ADD],
                     sides[0], sides[1]);
  }
  for (int lane = 0; lane < 2; lane++) {
    if (p->is_outside[pair->ops[lane]]) {
      uint32_t from = lane ? second_of(p, op.line, pair) : pair->vector;
      write_vector(p, op.line, MX_FIRST_F64, from, MACHINE_NONE);
      p->made[p->made_count - 1].to = p->ops[pair->ops[lane]].to;
    }
  }
}

typedef struct {
  Pairs *p;
  uint32_t op;
} User;

/* What a pair calculates stays in its vector. */
static void use_lane(void *data, uint32_t *reg) {
  const User *user = data;
  Pairs *p = user->p;
  for (uint32_t k = p->needs[user->op]; k; k = p->links[k - 1].next) {
    uint32_t from = p->links[k - 1].op;
    if (p->links[k - 1].is_result && p->ops[from].to == *reg && p->pair_of[from] &&
        !p->is_outside[from]) {
      Value v = {from + 1, *reg};
      *reg = alone(p, p->ops[user->op].line, v);
      return;
    }
  }
}

/* Writes operation I after all that it needs. */
static void write_all(Pairs *p, uint32_t i) {
  if (p->is_done[i]) {
    return;
  }
  Pair *pair = p->pair_of[i] ? p->pairs + p->pair_of[i] - 1 : NULL;
  uint32_t ops[2] = {pair ? pair->ops[0] : i, pair ? pair->ops[1] : i};
  p->is_done[ops[0]] = p->is_done[ops[1]] = 1;
  for (int lane = 0; lane < (pair ? 2 : 1); lane++) {
    for (uint32_t k = p->needs[ops[lane]]; k; k = p->links[k - 1].next) {
      write_all(p, p->links[k - 1].op);
    }
  }
  if (pair) {
    write_pair(p, pair);
    return;
  }
  MachineOp op = p->ops[i];
  User user = {p, i};
  machine_reads(p->f, &op, use_lane, &user);
  write(p, op);
}

/* Writes the slow operations from I on that begin early. */
static void write_early(Pairs *p, uint32_t i) {
  for (uint32_t k = i, count = 0; k < p->count && count < MOST_EARLY; k++) {
    if (is_slow(p->ops + k) && !p->is_done[k]) {
      write_all(p, k);
      count++;
    }
  }
}

static void write_window(Pairs *p) {
  for (uint32_t i = 0; i < p->count; i++) {
    if (!i || (is_slow(p->ops + i) && !p->is_done[i])) {
      write_early(p, i);
    }
    write_all(p, i);
  }
}

/* ---------- the function ---------- */

/* Whether nothing goes past OP. */
static int is_wall(const MachineOp *op) {
  return op->is_volatile || (op->op > MO_STORE && op->op != MO_VECTOR);
}

/* Goes through the operations from FIRST to END of a block between two walls. Returns
 * whether it found pairs, which are then in p->made. */
static int do_window(Pairs *p, uint32_t first, uint32_t end) {
  uint32_t stores = 0, slow = 0;
  for (uint32_t i = first; i < end; i++) {
    const MachineOp *op = p->f->code + i;
    stores += op->op == MO_STORE && op->kind == MS_F64;
    slow += is_slow(op);
  }
  if (stores < 2 && slow < 2) {
    for (uint32_t i = first; i < end; i++) {
      const MachineOp *op = p->f->code + i;
      if (op->to != MACHINE_NONE) {
        now_writes(&p->facts, op->to, i);
      }
      if (op->op == MO_OVERFLOW) {
        now_writes(&p->facts, op->c, i);
      }
    }
    return 0;
  }
  see_window(p, first, end - first);
  find_pairs(p);
  if (p->pair_count) {
    write_window(p);
  }
  return p->pair_count != 0;
}

/* Goes through block K. */
static Written do_block(Pairs *p, uint32_t k) {
  const MachineBlock *b = p->facts.flow.blocks + k;
  const MachineOp *code = p->f->code;
  Written written = {(uint32_t)p->made_count, 0};
  int any = 0;
  p->facts.block = k;
  p->facts.block_start = b->first;
  for (uint32_t i = b->first; i < b->end;) {
    uint32_t end = i, accesses = 0;
    while (end < b->end && end - i < MOST_OPS && accesses < MOST_ACCESSES &&
           !is_wall(code + end)) {
      accesses += code[end].op == MO_LOAD || code[end].op == MO_STORE;
      end++;
    }
    int found = end > i && do_window(p, i, end);
    any |= found;
    for (; !found && i < end; i++) {
      write(p, code[i]);
    }
    if (end < b->end && is_wall(code + end)) {
      write(p, code[end]);
      if (code[end].to != MACHINE_NONE) {
        now_writes(&p->facts, code[end].to, end);
      }
      end++;
    }
    i = end;
  }
  if (!any) {
    p->made_count = written.first;
  }
  written.end = (uint32_t)p->made_count;
  return written;
}

/* Puts what is new into the function. */
static void put_back(Pairs *p, const Written *written) {
  MachineFunction *f = p->f;
  const MachineFlow *flow = &p->facts.flow;
  MachineOp *old = f->code;
  uint32_t count = (uint32_t)f->count;
  uint32_t *places = NEW(p->m, uint32_t, flow->count + (size_t)1);
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t k = 0; k < flow->count; k++) {
    int is_new = written[k].end > written[k].first;
    const MachineOp *from =
        is_new ? p->made + written[k].first : old + flow->blocks[k].first;
    uint32_t most = is_new ? written[k].end - written[k].first
                           : flow->blocks[k].end - flow->blocks[k].first;
    places[k] = (uint32_t)f->count;
    for (uint32_t n = 0; n < most; n++) {
      *machine_op(f, MO_NOTHING, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = from[n];
    }
  }
  for (size_t n = 0; n < f->label_count; n++) {
    f->labels[n] = f->labels[n] < count ? places[flow->label_block[n]] : MACHINE_NONE;
  }
  free(old);
}

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether F has something that could go together. */
static int look(const MachineFunction *f) {
  uint32_t stores = 0, slow = 0;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    stores += op->op == MO_STORE && op->kind == MS_F64;
    slow += is_slow(op);
  }
  return stores > 1 || slow > 1;
}

static void count_uses(Pairs *p) {
  MachineFunction *f = p->f;
  size_t registers = f->register_count + (size_t)1;
  p->facts.writes = NEW(p->m, uint32_t, registers);
  p->reads = NEW(p->m, uint32_t, registers);
  for (uint32_t r = 0; r < f->parameter_count; r++) {
    p->facts.writes[r] = 1;
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, count_read, p->reads);
    if (op->to != MACHINE_NONE) {
      p->facts.writes[op->to]++;
    }
    if (op->op == MO_OVERFLOW) {
      p->facts.writes[op->c]++;
    }
  }
}

/* Returns whether it changed F. */
int machine_pairs(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  if (!look(f)) {
    return 0;
  }
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Pairs *p = RAW(m, Pairs, 1);
  *p = (Pairs){.m = m, .u = u, .f = f, .facts = {.function = f, .out = f->code}};
  count_uses(p);
  machine_flow(m, f, &p->facts.flow);
  const MachineFlow *flow = &p->facts.flow;
  p->facts.def = RAW(m, uint32_t, registers);
  memset(p->facts.def, 0xff, registers * sizeof *p->facts.def);
  p->facts.def_block = NEW(m, uint32_t, registers);
  p->seen_in = NEW(m, uint32_t, registers);
  p->written_at = NEW(m, uint32_t, registers);
  p->readers = NEW(m, uint32_t, registers);
  Written *written = NEW(m, Written, flow->count + (size_t)1);
  uint32_t *sorted = NEW(m, uint32_t, flow->count + (size_t)1), count = 0;
  for (uint32_t k = 0; k < flow->count; k++) {
    if (flow->blocks[k].order) {
      sorted[flow->blocks[k].order - 1] = k;
      count++;
    }
  }
  int any = 0;
  for (uint32_t n = 0; n < count; n++) {
    written[sorted[n]] = do_block(p, sorted[n]);
    any |= written[sorted[n]].end > written[sorted[n]].first;
  }
  if (any) {
    put_back(p, written);
  }
  machine_back(m, mark);
  return any;
}
