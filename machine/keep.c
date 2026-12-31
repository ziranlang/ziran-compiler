/* Keeps in registers what is in memory: a variable of the file while a loop runs, and
 * what every way to a load has loaded already. */
#include "facts.h"

static uint32_t *count_writes(MachineMemory *m, const MachineFunction *f) {
  uint32_t *writes = NEW(m, uint32_t, f->register_count + (size_t)1);
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->to != MACHINE_NONE) {
      writes[op->to]++;
    }
    if (op->op == MO_OVERFLOW) {
      writes[op->c]++;
    }
  }
  return writes;
}

/* ---------- variables of the file ---------- */

/* One access of a private symbol is all of it, so these say everything about it. */
static int is_whole(const MachineSymbol *s, const MachineOp *op) {
  return !op->is_volatile && !op->value && (uint64_t)machine_bytes(op) == s->size &&
         (op->op == MO_LOAD ? op->kind == ML_I32 || op->kind == ML_I64 ||
                                  op->kind == ML_F32 || op->kind == ML_F64
                            : op->kind == MS_I32 || op->kind == MS_I64 ||
                                  op->kind == MS_F32 || op->kind == MS_F64);
}

typedef struct {
  uint32_t *symbol; /* whose address each register has, plus one, or 0 */
  char *shared;     /* the symbols that something else may reach */
  int only_address; /* The present operation loads from or stores to its `a`. */
  const uint32_t *address;
} Uses;

static void see_use(void *data, uint32_t *reg) {
  Uses *s = data;
  if (s->symbol[*reg] && !(s->only_address && reg == s->address)) {
    s->shared[s->symbol[*reg] - 1] = 1;
  }
}

/* Marks the symbols that F uses in other ways than to load and store them. */
static void find_shared(MachineMemory *m, const MachineUnit *u, MachineFunction *f,
                        char *shared) {
  uint32_t *writes = count_writes(m, f);
  Uses uses = {.symbol = NEW(m, uint32_t, f->register_count + (size_t)1),
               .shared = shared};
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if (op->op == MO_SYMBOL) {
      uses.symbol[op->to] = op->a + 1;
      shared[op->a] |= writes[op->to] != 1 || op->value;
    }
  }
  for (size_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    uses.address = &op->a;
    uses.only_address = 0;
    if (op->op == MO_LOAD || op->op == MO_STORE) {
      uint32_t s = uses.symbol[op->a];
      uses.only_address = s && is_whole(u->symbols + s - 1, op);
    }
    machine_reads(f, op, see_use, &uses);
  }
}

char *machine_private(MachineUnit *u) {
  char *private = calloc(u->symbol_count + 1, 1);
  if (!private) {
    zx_error("out of memory");
  }
  for (size_t k = 0; k < u->address_count; k++) {
    private[u->addresses[k].symbol] = 1;
  }
  MachineMemory memory = {0};
  for (size_t k = 0; k < u->function_count; k++) {
    machine_reset(&memory);
    find_shared(&memory, u, u->functions[k], private);
  }
  machine_release(&memory);
  /* So far these are the shared ones. */
  for (size_t k = 0; k < u->symbol_count; k++) {
    const MachineSymbol *s = u->symbols + k;
    private[k] = !private[k] && s->binding == MB_LOCAL && !s->is_thread_local &&
                 (s->place == MD_DATA || s->place == MD_ZERO) &&
                 (s->size == 4 || s->size == 8);
  }
  return private;
}

/* Functions of the C library that call nothing in the program. */
static int stays_away(const MachineUnit *u, const MachineOp *op) {
  static const char *const names[] = {
      "abs",     "acos",    "asin",    "atan",   "atan2",   "calloc", "ceil",
      "cos",     "exp",     "fabs",    "floor",  "fmod",    "free",   "log",
      "malloc",  "memchr",  "memcmp",  "memcpy", "memmove", "memset", "pow",
      "sin",     "sqrt",    "strcat",  "strchr", "strcmp",  "strcpy", "strlen",
      "strncmp", "strncpy", "strrchr", "strstr", "tan"};
  if (op->op != MO_CALL) {
    return 0;
  }
  const MachineSymbol *s = u->symbols + op->a;
  if (s->place != MD_UNDEFINED || s->is_near || !s->name) {
    return 0;
  }
  for (size_t k = 0; k < sizeof names / sizeof *names; k++) {
    if (!strcmp(s->name, names[k])) {
      return 1;
    }
  }
  return 0;
}

