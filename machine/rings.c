/* Writes out one round of a loop that goes around in a small table:
 *
 *   for (int i = 0; i < n; i++) state[i & 7] = mix(state[i & 7], state[(i + 3) & 7],
 * i);
 *
 * In front of it goes a loop that does eight of these turns, one after the other. There
 * it is known which entries each turn reads and writes, so the entries stay in
 * registers while the loop runs, if nothing else in it can touch them and if there are
 * enough registers. They are loaded in front and stored behind. Nothing changes its
 * order but that. The old loop does the turns that are left over, or all of them if the
 * first one is not at the beginning of a round. */
#include "turns.h"

enum {
  MOST_TURNS = 16, /* in a round */
  MOST_OPERATIONS = 96,
  MOST_LEFT = 320, /* operations of the new loop, without indexes */
  MOST_TABLES = 8,
  MOST_KEPT = 12, /* integers, or floats, that are in registers all the time */
  LEAST_GONE = 6  /* One of so many operations has to go away. */
};

/* What is known about a register in one turn. */
typedef enum {
  UNKNOWN,
  LOW,    /* the remainder of an integer after a division by the turns of a round */
  NUMBER, /* all of an integer */
  ADDRESS /* the distance from a place in memory */
} Has;

/* Such a place: a register that the loop does not write, a symbol or a stack object. */
typedef enum { REGISTER, SYMBOL, OBJECT } Kind;

typedef struct {
  Has has;
  Kind kind;
  uint32_t base;
  int64_t number;
} Fact;

/* What an operation does in one of the turns. */
typedef struct {
  unsigned char is_number; /* It gives NUMBER. */
  unsigned char is_known;  /* It loads or stores entry CELL of TABLE. */
  unsigned char table, cell;
  int64_t number; /* or the distance from the beginning of the table */
} Step;

typedef struct {
  int64_t offset;
  uint32_t load, store; /* operations, the first load and any store, or V_NONE */
  uint32_t reg, name;   /* between the turns, and now */
} Cell;

typedef struct {
  Kind kind;
  uint32_t base;
  uint32_t address; /* register */
  unsigned char is_kept, aliases;
  Cell cells[MOST_TURNS];
  uint32_t count;
} Table;

typedef struct {
  MachineFunction *f;
  const MachineOp *code; /* of the function, before anything changed */
  MachineFlow flow;
  MachineOrigins origins;
  uint32_t *writes, *last, *reads; /* of the function, for each register */
  /* One loop: */
  MachineTurns turns;
  MachineCounter counter;
  uint32_t ops[MOST_OPERATIONS], count;
  uint32_t *inside; /* each register: the last of OPS that writes it plus one */
  uint32_t *used;   /* and how many of them read it */
  uint32_t *names;  /* the register that has it now plus one */
  Fact *facts;
  char *is_carried; /* A turn reads it before it writes it. */
  char *is_wanted;  /* An operation with IS_NEEDED reads it. */
  uint32_t round;   /* turns */
  uint32_t start;   /* the turn of a round that the loop begins with */
  Step steps[MOST_TURNS][MOST_OPERATIONS];
  char is_needed[MOST_OPERATIONS]; /* Not only indexes come from its result. */
  Table tables[MOST_TABLES];
  uint32_t table_count;
} Rings;

static const MachineOp *op_at(const Rings *r, uint32_t k) {
  return r->code + r->ops[k];
}

static int is_access(const MachineOp *op) {
  return op->op == MO_LOAD || op->op == MO_STORE;
}

/* ---------- what is known ---------- */

static Fact fact_at(const Rings *r, uint32_t reg) {
  Fact fact = {.base = reg};
  if (r->inside[reg]) {
    return r->facts[reg];
  }
  const MachineOp *op = r->code + r->last[reg];
  if (r->writes[reg] == 1 && reg >= r->f->parameter_count && is_fixed(op) &&
      r->f->types[reg] < MT_F32) {
    return op->op == MO_CONST ? (Fact){.has = NUMBER, .number = machine_number(op)}
                              : (Fact){ADDRESS, op->op == MO_SYMBOL ? SYMBOL : OBJECT,
                                       op->a, op->value};
  }
  fact.has = r->f->types[reg] == MT_I64 ? ADDRESS : UNKNOWN;
  return fact;
}

