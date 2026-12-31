/* Finds between which numbers the 32-bit integers of a function stay, above all the
 * counters of its loops. One that is never negative needs no step to become an i64, and
 * the number in p[i + 1] becomes a part of the address. A load or store of table[i]
 * says something about I as well, if the table has a known size. */
#include "facts.h"

typedef struct {
  int64_t least, most; /* no number at all if LEAST is above MOST */
} Range;

static const Range any_number = {INT32_MIN, INT32_MAX}, no_number = {1, 0};

/* How a block ends: with a jump to TARGET if side 0 WHICH side 1. */
typedef struct {
  int is_test;
  uint32_t target;
  unsigned which;
  uint32_t slot[2]; /* that has the value of each side, plus one, or 0 */
  Range side[2];
} Test;

typedef struct {
  const MachineUnit *unit;
  MachineFunction *f;
  const MachineOp *code; /* the operations, also after F gets new ones */
  MachineFlow flow;
  uint32_t *writes, *reads;
  uint32_t *last;     /* the operation that wrote each register last */
  uint32_t *block_of; /* the block of a register's only write */
  uint32_t *slot;     /* of an i32 that several operations write, plus one */
  uint32_t *copy;     /* the register that last became a copy of each register */
  Range *range;       /* what the only write of a register gives */
  char *exact;        /* That calculation never wraps. */
  uint32_t slots;
  Range *before, *after, *now; /* the slots: around each block and in the current one */
  Test *tests;
  char *reached;
  int narrows, changed;
} Ranges;

static int is_empty(Range r) {
  return r.least > r.most;
}

static int is_same(Range a, Range b) {
  return a.least == b.least && a.most == b.most;
}

static Range both(Range a, Range b) {
  if (is_empty(a) || is_empty(b)) {
    return is_empty(a) ? b : a;
  }
  return (Range){a.least < b.least ? a.least : b.least,
                 a.most > b.most ? a.most : b.most};
}

static Range common(Range a, Range b) {
  return (Range){a.least > b.least ? a.least : b.least,
                 a.most < b.most ? a.most : b.most};
}

/* ---------- operations ---------- */

/* What operation AT in block K reads in register R. */
static Range range_of(const Ranges *s, uint32_t r, uint32_t at, uint32_t k) {
  if (s->f->types[r] != MT_I32) {
    return any_number;
  }
  if (s->slot[r]) {
    return s->now[s->slot[r] - 1];
  }
  if (s->writes[r] != 1 || r < s->f->parameter_count) {
    return any_number;
  }
  uint32_t from = s->block_of[r];
  int is_before =
      from == k ? s->last[r] < at
                : s->flow.blocks[from].order && machine_dominates(&s->flow, from, k);
  return is_before ? s->range[r] : any_number;
}

/* RANGE if an i32 has room for it, and then the calculation is exact. */
static Range fitting(Range range, char *exact) {
  *exact = range.least >= INT32_MIN && range.most <= INT32_MAX;
  return *exact ? range : any_number;
}

static Range product(Range a, Range b, char *exact) {
  int64_t x = a.least * b.least, y = a.least * b.most;
  int64_t z = a.most * b.least, w = a.most * b.most;
  return fitting(
      both(both((Range){x, x}, (Range){y, y}), both((Range){z, z}, (Range){w, w})),
      exact);
}

/* The least number of the form 2^n - 1 that is not below VALUE. */
static int64_t with_all_bits(int64_t value) {
  int64_t bits = 0;
  while (bits < value) {
    bits = 2 * bits + 1;
  }
  return bits;
}