typedef struct {
  const MachineUnit *u;
  MachineFunction *f;
  MachineMemory *m;
  const char *private;
  MachineFlow flow;
  uint32_t *symbol; /* whose address each register has, plus one, or 0 */
  uint32_t head;
  char *inside; /* the blocks of the present loop */
  char *tests;  /* and those that can only leave it at its start */
} Loop;

/* PRIVATE does not know the constants that got a symbol after it was made. */
static int is_private(const Loop *l, uint32_t s) {
  return (l->u->symbols[s].place == MD_DATA || l->u->symbols[s].place == MD_ZERO) &&
         l->private[s];
}

/* The variable that OP loads or stores, plus one, or 0. */
static uint32_t variable_of(const Loop *l, const MachineOp *op) {
  uint32_t s = op->op == MO_LOAD || op->op == MO_STORE ? l->symbol[op->a] : 0;
  return s && is_private(l, s - 1) ? s : 0;
}

/* Finds the blocks of all loops that begin at HEAD. Returns how many, or 0. */
static uint32_t find_inside(Loop *l, uint32_t *list) {
  const MachineFlow *flow = &l->flow;
  const MachineBlock *head = flow->blocks + l->head;
  uint32_t count = 0, size = 0;
  memset(l->inside, 0, flow->count);
  for (uint32_t e = 0; e < head->before_count; e++) {
    uint32_t from = flow->edges[head->before + e];
    if (flow->blocks[from].order && machine_dominates(flow, l->head, from) &&
        !l->inside[from]) {
      l->inside[from] = 1;
      list[count++] = from;
    }
  }
  if (!count) {
    return 0;
  }
  if (!l->inside[l->head]) {
    l->inside[l->head] = 1;
    size++;
  }
  while (count) {
    uint32_t k = list[--count];
    const MachineBlock *b = flow->blocks + k;
    size++;
    for (uint32_t e = 0; k != l->head && e < b->before_count; e++) {
      uint32_t from = flow->edges[b->before + e];
      if (flow->blocks[from].order && !l->inside[from]) {
        l->inside[from] = 1;
        list[count++] = from;
      }
    }
  }
  return size;
}

/* The block after block K if K is a small test that may leave the loop, which a copy in
 * front of the loop can do for the first turn, else V_NONE. */
static uint32_t behind_test(const Loop *l, uint32_t k) {
  enum { MOST_COPIED = 16 };

  const MachineBlock *b = l->flow.blocks + k;
  const MachineOp *last = l->f->code + b->end - 1;
  if (last->op != MO_BRANCH || b->end - b->first > MOST_COPIED) {
    return V_NONE;
  }
  uint32_t yes = l->flow.label_block[last->b], no = l->flow.label_block[last->c];
  if (l->inside[yes] == l->inside[no] || yes == l->head || no == l->head) {
    return V_NONE;
  }
  for (const MachineOp *op = l->f->code + b->first; op < last; op++) {
    switch (op->op) {
    case MO_CONST:
    case MO_SYMBOL:
    case MO_COPY:
    case MO_ADD:
    case MO_SUB:
    case MO_MUL:
    case MO_AND:
    case MO_OR:
    case MO_XOR:
    case MO_SHL:
    case MO_COMPARE:
    case MO_CONVERT:
      break;
    case MO_LOAD:
      if (op->is_volatile) {
        return V_NONE;
      }
      break;
    default:
      return V_NONE;
    }
  }
  return l->inside[yes] ? yes : no;
}