/* A calculation with two operands. */
static Fact calculate(const Rings *r, const MachineOp *op) {
  Fact a = fact_at(r, op->a), b = fact_at(r, op->b), none = {0};
  int64_t low = r->round - 1, number;
  if (op->op == MO_ADD && b.has == ADDRESS) {
    Fact other = a;
    a = b;
    b = other;
  }
  if (a.has == ADDRESS) {
    if (b.has != NUMBER || (op->op != MO_ADD && op->op != MO_SUB) ||
        !machine_calculate(op->op, op->type, a.number, b.number, &a.number)) {
      return none;
    }
    return a;
  }
  if (a.has == UNKNOWN || b.has == UNKNOWN || b.has == ADDRESS ||
      !machine_calculate(op->op, op->type, a.number, b.number, &number)) {
    return none;
  }
  if (a.has == NUMBER && b.has == NUMBER) {
    return (Fact){.has = NUMBER, .number = number};
  }
  int64_t mask = a.has == NUMBER ? a.number : b.number;
  if (op->op == MO_AND && a.has != b.has && mask >= 0 && mask <= low) {
    return (Fact){.has = NUMBER, .number = number};
  }
  /* The low bits of these only depend on the low bits of the operands. */
  if (op->op == MO_ADD || op->op == MO_SUB || op->op == MO_MUL || op->op == MO_AND ||
      op->op == MO_OR || op->op == MO_XOR || (op->op == MO_SHL && b.has == NUMBER)) {
    return (Fact){.has = LOW, .number = number & low};
  }
  return none;
}

static Fact fact_of(const Rings *r, const MachineOp *op) {
  Fact a, none = {0};
  if (r->f->types[op->to] >= MT_F32) {
    return none;
  }
  switch (op->op) {
  case MO_CONST:
    return (Fact){.has = NUMBER, .number = machine_number(op)};
  case MO_SYMBOL:
    return (Fact){ADDRESS, SYMBOL, op->a, op->value};
  case MO_STACK:
    return (Fact){ADDRESS, OBJECT, op->a, op->value};
  case MO_COPY:
    return fact_at(r, op->a);
  case MO_CONVERT:
    if (op->type >= MT_F32 || op->kind > MV_S32) {
      return none;
    }
    a = fact_at(r, op->a);
    if (a.has == NUMBER) {
      return machine_convert(op->kind, a.number, &a.number) ? a : none;
    }
    return a.has == LOW ? a : none;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
  case MO_SHL:
  case MO_SHR:
  case MO_SAR:
    return op->type < MT_F32 ? calculate(r, op) : none;
  default:
    return none;
  }
}

/* The table of an access, or V_NONE. */
static uint32_t table_of(Rings *r, const Fact *place, int64_t offset) {
  if (place->has != ADDRESS || offset < INT32_MIN / 2 || offset > INT32_MAX / 2) {
    return V_NONE;
  }
  for (uint32_t k = 0; k < r->table_count; k++) {
    if (r->tables[k].kind == place->kind && r->tables[k].base == place->base) {
      return k;
    }
  }
  if (r->table_count == MOST_TABLES) {
    return V_NONE;
  }
  r->tables[r->table_count] = (Table){.kind = place->kind, .base = place->base};
  return r->table_count++;
}

/* Goes through one turn, whose number the facts have. */
static void walk(Rings *r, Step *steps) {
  for (uint32_t k = 0; k < r->count; k++) {
    const MachineOp *op = op_at(r, k);
    steps[k] = (Step){0};
    if (is_access(op)) {
      Fact place = fact_at(r, op->a);
      int64_t offset = (int64_t)((uint64_t)place.number + (uint64_t)op->value);
      uint32_t table = table_of(r, &place, offset);
      if (table != V_NONE) {
        steps[k] =
            (Step){.is_known = 1, .table = (unsigned char)table, .number = offset};
      }
    }
    if (op->to != MACHINE_NONE) {
      Fact fact = fact_of(r, op);
      r->facts[op->to] = fact;
      steps[k].is_number = fact.has == NUMBER;
      if (fact.has == NUMBER) {
        steps[k].number = fact.number;
      }
    }
  }
}

/* What is known in front of the first turn of a round. */
static void begin(Rings *r, uint32_t round) {
  r->round = round;
  r->table_count = 0;
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to != MACHINE_NONE) {
      r->facts[to] = (Fact){0};
    }
  }
  r->facts[r->counter.turn] = (Fact){.has = LOW, .number = r->start & (round - 1)};
}