static Range of_pair(const MachineOp *op, Range a, Range b, char *exact) {
  int is_number = b.least == b.most, positive = a.least >= 0 && b.least >= 0;
  int64_t count = b.least & 31, most = a.most < b.most ? a.most : b.most;
  switch (op->op) {
  case MO_ADD:
    return fitting((Range){a.least + b.least, a.most + b.most}, exact);
  case MO_SUB:
    return fitting((Range){a.least - b.most, a.most - b.least}, exact);
  case MO_MUL:
    return product(a, b, exact);
  case MO_SHL:
    return is_number
               ? product(a, (Range){INT64_C(1) << count, INT64_C(1) << count}, exact)
               : any_number;
  case MO_SHR:
    if (a.least >= 0) {
      return is_number ? (Range){a.least >> count, a.most >> count}
                       : (Range){0, a.most};
    }
    return is_number && count ? (Range){0, UINT32_MAX >> count} : any_number;
  case MO_SAR:
    if (is_number) {
      return (Range){a.least >> count, a.most >> count};
    }
    return a.least >= 0 ? (Range){0, a.most} : any_number;
  case MO_AND:
    if (a.least < 0 && b.least < 0) {
      return any_number;
    }
    return (Range){0, positive ? most : a.least >= 0 ? a.most : b.most};
  case MO_OR:
  case MO_XOR:
    return positive ? (Range){0, with_all_bits(a.most > b.most ? a.most : b.most)}
                    : any_number;
  case MO_DIV:
  case MO_UDIV:
    return a.least >= 0 && b.least > 0 ? (Range){0, a.most} : any_number;
  case MO_REM:
    if (b.least <= 0) {
      return any_number;
    }
    return (Range){a.least >= 0 ? 0 : 1 - b.most, b.most - 1};
  case MO_UREM:
    return b.least > 0 ? (Range){0, b.most - 1} : any_number;
  default:
    return any_number;
  }
}

/* What operation AT in block K gives, which writes an i32. */
static Range calculated(const Ranges *s, uint32_t at, uint32_t k, char *exact) {
  const MachineOp *op = s->code + at;
  Range a, b;
  switch (op->op) {
  case MO_CONST:
    return (Range){machine_number(op), machine_number(op)};
  case MO_COPY:
    return range_of(s, op->a, at, k);
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
  case MO_DIV:
  case MO_UDIV:
  case MO_REM:
  case MO_UREM:
    a = range_of(s, op->a, at, k);
    b = range_of(s, op->b, at, k);
    return is_empty(a) || is_empty(b) ? no_number : of_pair(op, a, b, exact);
  case MO_COMPARE:
    return (Range){0, 1};
  case MO_SELECT:
    return both(range_of(s, op->b, at, k), range_of(s, op->c, at, k));
  case MO_CONVERT:
    if (op->kind == MV_S8 || op->kind == MV_S16) {
      int64_t limit = op->kind == MV_S8 ? 128 : 32768;
      a = range_of(s, op->a, at, k);
      return a.least >= -limit && a.most < limit ? a : (Range){-limit, limit - 1};
    }
    return any_number;
  case MO_LOAD:
    return op->kind == ML_U8    ? (Range){0, 255}
           : op->kind == ML_S8  ? (Range){-128, 127}
           : op->kind == ML_U16 ? (Range){0, 65535}
           : op->kind == ML_S16 ? (Range){-32768, 32767}
                                : any_number;
  default:
    return any_number;
  }
}

static void writes(Ranges *s, uint32_t r, uint32_t at, Range range, char exact) {
  s->last[r] = at;
  if (s->slot[r]) {
    s->now[s->slot[r] - 1] = range;
  } else if (s->f->types[r] == MT_I32) {
    range = s->narrows ? common(range, s->range[r]) : both(range, s->range[r]);
    s->changed |= !is_same(range, s->range[r]);
    s->range[r] = range;
    s->exact[r] = exact;
  }
}

/* The only operation that writes R, if it is in block K in front of AT, or NULL. */
static const MachineOp *made_here(const Ranges *s, uint32_t r, uint32_t at,
                                  uint32_t k) {
  int is_here = s->writes[r] == 1 && r >= s->f->parameter_count &&
                s->block_of[r] == k && s->last[r] < at;
  return is_here ? s->code + s->last[r] : NULL;
}

/* The bytes of the object whose address operation OP gives, or 0. */
static int64_t bytes_of(const Ranges *s, const MachineOp *op) {
  uint64_t size = 0;
  if (op->op == MO_STACK) {
    size = s->f->objects[op->a].size;
  } else if (op->op == MO_SYMBOL) {
    /* Another file may give a weak symbol another size. */
    const MachineSymbol *symbol = s->unit->symbols + op->a;
    int is_known = (symbol->place == MD_CONST || symbol->place == MD_DATA ||
                    symbol->place == MD_ZERO) &&
                   symbol->binding != MB_WEAK;
    size = is_known ? symbol->size : 0;
  }
  return size <= INT32_MAX ? (int64_t)size : 0;
}