/* Marks the tests that the loop begins with. Returns how many there are. */
static uint32_t find_tests(Loop *l) {
  enum { MOST_TESTS = 3 };

  uint32_t count = 0;
  memset(l->tests, 0, l->flow.count);
  for (uint32_t k = l->head, next; count < MOST_TESTS; k = next) {
    next = behind_test(l, k);
    if (next == V_NONE || (k != l->head && l->flow.blocks[k].before_count != 1)) {
      break;
    }
    l->tests[k] = 1;
    count++;
  }
  return count;
}

/* Whether all accesses of S have one type, one happens in every turn, and a store
 * before the loop ends if there is any: another thread must not see a store that the
 * program does not do. With AFTER_TESTS, as if the tests at its start could not leave
 * the loop. */
static int is_worth(const Loop *l, uint32_t s, int after_tests, int *stores) {
  const MachineFlow *flow = &l->flow;
  int always = 0, before_exits = 0;
  unsigned type = 0;
  *stores = 0;
  for (uint32_t k = 0; k < flow->count; k++) {
    int loads_here = 0, stores_here = 0;
    for (uint32_t i = flow->blocks[k].first; l->inside[k] && i < flow->blocks[k].end;
         i++) {
      if (variable_of(l, l->f->code + i) == s) {
        if (type && type != l->f->code[i].type) {
          return 0;
        }
        type = l->f->code[i].type;
        loads_here |= l->f->code[i].op == MO_LOAD;
        stores_here |= l->f->code[i].op == MO_STORE;
      }
    }
    if (!loads_here && !stores_here) {
      continue;
    }
    *stores |= stores_here;
    int turns = 1, exits = stores_here;
    for (uint32_t from = 0; from < flow->count; from++) {
      const MachineBlock *b = flow->blocks + from;
      for (uint32_t e = 0; l->inside[from] && e < b->next_count; e++) {
        uint32_t to = flow->edges[b->next + e];
        if (to == l->head) {
          turns &= machine_dominates(flow, k, from);
        } else if (!l->inside[to]) {
          exits &= (after_tests && l->tests[from]) || machine_dominates(flow, k, from);
        }
      }
    }
    always |= turns;
    before_exits |= exits && (turns || !after_tests);
  }
  return always && (!*stores || before_exits);
}

/* The labels that OP goes to: LABELS[k] instead of each that begins block K, if any. */
static void redirect(const Loop *l, MachineOp *op, const uint32_t *labels) {
  MachineFunction *f = l->f;
  uint32_t *targets[2] = {NULL, NULL};
  if (op->op == MO_JUMP) {
    targets[0] = &op->a;
  } else if (op->op == MO_BRANCH) {
    targets[0] = &op->b;
    targets[1] = &op->c;
  } else if (op->op == MO_SWITCH) {
    MachineSwitch *s = f->switches + op->b;
    targets[0] = &s->other;
    for (uint32_t k = 0; k < s->count; k++) {
      uint32_t *label = &f->cases[s->first + k].label;
      uint32_t made = labels[l->flow.label_block[*label]];
      *label = made ? made - 1 : *label;
    }
  }
  for (int n = 0; n < 2; n++) {
    if (targets[n]) {
      uint32_t made = labels[l->flow.label_block[*targets[n]]];
      *targets[n] = made ? made - 1 : *targets[n];
    }
  }
}

/* Loads S in front of the loop, keeps it in a register there and stores it behind. If S
 * is 0, copies the test at the start of the loop to the front of it instead. */