/* The turns after which the indexes begin again, or 0 if there are none. */
static uint32_t find_round(Rings *r) {
  uint32_t round = 0;
  begin(r, MOST_TURNS);
  walk(r, r->steps[0]);
  for (uint32_t k = 0; k < r->count; k++) {
    const MachineOp *op = op_at(r, k);
    if (op->op != MO_AND || !r->steps[0][k].is_number) {
      continue;
    }
    Fact a = fact_at(r, op->a), b = fact_at(r, op->b);
    int64_t mask = a.has == LOW ? b.number : a.number;
    if ((a.has == LOW) != (b.has == LOW) && mask > 0 && !(mask & (mask + 1)) &&
        mask >= round) {
      round = (uint32_t)mask + 1;
    }
  }
  return round;
}

/* ---------- tables ---------- */

/* The type of a load or store that is all of a register, or MT_VOID. */
static unsigned whole_type(const MachineOp *op) {
  static const unsigned char loads[ML_KINDS] = {
      [ML_I32] = MT_I32, [ML_I64] = MT_I64, [ML_F32] = MT_F32, [ML_F64] = MT_F64};
  static const unsigned char stores[MS_KINDS] = {
      [MS_I32] = MT_I32, [MS_I64] = MT_I64, [MS_F32] = MT_F32, [MS_F64] = MT_F64};
  return op->op == MO_LOAD ? loads[op->kind] : stores[op->kind];
}

/* Whether operation K touches entries of TABLE in all turns. */
static int is_in(const Rings *r, uint32_t k, uint32_t table) {
  return r->steps[0][k].is_known && r->steps[0][k].table == table;
}

/* Whether what operation K does to TABLE has nothing to do with operation OTHER. */
static int is_apart(const Rings *r, uint32_t table, uint32_t k, uint32_t other) {
  const MachineOp *x = op_at(r, k), *y = op_at(r, other);
  const Table *t = r->tables + table;
  if ((x->op == MO_LOAD && y->op == MO_LOAD) || are_apart(x, y)) {
    return 1;
  }
  if (t->kind == REGISTER) {
    return 0;
  }
  if (t->kind == OBJECT && !r->origins.escaped[t->base] &&
      r->origins.of[y->a] != t->base + 1) {
    return 1;
  }
  unsigned char is_symbol = 0;
  uint32_t base = machine_base(&r->turns, y->a, &is_symbol);
  return base && (is_symbol != (t->kind == SYMBOL) || base != t->base + 1);
}

/* Finds the entries of a table. Returns 0 if they cannot be in registers. */
static int find_cells(Rings *r, uint32_t table) {
  Table *t = r->tables + table;
  unsigned type = MT_VOID;
  int64_t first = 0, bytes = 1;
  for (uint32_t turn = 0; turn < r->round; turn++) {
    for (uint32_t k = 0; k < r->count; k++) {
      const MachineOp *op = op_at(r, k);
      if (!is_access(op) || !is_in(r, k, table)) {
        continue;
      }
      Step *step = &r->steps[turn][k];
      if (!t->count) {
        type = whole_type(op);
        first = step->number;
        bytes = machine_bytes(op);
      }
      uint32_t n = 0;
      while (n < t->count && t->cells[n].offset != step->number) {
        n++;
      }
      if (type == MT_VOID || whole_type(op) != type || (step->number - first) % bytes ||
          n == MOST_TURNS) {
        return 0;
      }
      Cell *cell = t->cells + n;
      if (n == t->count) {
        t->count++;
        *cell = (Cell){step->number, V_NONE, V_NONE, MACHINE_NONE, MACHINE_NONE};
      }
      if (op->op == MO_STORE) {
        cell->store = k;
      } else if (cell->store == V_NONE && cell->load == V_NONE) {
        cell->load = k;
      }
      step->cell = (unsigned char)n;
      t->aliases |= op->aliases;
    }
  }
  for (uint32_t k = 0; k < r->count; k++) {
    for (uint32_t n = 0; n < r->count && is_access(op_at(r, k)) && is_in(r, k, table);
         n++) {
      if (is_access(op_at(r, n)) && !is_in(r, n, table) && !is_apart(r, table, k, n)) {
        return 0;
      }
    }
  }
  return t->count > 0;
}