/* The number that R always has, if *IS_KNOWN gets 1. */
static int64_t number_in(const Ranges *s, uint32_t r, int *is_known) {
  const MachineOp *op = s->code + s->last[r];
  *is_known = s->writes[r] == 1 && r >= s->f->parameter_count && op->op == MO_CONST;
  return *is_known ? machine_number(op) : 0;
}

/* A slot now has a value in RANGE plus NUMBER, unless that may wrap. */
static void limit_slot(Range *now, Range range, int64_t number) {
  Range moved = {range.least + number, range.most + number};
  if (moved.least >= INT32_MIN && moved.most <= INT32_MAX) {
    *now = common(*now, moved);
  }
}

/* Register R was within RANGE when operation FROM read it, in the block of AT. So a
 * counter that is still R lies there too, and one that became R plus a number since
 * lies next to it, as in text[length++]. */
static void learn(Ranges *s, uint32_t r, Range range, uint32_t from, uint32_t at) {
  enum { MOST = 32 };

  /* The slot that has the value of R until something writes it */
  uint32_t same = s->slot[r] ? r : MACHINE_NONE, first = from + 1;
  if (!s->slot[r]) {
    const MachineOp *op = s->code + s->last[r];
    same = op->op == MO_COPY && s->slot[op->a] ? op->a : MACHINE_NONE;
    first = s->last[r] + 1;
  }
  uint32_t sum = MACHINE_NONE; /* a register that has R plus BY */
  int64_t by = 0;
  if (same != MACHINE_NONE && !(s->last[same] >= first && s->last[same] < at)) {
    limit_slot(s->now + s->slot[same] - 1, range, 0);
  }
  for (uint32_t i = first; i < at && i - first < MOST; i++) {
    const MachineOp *op = s->code + i;
    uint32_t to = op->to;
    int is_r = op->a != MACHINE_NONE && (op->a == same || (op->a == r && !s->slot[r]));
    if (to != MACHINE_NONE && s->f->types[to] == MT_I32) {
      /* The slot, if nothing wrote it after this. */
      Range *now = s->slot[to] && s->last[to] == i ? s->now + s->slot[to] - 1 : NULL;
      int is_known = 0;
      int64_t number = op->op == MO_ADD && is_r ? number_in(s, op->b, &is_known) : 0;
      if (is_known && now) {
        limit_slot(now, range, number);
      } else if (is_known && s->writes[to] == 1) {
        sum = to;
        by = number;
      } else if (op->op == MO_COPY && now && is_r) {
        limit_slot(now, range, 0);
      } else if (op->op == MO_COPY && now && op->a == sum) {
        limit_slot(now, range, by);
      }
    }
    if (same != MACHINE_NONE &&
        (to == same || (op->op == MO_OVERFLOW && op->c == same))) {
      same = MACHINE_NONE; /* It is something else from here on. */
    }
  }
}

/* The load or store AT in block K touches only bytes of its object. After it, a counter
 * that is the index lies within that. */
static void learn_index(Ranges *s, uint32_t at, uint32_t k) {
  enum { MOST_SCALE = 1 << 16 };

  const MachineOp *op = s->code + at;
  const MachineOp *sum = made_here(s, op->a, at, k);
  if (!sum || sum->op != MO_ADD || sum->type != MT_I64) {
    return;
  }
  for (int n = 0; n < 2; n++) {
    uint32_t base = n ? sum->b : sum->a, index = n ? sum->a : sum->b;
    if (s->writes[base] != 1 || base < s->f->parameter_count) {
      continue;
    }
    const MachineOp *object = s->code + s->last[base];
    int64_t size = bytes_of(s, object), scale = 1;
    const MachineOp *wide = made_here(s, index, at, k);
    if (!size || !wide) {
      continue;
    }
    if ((wide->op == MO_MUL || wide->op == MO_SHL) && s->writes[wide->b] == 1 &&
        wide->b >= s->f->parameter_count && s->code[s->last[wide->b]].op == MO_CONST) {
      int64_t by = machine_number(s->code + s->last[wide->b]);
      scale = wide->op == MO_MUL ? by : by >= 0 && by <= 16 ? INT64_C(1) << by : 0;
      wide = made_here(s, wide->a, at, k);
    }
    if (!wide || wide->op != MO_CONVERT || wide->kind != MV_SIGN || scale < 1 ||
        scale > MOST_SCALE || (!s->slot[wide->a] && !made_here(s, wide->a, at, k))) {
      continue;
    }
    int64_t before = object->value + op->value; /* the bytes in front of index 0 */
    int64_t behind = size - before - machine_bytes(op);
    if (before >= 0 && behind >= 0) {
      Range range = {-(before / scale), behind / scale};
      learn(s, wide->a, range, (uint32_t)(wide - s->code), at);
    }
  }
}