static void change_loop(Loop *l, uint32_t s, int stores) {
  MachineFunction *f = l->f;
  const MachineFlow *flow = &l->flow;
  MachineOp load = {0}, store = {0};
  for (uint32_t k = 0; k < flow->count; k++) {
    for (uint32_t i = flow->blocks[k].first; l->inside[k] && i < flow->blocks[k].end;
         i++) {
      const MachineOp *op = f->code + i;
      if (s && variable_of(l, op) == s) {
        *(op->op == MO_LOAD ? &load : &store) = *op;
      }
    }
  }
  unsigned type = load.op ? load.type : store.type;
  if (s && !load.op) {
    load = store;
    load.op = MO_LOAD;
    load.kind = type == MT_I32   ? ML_I32
                : type == MT_I64 ? ML_I64
                : type == MT_F32 ? ML_F32
                                 : ML_F64;
    load.b = MACHINE_NONE;
  }
  uint32_t kept = s ? machine_register(f, type) : 0, blocks = flow->count;
  /* New operations in front of these blocks: the label there plus one, for the ways
   * from outside to the start and from inside to what follows. */
  uint32_t *enter = NEW(l->m, uint32_t, blocks + (size_t)1);
  uint32_t *leave = NEW(l->m, uint32_t, blocks + (size_t)1);
  uint32_t *start = NEW(l->m, uint32_t, blocks + (size_t)1);
  uint32_t *own = NEW(l->m, uint32_t, blocks + (size_t)1);
  size_t labels = f->label_count;
  enter[l->head] = machine_label(f) + 1;
  for (uint32_t k = 0; stores && k < blocks; k++) {
    const MachineBlock *b = flow->blocks + k;
    for (uint32_t e = 0; l->inside[k] && e < b->next_count; e++) {
      uint32_t to = flow->edges[b->next + e];
      if (!l->inside[to] && !leave[to]) {
        leave[to] = machine_label(f) + 1;
      }
    }
  }
  MachineOp *old = f->code;
  uint32_t line = f->line;
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t k = 0; k < blocks; k++) {
    const MachineBlock *b = flow->blocks + k;
    uint32_t made = enter[k] ? enter[k] : leave[k];
    if (made) {
      f->line = old[b->first].line;
      if (k && !machine_ends(f, old + b->first - 1) &&
          (l->inside[k - 1] != 0) == (enter[k] != 0)) {
        /* What comes from above is on the other way. */
        own[k] = machine_label(f) + 1;
        machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, own[k] - 1, MACHINE_NONE);
      }
      f->labels[made - 1] = (uint32_t)f->count;
      for (uint32_t i = b->first; !s && i < b->end; i++) {
        *machine_op(f, MO_NOTHING, 0, 0, 0, 0) = old[i];
      }
    }
    if (made && s) {
      uint32_t address = machine_register(f, MT_I64);
      machine_op(f, MO_SYMBOL, MT_I64, address, s - 1, MACHINE_NONE);
      MachineOp *op = machine_op(f, MO_NOTHING, 0, 0, 0, 0);
      *op = enter[k] ? load : store;
      op->line = f->line;
      op->a = address;
      *(enter[k] ? &op->to : &op->b) = kept;
    }
    start[k] = (uint32_t)f->count;
    for (uint32_t i = b->first; i < b->end; i++) {
      MachineOp op = old[i];
      if (s && l->inside[k] && variable_of(l, &op) == s) {
        op = (MachineOp){.op = MO_COPY,
                         .type = (unsigned char)type,
                         .line = op.line,
                         .to = op.op == MO_LOAD ? op.to : kept,
                         .a = op.op == MO_LOAD ? kept : op.b,
                         .b = MACHINE_NONE,
                         .c = MACHINE_NONE};
      } else if (i + 1 == b->end) {
        redirect(l, &op, l->inside[k] ? leave : enter);
      }
      *machine_op(f, MO_NOTHING, 0, 0, 0, 0) = op;
    }
  }
  free(old);
  f->line = line;
  for (size_t k = 0; k < labels; k++) {
    if (flow->label_block[k] != V_NONE) {
      f->labels[k] = start[flow->label_block[k]];
    }
  }
  for (uint32_t k = 0; k < blocks; k++) {
    if (own[k]) {
      f->labels[own[k] - 1] = start[k];
    }
  }
}