typedef struct {
  Rings *r;
  uint32_t k;
  uint32_t kept[2]; /* integers and floats that a turn gets from outside */
} Reading;

/* Counts what each turn gets from outside or from the turn before. */
static void see_read(void *data, uint32_t *reg) {
  Reading *s = data;
  Rings *r = s->r;
  int is_first = !r->used[*reg]++;
  uint32_t written = r->inside[*reg] ? r->is_carried[*reg] : 2;
  if (written == 2 && is_first) {
    s->kept[r->f->types[*reg] >= MT_F32] += fact_at(r, *reg).has != NUMBER;
  } else if (!written) {
    r->is_carried[*reg] = 1;
    s->kept[r->f->types[*reg] >= MT_F32]++;
  }
}

/* What IS_CARRIED has while a turn is read, for what it has written itself */
enum { OWN = 3 };

static void find_reads(Rings *r, Reading *s) {
  for (uint32_t k = 0; k < r->count; k++) {
    MachineOp op = *op_at(r, k);
    machine_reads(r->f, &op, see_read, s);
    if (op.to != MACHINE_NONE && !r->is_carried[op.to]) {
      r->is_carried[op.to] = OWN;
    }
  }
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to != MACHINE_NONE && r->is_carried[to] == OWN) {
      r->is_carried[to] = 0;
    }
  }
}

/* Whether an operation is still there when the indexes are known. */
static int stays(const Rings *r, uint32_t k) {
  const MachineOp *op = op_at(r, k);
  if (is_access(op)) {
    return !is_in(r, k, r->steps[0][k].table) ||
           !r->tables[r->steps[0][k].table].is_kept;
  }
  return !is_fixed(op) && op->op != MO_COPY && op->op != MO_BRANCH &&
         k != r->counter.test && k != r->counter.advance &&
         (op->op != MO_CONVERT || op->type >= MT_F32 || op->result >= MT_F32) &&
         fact_of(r, op).has == UNKNOWN;
}

/* Whether operation K only serves to calculate an index. */
static int is_index(const Rings *r, uint32_t k) {
  const MachineOp *op = op_at(r, k);
  if (k == r->counter.advance || op->op < MO_ADD || op->op > MO_XOR) {
    return 0;
  }
  Has has = fact_of(r, op).has;
  return has == LOW || has == NUMBER;
}

static void want(void *data, uint32_t *reg) {
  ((char *)data)[*reg] = 1;
}

/* Finds the operations that are still needed when the indexes are known. */
static void find_needed(Rings *r) {
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to != MACHINE_NONE) {
      r->is_wanted[to] = r->is_carried[to] || r->reads[to] != r->used[to];
    }
  }
  for (uint32_t k = r->count; k-- > 0;) {
    MachineOp op = *op_at(r, k);
    int is_number = 1;
    for (uint32_t turn = 0; turn < r->round; turn++) {
      is_number &= r->steps[turn][k].is_number;
    }
    r->is_needed[k] = op.to == MACHINE_NONE || r->is_wanted[op.to];
    if (is_access(&op) && r->steps[0][k].is_known) {
      if (op.op == MO_STORE) { /* It does not need the address. */
        r->is_wanted[op.b] = 1;
      }
    } else if (r->is_needed[k] && !is_number) {
      machine_reads(r->f, &op, want, r->is_wanted);
    }
  }
}

/* Decides which tables stay in registers, and whether the new loop is worth it. */
static int choose(Rings *r) {
  Reading s = {.r = r};
  find_reads(r, &s);
  if (r->counter.next != r->counter.turn && r->is_carried[r->counter.next]) {
    return 0; /* Something reads it before it is counted on. */
  }
  for (uint32_t k = 0; k < r->count; k++) { /* in all turns or in none */
    int is_same = r->steps[0][k].is_known;
    for (uint32_t turn = 1; turn < r->round; turn++) {
      const Step *step = &r->steps[turn][k];
      is_same &= step->is_known && step->table == r->steps[0][k].table;
    }
    for (uint32_t turn = 0; turn < r->round; turn++) {
      r->steps[turn][k].is_known = (unsigned char)is_same;
    }
  }
  find_needed(r);
  int any = 0;
  for (uint32_t table = 0; table < r->table_count; table++) {
    Table *t = r->tables + table;
    if (!find_cells(r, table)) {
      continue;
    }
    const Cell *cell = t->cells;
    unsigned type =
        whole_type(op_at(r, cell->load != V_NONE ? cell->load : cell->store));
    uint32_t *kept = &s.kept[type >= MT_F32];
    if (*kept + t->count <= MOST_KEPT) {
      *kept += t->count;
      t->is_kept = 1;
      any = 1;
    }
  }
  uint32_t left = 0, gone = 0;
  for (uint32_t k = 0; k < r->count; k++) {
    left += stays(r, k);
    gone += is_index(r, k);
  }
  return left * r->round <= MOST_LEFT && (any || gone * LEAST_GONE >= gone + left);
}