static void operation(Ranges *s, uint32_t at, uint32_t k) {
  const MachineOp *op = s->code + at;
  if (op->op == MO_LOAD || op->op == MO_STORE) {
    learn_index(s, at, k);
  }
  if (op->to != MACHINE_NONE) {
    char exact = 0;
    int is_int = s->f->types[op->to] == MT_I32;
    /* First, because it sets EXACT, and C leaves open when a call reads its arguments. */
    Range range = is_int ? calculated(s, at, k, &exact) : any_number;
    writes(s, op->to, at, range, exact);
    if (op->op == MO_COPY) {
      s->copy[op->a] = op->to;
    }
  }
  if (op->op == MO_OVERFLOW) {
    writes(s, op->c, at, (Range){0, 1}, 0);
  }
}

/* ---------- tests ---------- */

static unsigned mirrored(unsigned which) {
  static const unsigned char other[MC_KINDS] = {MC_EQ, MC_NE,  MC_GT,  MC_GE,  MC_LT,
                                                MC_LE, MC_UGT, MC_UGE, MC_ULT, MC_ULE};
  return other[which];
}

static unsigned inverted(unsigned which) {
  static const unsigned char other[MC_KINDS] = {MC_NE, MC_EQ,  MC_GE,  MC_GT,  MC_LE,
                                                MC_LT, MC_UGE, MC_UGT, MC_ULE, MC_ULT};
  return other[which];
}

/* What is left of X if X WHICH Y. */
static Range where(unsigned which, Range x, Range y) {
  const int64_t far = INT64_C(1) << 40;
  if (is_empty(x) || is_empty(y)) {
    return no_number;
  }
  switch (which) {
  case MC_EQ:
    return common(x, y);
  case MC_NE:
    if (y.least == y.most) {
      x.least += x.least == y.least;
      x.most -= x.most == y.most;
    }
    return x;
  case MC_LT:
    return common(x, (Range){-far, y.most - 1});
  case MC_LE:
    return common(x, (Range){-far, y.most});
  case MC_GT:
    return common(x, (Range){y.least + 1, far});
  case MC_GE:
    return common(x, (Range){y.least, far});
  case MC_ULT:
    return y.least >= 0 ? common(x, (Range){0, y.most - 1}) : x;
  case MC_ULE:
    return y.least >= 0 ? common(x, (Range){0, y.most}) : x;
  default:
    return x;
  }
}

/* Whether operation FROM or one between it and the end of block B, which was just gone
 * through, writes register R. */
static int is_written(const Ranges *s, const MachineBlock *b, uint32_t r,
                      uint32_t from) {
  return s->last[r] >= from && s->last[r] < b->end;
}

/* The slot plus one that has the value of R at the end of block B, or 0. */
static uint32_t slot_with(const Ranges *s, const MachineBlock *b, uint32_t r) {
  if (s->slot[r] || s->writes[r] != 1) {
    return s->slot[r];
  }
  uint32_t to = s->copy[r];
  if (to == MACHINE_NONE || !s->slot[to] || !is_written(s, b, to, b->first)) {
    return 0;
  }
  const MachineOp *op = s->code + s->last[to];
  return op->op == MO_COPY && op->a == r ? s->slot[to] : 0;
}