/* Keeps one variable during the largest loop where that is possible. */
static int keep_one(Loop *l) {
  MachineFunction *f = l->f;
  uint32_t blocks, *list, best = 0, best_head = 0, most = 0;
  int best_stores = 0, best_test = 0;
  machine_flow(l->m, f, &l->flow);
  blocks = l->flow.count;
  list = NEW(l->m, uint32_t, blocks + (size_t)1);
  l->inside = NEW(l->m, char, blocks + (size_t)1);
  l->tests = NEW(l->m, char, blocks + (size_t)1);
  l->symbol = NEW(l->m, uint32_t, f->register_count + (size_t)1);
  int any = 0;
  for (size_t i = 0; i < f->count; i++) {
    if (f->code[i].op == MO_SYMBOL) {
      l->symbol[f->code[i].to] = f->code[i].a + 1;
      any |= is_private(l, f->code[i].a);
    }
  }
  if (!any) {
    return 0;
  }
  for (l->head = 1; l->head < blocks; l->head++) {
    uint32_t size = l->flow.blocks[l->head].order ? find_inside(l, list) : 0;
    if (size <= most) {
      continue;
    }
    int is_closed = 1;
    for (uint32_t k = 0; k < blocks; k++) {
      const MachineBlock *b = l->flow.blocks + k;
      for (uint32_t i = b->first; l->inside[k] && i < b->end; i++) {
        const MachineOp *op = f->code + i;
        is_closed &=
            ((op->op != MO_CALL && op->op != MO_CALL_VALUE) || stays_away(l->u, op)) &&
            op->op != MO_FENCE && op->op != MO_ATOMIC && op->op != MO_PAUSE;
      }
    }
    for (size_t i = 0; is_closed && i < f->count; i++) {
      uint32_t s = variable_of(l, f->code + i);
      int stores;
      if (!s || s == best) {
        continue;
      }
      int is_kept = is_worth(l, s, 0, &stores);
      if (is_kept || (find_tests(l) && is_worth(l, s, 1, &stores))) {
        best = s;
        best_test = !is_kept;
        best_head = l->head;
        best_stores = stores;
        most = size;
        break;
      }
    }
  }
  if (!best) {
    return 0;
  }
  l->head = best_head;
  find_inside(l, list);
  change_loop(l, best_test ? 0 : best, best_stores && !best_test);
  return 1;
}

int machine_keep(MachineMemory *m, const MachineUnit *u, const char *private,
                 MachineFunction *f) {
  enum { MOST_CHANGES = 8, MOST_BLOCKS = 400 };

  if (!f->count || !machine_ends(f, f->code + f->count - 1)) {
    return 0;
  }
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
  }
  int changed = 0;
  for (int n = 0, more = 1; more && n < MOST_CHANGES; n++) {
    MachineMemory mark = *m;
    Loop l = {.u = u, .f = f, .m = m, .private = private};
    more = f->label_count < MOST_BLOCKS && keep_one(&l);
    changed |= more;
    machine_back(m, mark);
  }
  return changed;
}

/* ---------- loads ---------- */

enum { MOST_WORDS = 24, MOST_LEAVES = 6, MOST_DEPTH = 6 };

/* How a load gets its address, from registers that may change later. */
typedef struct {
  uint32_t at, block;
  uint32_t words[MOST_WORDS], count;
  uint32_t leaves[MOST_LEAVES], leaf_count;
  uint32_t first; /* the first operation in its block that belongs to it */
} Address;

typedef struct {
  MachineFunction *f;
  MachineFlow flow;
  uint32_t *writes, *def, *block_of;
} Again;

static int add_word(Address *a, uint32_t word) {
  if (a->count == MOST_WORDS) {
    return 0;
  }
  a->words[a->count++] = word;
  return 1;
}