/* ---------- the loop ---------- */

static int find_operations(Rings *r, uint32_t b) {
  const MachineBlock *block = r->flow.blocks + b;
  const MachineOp *end = branch_of(r->code, &r->flow, b);
  r->count = 0;
  if (!block->order || !end || r->flow.label_block[end->b] != b ||
      r->flow.label_block[end->c] == b || end->type > MT_I64) {
    return 0;
  }
  int fine = 1;
  for (uint32_t i = block->first; i < block->end && fine; i++) {
    const MachineOp *op = r->code + i;
    if (op->op == MO_NOTHING) {
      continue;
    }
    fine = r->count < MOST_OPERATIONS && (is_plain(op) || op == end);
    if (fine) {
      r->ops[r->count++] = i;
      if (op->to != MACHINE_NONE) {
        r->inside[op->to] = r->count;
      }
    }
  }
  return fine;
}

/* The number that the loop begins with if it is known, or 0. */
static uint32_t first_turn(const Rings *r) {
  uint32_t turn = r->counter.turn;
  if (r->writes[turn] != 2) {
    return 0;
  }
  for (uint32_t i = r->last[turn] == r->ops[r->counter.written] ? 0 : r->last[turn];
       i < r->f->count; i++) {
    if (r->code[i].to == turn && i != r->ops[r->counter.written]) {
      return r->code[i].op == MO_CONST ? (uint32_t)r->code[i].value : 0;
    }
  }
  return 0;
}

static void clear(void *data, uint32_t *reg) {
  Rings *r = data;
  r->inside[*reg] = r->used[*reg] = r->names[*reg] = 0;
  r->is_carried[*reg] = 0;
}

/* Forgets the loop. */
static void forget(Rings *r) {
  for (uint32_t k = 0; k < r->count; k++) {
    MachineOp op = *op_at(r, k);
    machine_reads(r->f, &op, clear, r);
    if (op.to != MACHINE_NONE) {
      clear(r, &op.to);
    }
  }
  r->count = 0;
}

static int check(Rings *r, uint32_t b) {
  const MachineCounter *c = &r->counter;
  if (!find_operations(r, b)) {
    return 0;
  }
  r->turns.count = r->count;
  if (!machine_counter(&r->turns, &r->counter) ||
      r->reads[op_at(r, c->test)->to] != 1 ||
      (r->inside[c->bound] &&
       (r->writes[c->bound] != 1 || r->code[r->last[c->bound]].op != MO_CONST))) {
    return 0;
  }
  r->start = first_turn(r);
  uint32_t round = find_round(r);
  uint32_t turns = machine_trip_count(&r->turns, c, &r->flow, b);
  if (!round || (turns && turns < 2 * round)) {
    return 0;
  }
  begin(r, round);
  for (uint32_t turn = 0; turn < round; turn++) {
    walk(r, r->steps[turn]);
  }
  return choose(r);
}

static int study(Rings *r, uint32_t b) {
  int fine = check(r, b);
  if (!fine) {
    forget(r);
  }
  return fine;
}

/* ---------- the new loop ---------- */

static uint32_t name_of(const Rings *r, uint32_t reg) {
  return r->names[reg] ? r->names[reg] - 1 : reg;
}

/* The number of turns by which the counter has gone on. */
static uint32_t turns_later(const Rings *r, uint32_t count) {
  unsigned type = r->f->types[r->counter.turn];
  return count ? calculated(r->f, MO_ADD, type, r->counter.turn,
                            number(r->f, type, count))
               : r->counter.turn;
}

typedef struct {
  const Rings *r;
  uint32_t turn;
} Naming;

/* Calculates what the counter has where something reads it, so that no register has to
 * keep it before. */