static Test test_of(const Ranges *s, uint32_t k) {
  const MachineBlock *b = s->flow.blocks + k;
  const MachineOp *end = s->code + b->end - 1;
  Test made = {0};
  if (end->op != MO_BRANCH ||
      s->flow.label_block[end->b] == s->flow.label_block[end->c]) {
    return made;
  }
  uint32_t reg = end->a, at = s->last[reg];
  const MachineOp *op = s->code + at;
  made.target = s->flow.label_block[end->b];
  if (s->writes[reg] == 1 && is_written(s, b, reg, b->first) && op->op == MO_COMPARE &&
      op->type == MT_I32) {
    uint32_t sides[2] = {op->a, op->b};
    for (int n = 0; n < 2; n++) {
      int is_old = s->slot[sides[n]] && is_written(s, b, sides[n], at);
      made.side[n] = is_old ? any_number : range_of(s, sides[n], at, k);
      made.slot[n] = is_old ? 0 : slot_with(s, b, sides[n]);
    }
    made.which = op->kind;
  } else if (s->slot[reg]) {
    made.which = MC_NE;
    made.slot[0] = s->slot[reg];
    made.side[0] = s->now[s->slot[reg] - 1];
  }
  made.is_test = made.slot[0] || made.slot[1];
  return made;
}

static int is_same_test(const Test *a, const Test *b) {
  return a->is_test == b->is_test && a->which == b->which && a->slot[0] == b->slot[0] &&
         a->slot[1] == b->slot[1] && is_same(a->side[0], b->side[0]) &&
         is_same(a->side[1], b->side[1]);
}

/* What is left of X in slot N on the way from block FROM to block TO. */
static Range on_the_way(const Ranges *s, uint32_t from, uint32_t to, uint32_t n,
                        Range x) {
  const Test *test = s->tests + from;
  if (test->is_test) {
    unsigned which = to == test->target ? test->which : inverted(test->which);
    if (test->slot[0] == n + 1) {
      x = where(which, x, test->side[1]);
    }
    if (test->slot[1] == n + 1) {
      x = where(mirrored(which), x, test->side[0]);
    }
  }
  return x;
}

/* ---------- blocks ---------- */

/* What slot N can be before block K. */
static Range before_block(const Ranges *s, uint32_t k, uint32_t n) {
  const MachineBlock *b = s->flow.blocks + k;
  Range old = s->before[(size_t)k * s->slots + n];
  Range found = k ? no_number : any_number; /* by the ways into a loop */
  Range again = no_number,
        limit = no_number; /* after a turn, and what its end allows */
  for (uint32_t e = 0; e < b->before_count; e++) {
    uint32_t from = s->flow.edges[b->before + e];
    if (!s->reached[from]) {
      continue;
    }
    Range x = on_the_way(s, from, k, n, s->after[(size_t)from * s->slots + n]);
    if (s->flow.blocks[from].order < b->order) {
      found = both(found, x);
    } else {
      again = both(again, x);
      limit = both(limit, on_the_way(s, from, k, n, any_number));
    }
  }
  if (s->narrows) {
    return common(both(found, again), old);
  }
  found = both(found, old);
  if (!is_empty(found) && !is_empty(again)) {
    /* A turn that changes the value will do so again. Take all that the test at its end
     * allows at once, and if that is not enough, everything. */
    if (again.least < found.least) {
      again.least = again.least < limit.least || found.least <= limit.least
                        ? INT32_MIN
                        : limit.least;
    }
    if (again.most > found.most) {
      again.most =
          again.most > limit.most || found.most >= limit.most ? INT32_MAX : limit.most;
    }
  }
  return both(found, again);
}

static void enter_block(Ranges *s, uint32_t k) {
  for (uint32_t n = 0; n < s->slots; n++) {
    Range found = before_block(s, k, n);
    Range *before = s->before + (size_t)k * s->slots + n;
    s->changed |= !is_same(found, *before);
    *before = s->now[n] = found;
  }
}

static void leave_block(Ranges *s, uint32_t k) {
  Range *after = s->after + (size_t)k * s->slots;
  Test test = test_of(s, k);
  s->changed |= !s->reached[k] || !is_same_test(&test, s->tests + k);
  for (uint32_t n = 0; n < s->slots; n++) {
    s->changed |= !is_same(after[n], s->now[n]);
    after[n] = s->now[n];
  }
  s->tests[k] = test;
  s->reached[k] = 1;
}