static int describe(const Again *g, Address *a, uint32_t r, int depth) {
  const MachineOp *op = g->f->code + g->def[r];
  if (g->writes[r] == 1 && r >= g->f->parameter_count) {
    int fixed = is_fixed(op);
    if (fixed || (depth < MOST_DEPTH && g->block_of[g->def[r]] == a->block &&
                  g->def[r] < a->at &&
                  (op->op == MO_ADD || op->op == MO_SUB || op->op == MO_MUL ||
                   op->op == MO_SHL || op->op == MO_CONVERT || op->op == MO_COPY))) {
      if (op->op == MO_COPY) {
        a->first = g->def[r] < a->first ? g->def[r] : a->first;
        return describe(g, a, op->a, depth + 1);
      }
      if (!add_word(a, op->op | (uint32_t)op->type << 8 | (uint32_t)op->kind << 16 |
                           (uint32_t)op->result << 24)) {
        return 0;
      }
      if (fixed) {
        return add_word(a, op->op == MO_CONST ? 0 : op->a) &&
               add_word(a, (uint32_t)op->value) &&
               add_word(a, (uint32_t)((uint64_t)op->value >> 32));
      }
      a->first = g->def[r] < a->first ? g->def[r] : a->first;
      return describe(g, a, op->a, depth + 1) &&
             (op->op == MO_CONVERT || describe(g, a, op->b, depth + 1));
    }
  }
  uint32_t k = 0;
  while (k < a->leaf_count && a->leaves[k] != r) {
    k++;
  }
  if (k == MOST_LEAVES) {
    return 0;
  }
  a->leaves[k] = r;
  a->leaf_count += k == a->leaf_count;
  return add_word(a, UINT32_MAX) && add_word(a, r);
}

/* Whether OP changes a register of the address, or what the load A finds there. */
static int disturbs(const MachineFunction *f, const MachineOp *op, const Address *a) {
  for (uint32_t k = 0; k < a->leaf_count; k++) {
    if (op->to == a->leaves[k] || (op->op == MO_OVERFLOW && op->c == a->leaves[k])) {
      return 1;
    }
  }
  const MachineOp *load = f->code + a->at;
  switch (op->op) {
  case MO_STORE:
    return op->is_volatile || may_share(op, load);
  case MO_MOVE:
  case MO_FILL:
  case MO_ATOMIC:
  case MO_FENCE:
  case MO_PAUSE:
  case MO_CALL:
  case MO_CALL_VALUE:
  case MO_VA_START:
  case MO_SWITCH_STACK:
  case MO_SAVED_REGISTERS:
  case MO_ALLOCATE:
    return 1;
  default:
    return 0;
  }
}

/* Replaces the loads in LIST that find what A has loaded on every way to them. */
static int reuse(Again *g, MachineMemory *m, const Address *a, const Address *list,
                 const uint32_t *same, uint32_t count) {
  enum { NOTHING, HAS, LOST };

  const MachineFlow *flow = &g->flow;
  MachineFunction *f = g->f;
  MachineMemory mark = *m;
  char *does = NEW(m, char, flow->count + (size_t)1);
  char *in = NEW(m, char, flow->count + (size_t)1);
  uint32_t *sorted = NEW(m, uint32_t, flow->count + (size_t)1), reached = 0;
  for (uint32_t k = 0; k < flow->count; k++) {
    const MachineBlock *b = flow->blocks + k;
    if (!b->order) {
      continue;
    }
    sorted[b->order - 1] = k;
    reached++;
    in[k] = k != 0;
    for (uint32_t i = b->end; i-- > b->first && !does[k];) {
      does[k] = i == a->at ? HAS : disturbs(f, f->code + i, a) ? LOST : NOTHING;
    }
  }
  for (int changed = 1; changed;) {
    changed = 0;
    for (uint32_t n = 0; n < reached; n++) {
      const MachineBlock *b = flow->blocks + sorted[n];
      char has = in[sorted[n]];
      for (uint32_t e = 0; has && e < b->before_count; e++) {
        uint32_t from = flow->edges[b->before + e];
        if (flow->blocks[from].order) {
          has = does[from] == HAS || (does[from] == NOTHING && in[from]);
        }
      }
      changed |= has != in[sorted[n]];
      in[sorted[n]] = has;
    }
  }
  int replaced = 0;
  for (uint32_t n = 0; n < count; n++) {
    const Address *b = list + same[n];
    MachineOp *load = f->code + b->at;
    if (b->at == a->at || load->op != MO_LOAD) {
      continue;
    }
    int has = in[b->block];
    for (uint32_t i = flow->blocks[b->block].first; i < b->at; i++) {
      has = i == a->at || (has && !disturbs(f, f->code + i, a));
    }
    if (has) {
      *load = (MachineOp){.op = MO_COPY,
                          .type = load->type,
                          .line = load->line,
                          .to = load->to,
                          .a = f->code[a->at].to,
                          .b = MACHINE_NONE,
                          .c = MACHINE_NONE};
      replaced = 1;
    }
  }
  machine_back(m, mark);
  return replaced;
}