static void rename_read(void *data, uint32_t *reg) {
  const Naming *n = data;
  const MachineCounter *c = &n->r->counter;
  if (*reg == c->turn) {
    *reg = turns_later(n->r, n->turn);
  } else if (*reg == c->next) {
    *reg = turns_later(n->r, n->turn + 1);
  } else {
    *reg = name_of(n->r, *reg);
  }
}

static void put(MachineFunction *f, MachineOp op) {
  *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
}

/* Finds the addresses of the tables, and loads what stays in registers. */
static void enter_tables(Rings *r) {
  MachineFunction *f = r->f;
  for (uint32_t k = 0; k < r->table_count; k++) {
    Table *t = r->tables + k;
    t->address = t->base;
    if (t->kind != REGISTER) {
      t->address = machine_register(f, MT_I64);
      machine_op(f, t->kind == SYMBOL ? MO_SYMBOL : MO_STACK, MT_I64, t->address,
                 t->base, MACHINE_NONE);
    }
    for (uint32_t n = 0; n < t->count && t->is_kept; n++) {
      Cell *cell = t->cells + n;
      MachineOp op = *op_at(r, cell->load != V_NONE ? cell->load : cell->store);
      cell->reg = cell->name = machine_register(f, whole_type(&op));
      if (cell->load != V_NONE) {
        op.to = cell->reg;
        op.a = t->address;
        op.value = cell->offset;
        op.aliases = t->aliases;
        put(f, op);
      }
    }
  }
}

/* Stores what is in registers. */
static void leave_tables(Rings *r) {
  for (uint32_t k = 0; k < r->table_count; k++) {
    const Table *t = r->tables + k;
    for (uint32_t n = 0; n < t->count && t->is_kept; n++) {
      const Cell *cell = t->cells + n;
      if (cell->store != V_NONE) {
        MachineOp op = *op_at(r, cell->store);
        op.a = t->address;
        op.b = cell->reg;
        op.value = cell->offset;
        op.aliases = t->aliases;
        put(r->f, op);
      }
    }
  }
}

static void copy_op(Rings *r, uint32_t k, uint32_t turn) {
  const Step *step = &r->steps[turn][k];
  Naming naming = {r, turn};
  MachineFunction *f = r->f;
  MachineOp op = *op_at(r, k);
  uint32_t to = op.to;
  machine_reads(f, &op, rename_read, &naming);
  if (is_access(&op) && step->is_known) {
    Table *t = r->tables + step->table;
    Cell *cell = t->cells + step->cell;
    if (t->is_kept && op.op == MO_STORE) {
      cell->name = op.b;
      return;
    }
    if (t->is_kept) {
      r->names[to] = cell->name + 1;
      return;
    }
    op.a = t->address;
    op.value = step->number;
  } else if (step->is_number) {
    op = (MachineOp){.op = MO_CONST,
                     .type = f->types[to],
                     .a = MACHINE_NONE,
                     .b = MACHINE_NONE,
                     .c = MACHINE_NONE,
                     .value = step->number,
                     .line = op.line};
  } else if (op.op == MO_COPY) {
    r->names[to] = op.a + 1;
    return;
  }
  if (to != MACHINE_NONE) {
    op.to = machine_register(f, f->types[to]);
    r->names[to] = op.to + 1;
  }
  put(f, op);
}

typedef struct {
  uint32_t to, from;
} Copy;

/* Puts everything where the next round, or what is behind the loop, looks for it. */
static void end_round(Rings *r) {
  MachineFunction *f = r->f;
  Copy copies[MOST_OPERATIONS + MOST_TABLES * MOST_TURNS];
  uint32_t count = 0, turn = turns_later(r, r->round);
  r->names[r->counter.turn] = r->names[r->counter.next] = turn + 1;
  for (uint32_t k = 0; k < r->count; k++) {
    uint32_t to = op_at(r, k)->to;
    if (to != MACHINE_NONE && r->inside[to] == k + 1 && k != r->counter.test &&
        (r->is_carried[to] || r->reads[to] != r->used[to])) {
      copies[count++] = (Copy){to, name_of(r, to)};
    }
  }
  for (uint32_t k = 0; k < r->table_count; k++) {
    const Table *t = r->tables + k;
    for (uint32_t n = 0; n < t->count && t->is_kept; n++) {
      copies[count++] = (Copy){t->cells[n].reg, t->cells[n].name};
    }
  }
  /* What another copy writes has to be read before. */
  for (uint32_t k = 0; k < count; k++) {
    for (uint32_t n = 0; n < count; n++) {
      if (n != k && copies[n].to == copies[k].from) {
        copies[k].from = calculated(f, MO_COPY, f->types[copies[k].from],
                                    copies[k].from, MACHINE_NONE);
        break;
      }
    }
  }
  for (uint32_t k = 0; k < count; k++) {
    if (copies[k].to != copies[k].from) {
      machine_op(f, MO_COPY, f->types[copies[k].to], copies[k].to, copies[k].from,
                 MACHINE_NONE);
    }
  }
}