static void all_blocks(Ranges *s, const uint32_t *sorted, uint32_t count) {
  s->changed = 0;
  for (uint32_t n = 0; n < count; n++) {
    const MachineBlock *b = s->flow.blocks + sorted[n];
    enter_block(s, sorted[n]);
    for (uint32_t i = b->first; i < b->end; i++) {
      operation(s, i, sorted[n]);
    }
    leave_block(s, sorted[n]);
  }
}

/* ---------- i32 to i64 ---------- */

static int is_positive(Range r) {
  return r.least >= 0 && !is_empty(r);
}

/* Whether R, which operation AT in block K reads, is a sum or product of another
 * register and a number, never wraps, and that register is still the same. */
static int is_simple(const Ranges *s, uint32_t r, uint32_t at, uint32_t k) {
  if (s->writes[r] != 1 || r < s->f->parameter_count || !s->exact[r]) {
    return 0;
  }
  uint32_t from = s->last[r], block = s->block_of[r];
  const MachineOp *op = s->code + from;
  if ((op->op != MO_ADD && op->op != MO_SHL && (op->op != MO_MUL || s->reads[r] > 1)) ||
      s->writes[op->b] != 1 || op->b < s->f->parameter_count ||
      s->code[s->last[op->b]].op != MO_CONST ||
      (block == k ? from >= at : !machine_dominates(&s->flow, block, k))) {
    return 0;
  }
  if (!s->slot[op->a]) {
    return s->writes[op->a] == 1;
  }
  return block == k && !(s->last[op->a] > from && s->last[op->a] < at);
}

static uint32_t emit(Ranges *s, MachineOp op) {
  if (op.to == MACHINE_NONE) {
    op.to = machine_register(s->f, op.op == MO_CONST ? op.type : MT_I64);
  }
  *machine_op(s->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
  return op.to;
}

/* Writes the MO_CONVERT AT to an i64 in a better way. Returns 0 if there is none. */
static int widen(Ranges *s, uint32_t at, uint32_t k) {
  enum { MOST = 4 };

  MachineOp op = s->code[at];
  uint32_t r = op.a, steps[MOST], count = 0;
  int is_free = is_positive(range_of(s, r, at, k));
  if (op.kind == MV_ZERO && !is_free) {
    return 0;
  }
  while (count < MOST && is_simple(s, r, at, k)) {
    steps[count++] = s->last[r];
    r = s->code[s->last[r]].a;
  }
  if (!count || !is_positive(range_of(s, r, at, k))) {
    if (op.kind == MV_ZERO || !is_free) {
      return 0;
    }
    op.kind = MV_ZERO;
    emit(s, op);
    return 1;
  }
  uint32_t to = op.to;
  op.to = MACHINE_NONE;
  op.kind = MV_ZERO;
  op.a = r;
  op.a = emit(s, op);
  while (count) {
    const MachineOp *step = s->code + steps[--count], *by = s->code + s->last[step->b];
    MachineOp number = *by;
    number.to = MACHINE_NONE;
    number.type = step->op == MO_SHL ? MT_I32 : MT_I64;
    number.value = machine_number(by);
    MachineOp made = *step;
    made.type = MT_I64;
    made.to = count ? MACHINE_NONE : to;
    made.line = op.line;
    made.a = op.a;
    made.b = emit(s, number);
    op.a = emit(s, made);
  }
  return 1;
}

/* Goes through the function once more and writes it anew. Returns whether that changed
 * anything. */
static int rewrite(Ranges *s, uint32_t *places) {
  MachineFunction *f = s->f;
  size_t count = f->count, capacity = f->capacity;
  MachineOp *old = f->code;
  int any = 0;
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t k = 0; k < s->flow.count; k++) {
    const MachineBlock *b = s->flow.blocks + k;
    places[k] = (uint32_t)f->count;
    if (b->order) {
      enter_block(s, k);
    }
    for (uint32_t i = b->first; i < b->end; i++) {
      const MachineOp *op = old + i;
      if (b->order && op->op == MO_CONVERT && op->kind <= MV_ZERO && widen(s, i, k)) {
        any = 1;
      } else {
        *machine_op(f, op->op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = *op;
      }
      if (b->order) {
        operation(s, i, k);
      }
    }
    if (b->order) {
      leave_block(s, k);
    }
  }
  if (!any) {
    free(f->code);
    f->code = old;
    f->count = count;
    f->capacity = capacity;
    return 0;
  }
  free(old);
  for (size_t n = 0; n < f->label_count; n++) {
    uint32_t block = s->flow.label_block[n];
    f->labels[n] = block == V_NONE ? MACHINE_NONE : places[block];
  }
  return 1;
}

/* ---------- the function ---------- */

static void count_read(void *data, uint32_t *reg) {
  ((Ranges *)data)->reads[*reg]++;
}

/* Fills in what is known without going through the blocks in their order. Returns
 * whether there is anything to do. */
static int look(Ranges *s) {
  MachineFunction *f = s->f;
  int converts = 0;
  for (uint32_t r = 0; r < f->parameter_count; r++) {
    s->writes[r] = 1;
  }
  for (uint32_t k = 0; k < s->flow.count; k++) {
    const MachineBlock *b = s->flow.blocks + k;
    for (uint32_t i = b->first; i < b->end; i++) {
      MachineOp *op = f->code + i;
      if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
        return 0;
      }
      converts |= op->op == MO_CONVERT && op->kind <= MV_ZERO;
      machine_reads(f, op, count_read, s);
      uint32_t written[2] = {op->to, op->op == MO_OVERFLOW ? op->c : MACHINE_NONE};
      for (int n = 0; n < 2; n++) {
        if (written[n] != MACHINE_NONE) {
          s->writes[written[n]]++;
          s->last[written[n]] = i;
          s->block_of[written[n]] = k;
        }
      }
    }
  }
  return converts;
}