static int is_same(const MachineFunction *f, const Address *a, const Address *b) {
  const MachineOp *x = f->code + a->at, *y = f->code + b->at;
  return x->kind == y->kind && x->type == y->type && x->value == y->value &&
         x->aliases == y->aliases && a->count == b->count &&
         !memcmp(a->words, b->words, a->count * sizeof *a->words);
}

int machine_reuse(MachineMemory *m, MachineFunction *f) {
  enum { MOST_LOADS = 400, MOST_WORK = 4000000 };

  uint32_t loads = 0;
  for (size_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    loads += op->op == MO_LOAD && !op->is_volatile;
  }
  if (loads < 2 || loads > MOST_LOADS) {
    return 0;
  }
  MachineMemory mark = *m;
  Again g = {.f = f};
  machine_flow(m, f, &g.flow);
  g.writes = count_writes(m, f);
  g.def = NEW(m, uint32_t, f->register_count + (size_t)1);
  g.block_of = NEW(m, uint32_t, f->count + 1);
  Address *list = NEW(m, Address, loads);
  uint32_t *same = NEW(m, uint32_t, loads);
  char *done = NEW(m, char, loads);
  for (uint32_t k = 0; k < g.flow.count; k++) {
    for (uint32_t i = g.flow.blocks[k].first; i < g.flow.blocks[k].end; i++) {
      g.block_of[i] = k;
      if (f->code[i].to != MACHINE_NONE) {
        g.def[f->code[i].to] = i;
      }
    }
  }
  uint32_t count = 0;
  for (uint32_t k = 0; k < g.flow.count; k++) {
    for (uint32_t i = g.flow.blocks[k].first;
         g.flow.blocks[k].order && i < g.flow.blocks[k].end; i++) {
      if (f->code[i].op != MO_LOAD || f->code[i].is_volatile) {
        continue;
      }
      Address *a = list + count;
      *a = (Address){.at = i, .block = k, .first = i};
      int works = describe(&g, a, f->code[i].a, 0);
      /* The parts must use what the registers hold when the load happens. */
      for (uint32_t n = a->first; works && n < i; n++) {
        for (uint32_t leaf = 0; leaf < a->leaf_count; leaf++) {
          works &= f->code[n].to != a->leaves[leaf] &&
                   !(f->code[n].op == MO_OVERFLOW && f->code[n].c == a->leaves[leaf]);
        }
      }
      count += (uint32_t)works;
    }
  }
  int changed = 0;
  size_t work = 0;
  for (uint32_t k = 0; k < count && work < MOST_WORK; k++) {
    if (done[k]) {
      continue;
    }
    uint32_t found = 0;
    for (uint32_t n = k; n < count; n++) {
      if (!done[n] && is_same(f, list + k, list + n)) {
        same[found++] = n;
        done[n] = 1;
      }
    }
    for (uint32_t n = 0; found > 1 && n < found; n++) {
      const MachineOp *load = f->code + list[same[n]].at;
      if (load->op == MO_LOAD && g.writes[load->to] == 1) {
        changed |= reuse(&g, m, list + same[n], list, same, found);
        work += f->count;
      }
    }
  }
  machine_back(m, mark);
  return changed;
}