static void write_new(void *data, uint32_t b, uint32_t old, uint32_t leave) {
  Rings *r = data;
  MachineFunction *f = r->f;
  if (!study(r, b)) {
    zx_error("a loop looks different the second time");
  }
  const MachineCounter *c = &r->counter;
  unsigned type = f->types[c->turn];
  uint32_t bound = c->bound, low = r->round - 1;
  if (r->inside[bound]) {
    bound = number(f, type, machine_number(r->code + r->last[bound]));
  }
  need(f, c->compare, type, c->turn, bound, old);
  need(f, MC_EQ, type, calculated(f, MO_AND, type, c->turn, number(f, type, low)),
       number(f, type, r->start & low), old);
  need(f, MC_UGE, type, calculated(f, MO_SUB, type, bound, c->turn),
       number(f, type, r->round), old);
  uint32_t limit = calculated(f, MO_SUB, type, bound, number(f, type, low));
  enter_tables(r);
  uint32_t head = machine_label(f), end = machine_label(f);
  machine_place(f, head);
  for (uint32_t turn = 0; turn < r->round; turn++) {
    for (uint32_t k = 0; k + 1 < r->count; k++) {
      if (k != c->test && k != c->advance && k != c->written && r->is_needed[k]) {
        copy_op(r, k, turn);
      }
    }
  }
  end_round(r);
  uint32_t flag = machine_register(f, MT_I32);
  machine_op(f, MO_COMPARE, type, flag, c->turn, limit)->kind =
      (unsigned char)c->compare;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, head)->c = end;
  machine_place(f, end);
  leave_tables(r);
  need(f, c->compare, type, c->turn, bound, leave);
  forget(r);
}

/* ---------- the function ---------- */

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether F has a loop with such a mask, and nothing in it returns twice. */
static int is_possible_in(const MachineFunction *f) {
  int back = 0, masks = 0;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    back |= op->op == MO_BRANCH && f->labels[op->b] <= i;
    masks |= op->op == MO_AND;
  }
  return back && masks;
}

int machine_rings(MachineMemory *m, MachineFunction *f) {
  if (!is_possible_in(f)) {
    return 0;
  }
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Rings *r = NEW(m, Rings, 1);
  r->f = f;
  r->code = f->code;
  machine_flow(m, f, &r->flow);
  machine_origins(m, f, &r->origins);
  r->writes = NEW(m, uint32_t, registers);
  r->last = NEW(m, uint32_t, registers);
  r->reads = NEW(m, uint32_t, registers);
  r->inside = NEW(m, uint32_t, registers);
  r->used = NEW(m, uint32_t, registers);
  r->names = NEW(m, uint32_t, registers);
  r->facts = NEW(m, Fact, registers);
  r->is_carried = NEW(m, char, registers);
  r->is_wanted = NEW(m, char, registers);
  r->turns = (MachineTurns){.f = f,
                            .code = r->code,
                            .ops = r->ops,
                            .inside = r->inside,
                            .writes = r->writes,
                            .last = r->last};
  for (uint32_t i = 0; i < f->count; i++) {
    MachineOp op = f->code[i];
    machine_reads(f, &op, count_read, r->reads);
    if (op.to != MACHINE_NONE) {
      r->writes[op.to]++;
      r->last[op.to] = i;
    }
    if (op.op == MO_OVERFLOW) {
      r->writes[op.c] += 2;
    }
  }
  MachineInsertion *news = NEW(m, MachineInsertion, r->flow.count + (size_t)1);
  int any = 0;
  for (uint32_t b = 0; b < r->flow.count; b++) {
    if (study(r, b)) {
      news[b] = (MachineInsertion){1, b, b};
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