/* Returns whether it changed F. */
int machine_ranges(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  enum { TURNS = 12, NARROWS = 2, ROOM = 1 << 20 };

  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Ranges s = {.unit = u, .f = f, .code = f->code};
  machine_flow(m, f, &s.flow);
  s.writes = NEW(m, uint32_t, registers);
  s.reads = NEW(m, uint32_t, registers);
  s.last = NEW(m, uint32_t, registers);
  s.block_of = NEW(m, uint32_t, registers);
  int is_done = 0;
  if (look(&s)) {
    size_t blocks = s.flow.count + (size_t)1;
    s.slot = NEW(m, uint32_t, registers);
    for (uint32_t r = 0; r < f->register_count; r++) {
      if (f->types[r] == MT_I32 && s.writes[r] > 1 && (s.slots + 1) * blocks < ROOM) {
        s.slot[r] = ++s.slots;
      }
    }
    s.copy = RAW(m, uint32_t, registers);
    memset(s.copy, 0xff, registers * sizeof *s.copy);
    s.range = RAW(m, Range, registers);
    s.exact = NEW(m, char, registers);
    s.before = RAW(m, Range, blocks * s.slots + 1);
    s.after = NEW(m, Range, blocks * s.slots + 1);
    s.now = NEW(m, Range, s.slots + (size_t)1);
    s.tests = NEW(m, Test, blocks);
    s.reached = NEW(m, char, blocks);
    for (size_t n = 0; n < registers; n++) {
      s.range[n] = no_number;
    }
    for (size_t n = 0; n < blocks * s.slots; n++) {
      s.before[n] = no_number;
    }
    uint32_t *sorted = NEW(m, uint32_t, blocks), count = 0;
    for (uint32_t k = 0; k < s.flow.count; k++) {
      if (s.flow.blocks[k].order) {
        sorted[s.flow.blocks[k].order - 1] = k;
        count++;
      }
    }
    int turn = 0;
    do {
      all_blocks(&s, sorted, count);
    } while (s.changed && ++turn < TURNS);
    if (s.slots && !s.changed) {
      s.narrows = 1;
      for (int n = 0; n < NARROWS; n++) {
        all_blocks(&s, sorted, count);
      }
      is_done = rewrite(&s, NEW(m, uint32_t, blocks));
    }
  }
  machine_back(m, mark);
  return is_done;
}
