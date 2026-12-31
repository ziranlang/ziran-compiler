/* Lets a loop with another loop in it do several of its turns side by side:
 *
 *   for (int k = 0; k < n; k++)
 *     for (int j = 0; j < m; j++) c[j] += a[k] * b[k][j];
 *
 * In front of it goes a copy whose inner loop does, for each J, what several turns of
 * the outer one do with it, in their order:
 *
 *   c[j] = ((c[j] + a[k] * b[k][j]) + a[k + 1] * b[k + 1][j]) + ...
 *
 * What one of these steps gives the next one stays in a register instead of in memory,
 * and sums that each outer turn has for itself no longer wait for each other. Such a
 * sum in memory, as in c[i][j] += a[i][k] * b[k][j], is only written when the inner
 * loop is over. Every float comes from the same ones in the same order as before.
 * Registers in front of the inner loop have the addresses of its rows, so that
 * a[i * n + j] with ints needs no other calculation in it than a[j].
 *
 * Sums whose outer turns read places next to each other go into vectors: with
 *
 *   for (int j = 0; j < n; j++) for (int k = 0; k < m; k++) c[j] += a[k] * b[k][j];
 *
 * each lane is an outer turn, so the floats of a sum still come one after another. Such
 * a loop goes in front of the one that does fewer turns, each in registers of its own.
 *
 * The old loop does the turns that are left, and all of them if there are few, or if
 * arrays overlap. machine_vectors comes next and may use vectors for the inner loop. */
#include "facts.h"
#include "turns.h"

enum {
  PLAIN_TURNS = 4,      /* side by side, each in its registers */
  MOST_TURNS = 16,      /* or as lanes of vectors */
  MOST_PARTS = 4,       /* vectors for one register of all these turns */
  VECTOR = 16,          /* bytes */
  LEAST_PACKED = 4,     /* turns of the inner loop that are worth vectors */
  PACKED_FLOATS = 10,   /* as MOST_FLOATS */
  MOST_OPERATIONS = 96, /* of both loops */
  MOST_INNER = 64,      /* of the new inner loop, for machine_vectors */
  MOST_SUMS = 192,      /* the same with sums, which it does not take */
  MOST_ACCESSES = 16,   /* to memory */
  MOST_TERMS = 6,       /* of an address */
  MOST_WRAPS = 8,       /* indexes that may not wrap */
  MOST_TESTS = 8,       /* of two ranges of addresses in each new turn */
  NEAR = 64,            /* bytes between accesses to a row that share a test */
  LEAST_TESTED = 16,    /* turns of the inner loop that are worth such tests */
  MOST_FLOATS = 14,     /* registers that the inner loop needs all the time */
  MOST_BASES = 10,      /* the same for addresses */
  LEAST_WRAPS = 8,      /* turns that are worth tests of indexes for addresses alone */
  LARGE = 1 << 20,      /* a factor or a number of an index */
  FRONT = MOST_TURNS    /* in front of all, where there is no outer turn yet */
};

/* Where an operation of the outer loop is: around the inner loop or in it. */
typedef enum { BEFORE, INSIDE, AFTER } Part;

/* What a value depends on. */
enum { ON_OUTER = 1, ON_INNER = 2 };

/* What a term is multiplied with: nothing, or the number of a turn. */
typedef enum { ONCE, BY_OUTER, BY_INNER } Times;

typedef struct {
  unsigned char op; /* MO_SYMBOL or MO_STACK with its number in REG, or MO_NOTHING */
  unsigned char times;
  unsigned char extended; /* an i32: MV_SIGN or MV_ZERO makes an i64 of it, plus one */
  uint32_t reg;
  uint32_t from; /* the operation of the loops that writes REG plus one, or 0 */
  int64_t factor;
} Term;

/* An integer as a sum: terms, OUTER and INNER times the numbers of the turns, and a
 * number. That of an i32 may be too large for it; Wrap says when it is not. */
typedef struct {
  unsigned char known;
  unsigned char varies; /* A term is something else in each outer turn. */
  uint32_t wraps;       /* a bit for each Wrap that must not happen */
  int64_t outer, inner, number;
  Term terms[MOST_TERMS];
  uint32_t count;
} Sum;

typedef struct {
  uint32_t at; /* the operation */
  Part part;
  Sum place;
  int64_t size;
  uint32_t object; /* the symbol or stack object it is in plus one, or 0 */
  unsigned char is_symbol, is_store;
  unsigned char stays; /* a store to the same place in each outer turn */
  uint32_t touched;    /* a bit for each store of the inner loop that may touch it */
} Access;

/* An i32 that becomes an index: its sum has to fit. */
typedef struct {
  uint32_t at; /* the MO_CONVERT */
  Sum sum;
} Wrap;

/* The program finds out whether what two accesses touch overlaps, with others next to
 * them: from LOW on and below HIGH, seen from their own places. */
typedef struct {
  uint32_t at[2]; /* accesses */
  int64_t low[2], high[2];
} Test;

/* A place that the inner loop goes through, for all accesses at a fixed distance. Its
 * address is that in BASE plus STEP times the number of the turn. If that is no factor
 * of an address in the processor, BASE goes on by MORE after each turn. */
typedef struct {
  uint32_t first; /* of these accesses */
  int64_t step;
  unsigned char moves;
  unsigned char is_near; /* All outer turns have one, at the distance of the access. */
  uint32_t base[MOST_TURNS], more;
} Row;

/* A register of the function. */
typedef struct {
  uint32_t writes;       /* by the operations of the loops */
  uint32_t reads;        /* the same */
  uint32_t now;          /* the last of them that writes it so far, plus one */
  unsigned char parts;   /* a bit for each Part that writes it */
  unsigned char carried; /* A turn of the inner loop gets it from the one before. */
  unsigned char differs; /* Each outer turn needs one of its own. */
  unsigned char lifted;  /* A load in front of the new inner loop writes it. */
  uint32_t row;          /* its names in Jam.names plus one */
} Register;

/* A vector full of what register NAME holds, before the inner turn writes it or after.
 */
typedef struct {
  uint32_t name, vector;
  int is_written;
} Splat;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  const MachineOp *code; /* the operations of the function before */
  MachineFlow flow;
  uint32_t *writes, *last, *reads; /* of each register in the function */
  uint32_t *in_loops, *in_inner;   /* MachineTurns.inside for both loops */
  Register *registers;
  uint32_t *before; /* each block: the label of the new loop in front of it plus one */
  unsigned char *is_latch; /* each block: it goes back to such a loop */

  /* One pair of loops: */
  uint32_t head, enter, body, latch; /* blocks. ENTER is HEAD or between it and BODY. */
  uint32_t ops[MOST_OPERATIONS], count;
  uint32_t guard;      /* The operations before it are those of HEAD. */
  uint32_t inner, end; /* the first operation of the inner loop, and behind it */
  uint32_t skips;      /* the register that says whether BODY runs at all, or none */
  int skips_if;
  MachineTurns turns, inner_turns;
  MachineCounter outer_counter, inner_counter;
  Sum sums[MOST_OPERATIONS];
  uint32_t sources[MOST_OPERATIONS][2]; /* what writes the operands A and B plus one */
  unsigned char depends[MOST_OPERATIONS];
  unsigned char simple[MOST_OPERATIONS]; /* It can be done again in front. */
  unsigned char fixed[MOST_OPERATIONS];  /* the same in front of the outer loop */
  unsigned char differs[MOST_OPERATIONS];
  unsigned char
      lifted[MOST_OPERATIONS]; /* a load that goes in front of the inner loop */
  Wrap wraps[MOST_WRAPS];
  uint32_t wrap_count;
  uint32_t needed; /* a bit for each Wrap that matters */
  Access accesses[MOST_ACCESSES];
  uint32_t access_count;
  /* Each access: the inner loop keeps what is in its place in registers. */
  unsigned char rests[MOST_ACCESSES];
  Row rows[MOST_ACCESSES];
  uint32_t row_of[MOST_ACCESSES], count_of_rows; /* each access: its row plus one */
  Test tests[MOST_TESTS];
  uint32_t test_count, range_count;
  uint32_t first_at;      /* the operation that gives the inner counter its start */
  int knows_first;        /* START is that number. */
  int64_t start, trips;   /* TRIPS: of the inner loop, or 0 if that is not known */
  uint32_t turns_at_once; /* turns of the outer loop */
  uint32_t lanes;         /* of a vector, or 0 if each turn has registers of its own */
  uint32_t plain, packed; /* the turns at once of both kinds of new loops, or 0 */
  int escapes;            /* Something behind the loops needs what they calculate. */
  uint32_t first, bound, final; /* registers in front: the inner turns */
  uint32_t made[MOST_TURNS + 1][2][MOST_OPERATIONS]; /* copies in front plus one */
  uint32_t names[MOST_OPERATIONS][MOST_TURNS];       /* registers in the new loop */
  uint32_t vectors[MOST_OPERATIONS][MOST_PARTS];     /* those of all turns in vectors */
  uint32_t resting[MOST_ACCESSES][MOST_TURNS];       /* what is in places that rest */
  uint32_t resting_vectors[MOST_ACCESSES][MOST_PARTS];
  Splat splats[2 * MOST_OPERATIONS];
  uint32_t splat_count;
  uint32_t row_count;
} Jam;

static const MachineOp *op_at(const Jam *j, uint32_t k) {
  return j->code + j->ops[k];
}

static Part part_of(const Jam *j, uint32_t k) {
  return k < j->inner ? BEFORE : k < j->end ? INSIDE : AFTER;
}

/* What register R of the old loops is in number TURN of the outer turns. */
static uint32_t name_of(const Jam *j, uint32_t r, uint32_t turn) {
  uint32_t row = j->registers[r].row;
  return row ? j->names[row - 1][turn] : r;
}

/* ---------- which loops ---------- */

static int goes_only_to(const Jam *j, uint32_t from, uint32_t to) {
  const MachineBlock *b = j->flow.blocks + from;
  return b->next_count == 1 && j->flow.edges[b->next] == to;
}

static int add_block(Jam *j, uint32_t block, int without_jump) {
  const MachineBlock *b = j->flow.blocks + block;
  uint32_t end = b->end;
  if (without_jump) {
    unsigned op = j->code[end - 1].op;
    end -= op == MO_JUMP || op == MO_BRANCH;
  }
  if (j->count + (end - b->first) > MOST_OPERATIONS) {
    return 0;
  }
  for (uint32_t i = b->first; i < end; i++) {
    j->ops[j->count++] = i;
  }
  return 1;
}

static const MachineOp *branch_of(const Jam *j, uint32_t block) {
  const MachineBlock *b = j->flow.blocks + block;
  const MachineOp *end = j->code + b->end - 1;
  return b->end > b->first && end->op == MO_BRANCH ? end : NULL;
}

/* Finds the loop around the one that is only block BODY, if it has no other blocks than
 * one in front of it, or two, and one behind it. */
static int find_blocks(Jam *j, uint32_t body) {
  const MachineFlow *flow = &j->flow;
  const MachineBlock *b = flow->blocks + body;
  const MachineOp *end = branch_of(j, body);
  if (!b->order || !end || b->before_count != 2 || flow->label_block[end->b] != body ||
      flow->label_block[end->c] == body) {
    return 0;
  }
  uint32_t latch = flow->label_block[end->c];
  uint32_t enter = flow->edges[b->before] == body ? flow->edges[b->before + 1]
                                                  : flow->edges[b->before];
  const MachineOp *back = branch_of(j, latch);
  if (!back || latch == enter || enter == body) {
    return 0;
  }
  uint32_t head = flow->label_block[back->b];
  if (head == body || head == latch || flow->label_block[back->c] == head) {
    return 0;
  }
  const MachineOp *guard = NULL;
  if (enter != head) {
    /* HEAD decides whether to go to ENTER or past the inner loop. */
    const MachineBlock *e = flow->blocks + enter;
    guard = branch_of(j, head);
    if (e->before_count != 1 || flow->edges[e->before] != head ||
        !goes_only_to(j, enter, body)) {
      return 0;
    }
  } else if (!goes_only_to(j, head, body)) {
    guard = branch_of(j, head);
    if (!guard) {
      return 0;
    }
  }
  j->skips = MACHINE_NONE;
  if (guard) {
    uint32_t yes = flow->label_block[guard->b], no = flow->label_block[guard->c];
    uint32_t in = enter == head ? body : enter;
    if (!((yes == in && no == latch) || (no == in && yes == latch))) {
      return 0;
    }
    j->skips = guard->a;
    j->skips_if = yes == latch;
  } else if (enter != head) {
    return 0;
  }
  if (flow->blocks[latch].before_count != (guard ? 2u : 1u)) {
    return 0;
  }
  j->head = head;
  j->enter = enter;
  j->body = body;
  j->latch = latch;
  j->count = 0;
  if (!add_block(j, head, 1)) {
    return 0;
  }
  j->guard = j->count;
  if (enter != head && !add_block(j, enter, 1)) {
    return 0;
  }
  j->inner = j->count;
  if (!add_block(j, body, 0)) {
    return 0;
  }
  j->end = j->count;
  return add_block(j, latch, 0);
}

/* Whether OP does nothing but calculate or read or write memory once. */
static int is_plain(const MachineOp *op) {
  if (op->op == MO_LOAD || op->op == MO_STORE) {
    return !op->is_volatile;
  }
  return op->op != MO_OVERFLOW && (op->op <= MO_UHIGH || op->op == MO_SYMBOL ||
                                   op->op == MO_STACK || op->op == MO_VECTOR);
}

/* ---------- what the loops calculate ---------- */

typedef struct {
  Jam *j;
  uint32_t at;
  unsigned depends;
  int fine;
} Reading;

/* The operation at READING reads register REG. */
static void read_register(void *data, uint32_t *reg) {
  Reading *reading = data;
  Jam *j = reading->j;
  uint32_t r = *reg, k = reading->at;
  Register *known = j->registers + r;
  known->reads++;
  if (r == j->outer_counter.turn) {
    reading->depends |= ON_OUTER;
  } else if (r == j->inner_counter.turn && part_of(j, k) == INSIDE) {
    reading->depends |= ON_INNER;
  } else if (known->writes) {
    if (!known->now) {
      reading->fine = 0; /* It comes from the outer turn before. */
    } else if (part_of(j, k) == INSIDE && j->in_inner[r] &&
               j->in_inner[r] - 1 >= k - j->inner) {
      known->carried = 1;
      reading->depends |= ON_OUTER | ON_INNER;
    } else {
      reading->depends |= j->depends[known->now - 1];
    }
  }
}

/* Whether A and B of OP are registers, if they are there. */
static int has_operands(const MachineOp *op) {
  return op->op != MO_NOTHING && op->op != MO_CONST && op->op != MO_SYMBOL &&
         op->op != MO_STACK && op->op != MO_BRANCH;
}

/* What writes operand SIDE of operation K, plus one, or 0 if it comes from in front of
 * the loops or counts turns. */
static uint32_t source_of(const Jam *j, uint32_t k, int side) {
  uint32_t r = side ? op_at(j, k)->b : op_at(j, k)->a;
  if (!has_operands(op_at(j, k)) || r == MACHINE_NONE || r == j->outer_counter.turn ||
      (r == j->inner_counter.turn && part_of(j, k) == INSIDE)) {
    return 0;
  }
  return j->registers[r].now;
}

static int is_integer(const Jam *j, uint32_t r) {
  return j->f->types[r] == MT_I32 || j->f->types[r] == MT_I64;
}

/* The sum that operand SIDE of operation K is. */
static Sum sum_of(const Jam *j, uint32_t k, int side) {
  uint32_t r = side ? op_at(j, k)->b : op_at(j, k)->a, from = j->sources[k][side];
  if (r == j->outer_counter.turn) {
    return (Sum){.known = 1, .outer = 1};
  }
  if (r == j->inner_counter.turn && part_of(j, k) == INSIDE) {
    return (Sum){.known = 1, .inner = 1};
  }
  if (!is_integer(j, r) || j->registers[r].carried) {
    return (Sum){0};
  }
  if (!from) {
    return (Sum){.known = 1, .terms = {{.reg = r, .factor = 1}}, .count = 1};
  }
  if (part_of(j, k) == AFTER && j->depends[from - 1] & ON_INNER) {
    return (Sum){0}; /* of the last inner turn */
  }
  return j->sums[from - 1];
}

static int same_term(const Term *a, const Term *b) {
  return a->op == b->op && a->times == b->times && a->reg == b->reg &&
         a->extended == b->extended && (a->op != MO_NOTHING || a->from == b->from);
}

static int is_far(int64_t x) {
  return x > INT64_C(1) << 40 || x < -(INT64_C(1) << 40);
}

/* A = A + B * FACTOR */
static int add(Sum *a, const Sum *b, int64_t factor) {
  if (is_far(b->outer) || is_far(b->inner) || is_far(b->number) || factor > LARGE ||
      factor < -LARGE || is_far(a->outer) || is_far(a->inner) || is_far(a->number)) {
    return 0;
  }
  a->outer += b->outer * factor;
  a->inner += b->inner * factor;
  a->number += b->number * factor;
  a->varies |= b->varies;
  a->wraps |= b->wraps;
  for (uint32_t k = 0; k < b->count; k++) {
    uint32_t n = 0;
    if (is_far(b->terms[k].factor)) {
      return 0;
    }
    while (n < a->count && !same_term(a->terms + n, b->terms + k)) {
      n++;
    }
    if (n == MOST_TERMS) {
      return 0;
    }
    if (n == a->count) {
      a->terms[a->count++] = b->terms[k];
      a->terms[n].factor = 0;
    }
    a->terms[n].factor += b->terms[k].factor * factor;
    if (!a->terms[n].factor) {
      a->terms[n] = a->terms[--a->count];
    }
  }
  return 1;
}

static int is_plain_number(const Sum *s) {
  return s->known && !s->count && !s->outer && !s->inner;
}

/* Only a register that has one value in all turns of the inner loop. */
static int is_term(const Sum *s) {
  return s->known && s->count == 1 && !s->outer && !s->inner && !s->number &&
         s->terms[0].factor == 1 && s->terms[0].times == ONCE;
}

/* A * B, where A counts turns and B is a register. */
static int multiply(Sum *made, const Sum *a, const Sum *b) {
  if (!is_term(b) || b->varies || !a->known || a->count || a->number > LARGE ||
      a->number < -LARGE) {
    return 0;
  }
  *made = (Sum){.known = 1, .wraps = a->wraps | b->wraps};
  const int64_t factors[] = {
      [ONCE] = a->number, [BY_OUTER] = a->outer, [BY_INNER] = a->inner};
  for (unsigned times = ONCE; times <= BY_INNER; times++) {
    if (factors[times]) {
      Term *term = made->terms + made->count++;
      *term = b->terms[0];
      term->times = (unsigned char)times;
      term->factor = factors[times];
    }
  }
  return 1;
}

/* Whether A, the operand of the MO_CONVERT at K, is still that sum as an i64. */
static int extend(Jam *j, uint32_t k, Sum *a) {
  const MachineOp *op = op_at(j, k);
  if (is_plain_number(a)) {
    a->number = op->kind == MV_SIGN ? (int32_t)a->number : (int64_t)(uint32_t)a->number;
    return 1;
  }
  unsigned outer = 0, inner = 0, products = 0;
  int plain =
      !a->count && !a->number && a->outer + a->inner == 1 && (!a->outer || !a->inner);
  for (uint32_t n = 0; n < a->count; n++) {
    Term *term = a->terms + n;
    term->extended = (unsigned char)(op->kind + 1);
    outer |= term->times == BY_OUTER;
    inner |= term->times == BY_INNER;
    if (term->times != ONCE) {
      products++;
      if (term->factor != 1 || op->kind != MV_SIGN) {
        return 0;
      }
    }
    if (term->factor > LARGE || term->factor < -LARGE) {
      return 0;
    }
  }
  outer |= a->outer != 0;
  inner |= a->inner != 0;
  if (is_term(a)) {
    return 1;
  }
  if ((outer && op->kind != (j->outer_counter.compare == MC_LT ? MV_SIGN : MV_ZERO)) ||
      (inner && op->kind != (j->inner_counter.compare == MC_LT ? MV_SIGN : MV_ZERO))) {
    return 0;
  }
  if (plain) {
    return 1; /* The number of a turn is below its bound. */
  }
  if (a->varies || products > 1 || a->outer > LARGE || a->outer < -LARGE ||
      a->inner > LARGE || a->inner < -LARGE || a->number > LARGE ||
      a->number < -LARGE || j->wrap_count == MOST_WRAPS) {
    return 0;
  }
  j->wraps[j->wrap_count] = (Wrap){k, *a};
  a->wraps |= 1u << j->wrap_count++;
  return 1;
}

/* The sum that operation K gives, if it is one. */
static int follow(Jam *j, uint32_t k, Sum *made) {
  const MachineOp *op = op_at(j, k);
  Sum a, b;
  switch (op->op) {
  case MO_CONST:
    *made = (Sum){.known = 1, .number = machine_number(op)};
    return 1;
  case MO_SYMBOL:
  case MO_STACK:
    *made = (Sum){.known = 1,
                  .number = op->value,
                  .terms = {{.op = op->op, .reg = op->a, .from = k + 1, .factor = 1}},
                  .count = 1};
    return 1;
  case MO_COPY:
    *made = sum_of(j, k, 0);
    return made->known;
  case MO_CONVERT:
    if (op->type != MT_I32 || op->result != MT_I64 || op->kind > MV_ZERO) {
      return 0;
    }
    *made = sum_of(j, k, 0);
    return made->known && extend(j, k, made);
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_SHL:
    a = sum_of(j, k, 0);
    b = sum_of(j, k, 1);
    break;
  default:
    return 0;
  }
  if (!a.known || !b.known) {
    return 0;
  }
  if (op->op == MO_ADD || op->op == MO_SUB) {
    *made = a;
    return add(made, &b, op->op == MO_ADD ? 1 : -1);
  }
  if (op->op == MO_SHL) {
    if (!is_plain_number(&b) || b.number < 0 || b.number > 20) {
      return 0;
    }
    b.number = INT64_C(1) << b.number;
  }
  if (is_plain_number(&a) || is_plain_number(&b)) {
    *made = (Sum){.known = 1};
    return is_plain_number(&b) ? add(made, &a, b.number) : add(made, &b, a.number);
  }
  return multiply(made, &a, &b) || multiply(made, &b, &a);
}

/* Integer operations with the operands A and B that never fail. */
static int is_simple(const MachineOp *op) {
  return op->op == MO_CONST || op->op == MO_COPY || op->op == MO_ADD ||
         op->op == MO_SUB || op->op == MO_MUL ||
         (op->op >= MO_AND && op->op <= MO_COMPARE) || op->op == MO_SYMBOL ||
         op->op == MO_STACK || op->op == MO_CONVERT;
}

/* Whether C lets no two operations of these types touch the same bytes. */
static int have_other_types(const MachineOp *x, const MachineOp *y) {
  return !x->aliases && !y->aliases &&
         (machine_bytes(x) != machine_bytes(y) ||
          machine_is_float(x) != machine_is_float(y));
}

/* Whether the load at K gives the same in all turns if its address does. */
static int stays_there(const Jam *j, uint32_t k) {
  for (uint32_t n = 0; n < j->count; n++) {
    if (op_at(j, n)->op == MO_STORE && !have_other_types(op_at(j, n), op_at(j, k))) {
      return 0;
    }
  }
  return 1;
}

static void find_sum(Jam *j, uint32_t k) {
  const MachineOp *op = op_at(j, k);
  int fixed = is_simple(op) && !j->depends[k];
  int simple = is_simple(op) || (op->op == MO_LOAD && part_of(j, k) == INSIDE &&
                                 !(j->depends[k] & ON_INNER));
  for (int side = 0; simple && side < 2; side++) {
    uint32_t from = j->sources[k][side];
    simple &= !from || part_of(j, from - 1) == BEFORE || j->simple[from - 1];
    fixed &= !from || j->fixed[from - 1];
  }
  j->simple[k] = (unsigned char)simple;
  j->fixed[k] = (unsigned char)(simple && fixed);
  j->sums[k] = (Sum){0};
  if (op->to == MACHINE_NONE || !is_integer(j, op->to) || follow(j, k, j->sums + k)) {
    return;
  }
  j->sums[k] = (Sum){0};
  if (!(j->depends[k] & ON_INNER) && (part_of(j, k) == BEFORE || simple)) {
    j->sums[k] = (Sum){.known = 1,
                       .varies = j->depends[k] != 0,
                       .terms = {{.reg = op->to, .from = k + 1, .factor = 1}},
                       .count = 1};
  }
}

/* Notes what operation K does to memory. */
static int find_access(Jam *j, uint32_t k) {
  const MachineOp *op = op_at(j, k);
  if (op->op != MO_LOAD && op->op != MO_STORE) {
    return 1;
  }
  if (j->access_count == MOST_ACCESSES) {
    return 0;
  }
  Access *access = j->accesses + j->access_count++;
  *access = (Access){.at = k,
                     .part = part_of(j, k),
                     .place = sum_of(j, k, 0),
                     .size = machine_bytes(op),
                     .is_store = op->op == MO_STORE};
  Sum *place = &access->place;
  place->number += op->value;
  if (is_far(place->number) || is_far(place->inner) || is_far(place->outer)) {
    place->known = 0;
  }
  int by_outer = place->outer != 0;
  for (uint32_t n = 0; place->known && n < place->count; n++) {
    const Term *term = place->terms + n;
    unsigned char is_symbol = term->op == MO_SYMBOL;
    uint32_t object = term->op != MO_NOTHING ? term->reg + 1
                      : term->from || term->times != ONCE
                          ? 0
                          : machine_base(&j->turns, term->reg, &is_symbol);
    by_outer |= term->times == BY_OUTER;
    if (object && (access->object || term->factor != 1)) {
      access->object = 0;
      break;
    }
    if (object) {
      access->object = object;
      access->is_symbol = is_symbol;
    }
  }
  access->stays = access->is_store && access->part == INSIDE && place->known &&
                  !place->varies && !by_outer;
  return 1;
}

/* Goes through the operations of both loops in the order in which a turn does them. */
static int walk(Jam *j) {
  j->access_count = j->wrap_count = 0;
  for (uint32_t k = 0; k < j->count; k++) {
    MachineOp op = *op_at(j, k);
    Reading reading = {.j = j, .at = k, .fine = 1};
    machine_reads(j->f, &op, read_register, &reading);
    if (!reading.fine) {
      return 0;
    }
    j->sources[k][0] = source_of(j, k, 0);
    j->sources[k][1] = source_of(j, k, 1);
    if (op.op == MO_LOAD && part_of(j, k) != INSIDE) {
      reading.depends |= ON_OUTER;
    } else if (op.op == MO_LOAD && !stays_there(j, k)) {
      reading.depends |= ON_OUTER | ON_INNER;
    }
    j->depends[k] = (unsigned char)reading.depends;
    if (!find_access(j, k)) {
      return 0;
    }
    if (op.op != MO_BRANCH) {
      find_sum(j, k);
    }
    if (op.to != MACHINE_NONE) {
      j->registers[op.to].now = k + 1;
    }
  }
  if (j->skips != MACHINE_NONE) {
    j->registers[j->skips].reads++;
  }
  /* Nothing but the branches reads what the tests of the loops give. */
  return j->registers[op_at(j, j->end - 1)->a].reads == 1 &&
         j->registers[op_at(j, j->count - 1)->a].reads == 1;
}

/* ---------- which accesses may change places ---------- */

static int is_defined(const Jam *j, const Access *a) {
  return !a->is_symbol || j->u->symbols[a->object - 1].place != MD_UNDEFINED;
}

/* Whether the types or the names of two arrays tell that they never overlap. */
static int never_meet(const Jam *j, const Access *a, const Access *b) {
  return have_other_types(op_at(j, a->at), op_at(j, b->at)) ||
         (a->object && b->object &&
          (a->is_symbol != b->is_symbol ||
           (a->object != b->object && (is_defined(j, a) || is_defined(j, b)))));
}

/* Whether the places of A and B have a distance that is known in any two turns. */
static int is_comparable(const Sum *a, const Sum *b) {
  Sum rest = *a;
  if (a->varies || b->varies || a->outer != b->outer || !add(&rest, b, -1) ||
      rest.count) {
    return 0;
  }
  for (uint32_t n = 0; n < a->count; n++) {
    if (a->terms[n].times != ONCE) {
      return 0;
    }
  }
  return 1;
}

/* Whether that distance is the same in every turn of both loops. */
static int is_same_row(const Sum *a, const Sum *b) {
  Sum rest = *a;
  return a->inner == b->inner && a->outer == b->outer && add(&rest, b, -1) &&
         !rest.count;
}

static int is_same_place(const Sum *a, const Sum *b) {
  return is_comparable(a, b) && a->inner == b->inner && a->number == b->number;
}

/* Whether something of SIZE bytes at 0 and something of OTHER bytes at DISTANCE plus M
 * times STEP overlap for an M from FROM on and below COUNT. */
static int meets(int64_t distance, int64_t step, int64_t from, int64_t count,
                 int64_t size, int64_t other) {
  if (step < 0) {
    return meets(-distance, -step, from, count, other, size);
  }
  if (step && distance + step * from <= -other) {
    from = (-other - distance) / step + 1;
  }
  int64_t at = distance + step * from;
  return from < count && at > -other && at < size;
}

/* Whether what Z does in a turn of the outer loop may touch what X does in an earlier
 * turn, which it now comes before. The inner loop has TRIPS turns. */
static int changes_order(const Jam *j, const Access *x, const Access *z,
                         int64_t trips) {
  int64_t distance = z->place.number - x->place.number;
  if (z->part > x->part || (z->part == x->part && x->part != INSIDE)) {
    return 0;
  }
  for (uint32_t d = 1; d < j->turns_at_once; d++) {
    int64_t apart = distance + d * z->place.outer;
    if (x->part == z->part) {
      if (x->place.inner != z->place.inner ||
          meets(apart, -z->place.inner, 1, trips, x->size, z->size)) {
        return 1;
      }
      continue;
    }
    int64_t step = z->place.inner - x->place.inner; /* One of them is 0. */
    if ((step && !j->knows_first) ||
        meets(apart + step * j->start, step, 0, step ? trips : 1, x->size, z->size)) {
      return 1;
    }
  }
  return 0;
}

/* The same for store S, which waits until the last of several turns has come to it, or
 * until the tests, and access A. */
static int waits_too_long(const Jam *j, const Access *s, const Access *a) {
  int64_t distance = a->place.number - s->place.number;
  if (s->part == INSIDE && s->stays && a->part == INSIDE && a != s) {
    return !is_same_place(&s->place, &a->place) &&
           (s->place.inner != a->place.inner ||
            meets(distance, 0, 0, 1, s->size, a->size));
  }
  if (s->part == BEFORE && a->part == BEFORE && !a->is_store) {
    for (uint32_t d = a->at < s->at; d < j->turns_at_once; d++) {
      if (meets(distance + d * s->place.outer, 0, 0, 1, s->size, a->size)) {
        return 1;
      }
    }
  }
  return 0;
}

/* Whether a load gives what a store of the same bytes got. */
static int gives_back(const Jam *j, const Access *store, const Access *load) {
  const MachineOp *s = op_at(j, store->at), *l = op_at(j, load->at);
  return s->type == l->type && store->size == load->size && store->size >= 4;
}

/* Whether the turns can do S and A, of which one is a store, in the new order. */
static int keep_order(const Jam *j, const Access *s, const Access *a, int64_t trips) {
  return !changes_order(j, s, a, trips) && !changes_order(j, a, s, trips) &&
         !waits_too_long(j, s, a) && !(a->is_store && waits_too_long(j, a, s));
}

/* Several rows at a distance that the program knows are one range from the first to the
 * last one. */
static uint32_t ranges_of(const Jam *j, const Access *a) {
  return a->place.varies ? j->turns_at_once : 1;
}

/* Whether test T is also good for accesses A and B as its SIDE and the other one. */
static int shares_test(const Jam *j, Test *t, int side, const Access *const pair[2]) {
  int64_t distance[2];
  for (int n = 0; n < 2; n++) {
    const Access *x = j->accesses + t->at[n], *a = pair[n ^ side];
    distance[n] = a->place.number - x->place.number;
    if (x->part != a->part || !is_same_row(&x->place, &a->place) ||
        distance[n] > NEAR || distance[n] < -NEAR) {
      return 0;
    }
  }
  for (int n = 0; n < 2; n++) {
    int64_t end = distance[n] + pair[n ^ side]->size;
    t->low[n] = distance[n] < t->low[n] ? distance[n] : t->low[n];
    t->high[n] = end > t->high[n] ? end : t->high[n];
  }
  return 1;
}

/* Lets the program find out whether S and A overlap. Returns 0 if that is too much. */
static int test_later(Jam *j, const Access *s, const Access *a) {
  const Access *const pair[2] = {s, a};
  for (uint32_t n = 0; n < j->test_count; n++) {
    if (shares_test(j, j->tests + n, 0, pair) ||
        shares_test(j, j->tests + n, 1, pair)) {
      return 1;
    }
  }
  if (j->test_count == MOST_TESTS) {
    return 0;
  }
  j->tests[j->test_count++] =
      (Test){.at = {(uint32_t)(s - j->accesses), (uint32_t)(a - j->accesses)},
             .high = {s->size, a->size}};
  j->range_count += ranges_of(j, s) * ranges_of(j, a);
  return j->range_count <= MOST_TESTS;
}

enum { WRONG, IN_ORDER, APART };

/* Whether the new loop can do what store S and access A do. What is only known when the
 * program runs goes to j->tests. */
static int compare_accesses(Jam *j, const Access *s, const Access *a) {
  const Sum *x = &s->place, *y = &a->place;
  if (never_meet(j, s, a)) {
    return APART;
  }
  if (!x->known || !y->known) {
    return WRONG;
  }
  j->needed |= x->wraps | y->wraps;
  int same = is_same_place(x, y);
  if (same && a != s && (s->stays || a->stays) &&
      !(s->part == INSIDE && a->part == INSIDE && gives_back(j, s, a))) {
    return WRONG;
  }
  if (is_comparable(x, y)) {
    if (keep_order(j, s, a, j->trips ? j->trips : INT64_C(1) << 40)) {
      return IN_ORDER;
    }
    /* A test would fail each time if they already meet in the first turns. */
    int is_sure = x->inner == y->inner || (s->part != a->part && j->knows_first);
    if (same || (j->trips && j->knows_first) ||
        (is_sure && !keep_order(j, s, a, j->trips ? j->trips : LEAST_TESTED))) {
      return WRONG;
    }
  }
  if (s == a || (j->trips && j->trips < LEAST_TESTED)) {
    return WRONG;
  }
  return test_later(j, s, a) ? APART : WRONG;
}

static int check_accesses(Jam *j) {
  j->needed = j->test_count = j->range_count = 0;
  for (uint32_t k = 0; k < j->access_count; k++) {
    j->accesses[k].touched = 0;
  }
  for (uint32_t s = 0; s < j->access_count; s++) {
    const Access *store = j->accesses + s;
    for (uint32_t k = 0; store->is_store && k < j->access_count; k++) {
      Access *other = j->accesses + k;
      if (other->is_store && k < s) {
        continue;
      }
      int relation = compare_accesses(j, store, other);
      if (relation == WRONG) {
        return 0;
      }
      if (relation != APART && store->part == INSIDE) {
        other->touched |= 1u << s;
      }
    }
  }
  return 1;
}

/* The first access of the inner loop to the place of A. */
static uint32_t place_number(const Jam *j, const Access *a) {
  const Access *b = j->accesses;
  while (b != a && (b->part != INSIDE || !b->place.known ||
                    !is_same_place(&b->place, &a->place))) {
    b++;
  }
  return (uint32_t)(b - j->accesses);
}

/* Whether accesses A and B of the inner loop may touch the same bytes in one turn. What
 * they do in different ones has its order. */
static int touch(const Jam *j, uint32_t a, uint32_t b) {
  const Access *x = j->accesses + a, *y = j->accesses + b;
  if (x->place.known && y->place.known && is_comparable(&x->place, &y->place) &&
      !x->place.inner && !y->place.inner) {
    return meets(y->place.number - x->place.number, 0, 0, 1, x->size, y->size);
  }
  return ((x->touched >> b | y->touched >> a) & 1) != 0;
}

/* Whether a register can stand for the place of access number P as long as the inner
 * loop runs: it is the same in all turns of it, and nothing else in it touches it. */
static int can_rest(const Jam *j, uint32_t p) {
  const Access *a = j->accesses + p;
  uint32_t from = j->sources[a->at][0], stores = 0;
  if (a->part != INSIDE || !a->place.known || a->place.inner || a->size < 4 ||
      (from && j->depends[from - 1] & ON_INNER)) {
    return 0;
  }
  for (uint32_t k = 0; k < j->access_count; k++) {
    const Access *b = j->accesses + k;
    if (b->part != INSIDE) {
      continue;
    }
    if (!b->place.known || !is_same_place(&a->place, &b->place)) {
      if (touch(j, p, k)) {
        return 0;
      }
    } else if (b->stays || b->size != a->size ||
               op_at(j, b->at)->type != op_at(j, a->at)->type) {
      return 0;
    } else {
      stores += b->is_store;
    }
  }
  return stores != 0;
}

/* The accesses to one place rest together. */
static void find_rests(Jam *j) {
  unsigned char can[MOST_ACCESSES];
  for (uint32_t k = 0; k < j->access_count; k++) {
    can[k] = (unsigned char)can_rest(j, k);
  }
  for (uint32_t k = 0; k < j->access_count; k++) {
    j->rests[k] = can[k];
    for (uint32_t n = 0; can[k] && n < j->access_count; n++) {
      const Access *a = j->accesses + k, *b = j->accesses + n;
      j->rests[k] &= b->part != INSIDE || !b->place.known ||
                     !is_same_place(&a->place, &b->place) || can[n];
    }
  }
}

/* ---------- what each outer turn needs for itself ---------- */

typedef struct {
  const Jam *j;
  int differs;
} Difference;

static void read_difference(void *data, uint32_t *reg) {
  Difference *difference = data;
  difference->differs |= difference->j->registers[*reg].differs;
}

static const Access *access_at(const Jam *j, uint32_t k) {
  const Access *a = j->accesses;
  while (a->at != k) {
    a++;
  }
  return a;
}

/* Whether the load at K gives the same in all turns of the new inner loop. */
static int can_lift(const Jam *j, uint32_t k) {
  uint32_t from = j->sources[k][0];
  if (op_at(j, k)->op != MO_LOAD || part_of(j, k) != INSIDE) {
    return 0;
  }
  const Access *a = access_at(j, k);
  return !a->touched && a->place.known && !(from && j->depends[from - 1] & ON_INNER);
}

static void find_differences(Jam *j) {
  for (uint32_t k = 0; k < j->count; k++) {
    uint32_t to = op_at(j, k)->to;
    j->lifted[k] = (unsigned char)can_lift(j, k);
    if (to != MACHINE_NONE) {
      Register *r = j->registers + to;
      r->differs = to != j->inner_counter.turn &&
                   (r->carried || r->parts & 1u << AFTER || r->parts & (r->parts - 1));
      r->lifted = j->lifted[k];
    }
  }
  for (uint32_t k = 0; k < j->count; k++) {
    MachineOp op = *op_at(j, k);
    Difference difference = {j, part_of(j, k) == AFTER || op.op == MO_STORE};
    machine_reads(j->f, &op, read_difference, &difference);
    if (op.op == MO_LOAD) {
      difference.differs |= part_of(j, k) != INSIDE || access_at(j, k)->touched != 0;
    }
    if (op.to != MACHINE_NONE) {
      difference.differs |= j->registers[op.to].differs;
      j->registers[op.to].differs = difference.differs != 0;
    }
    j->differs[k] = difference.differs != 0;
  }
}

/* ---------- the addresses of the inner loop ---------- */

static int has_term(const Sum *s, Times times) {
  for (uint32_t n = 0; n < s->count; n++) {
    if (s->terms[n].times == times) {
      return 1;
    }
  }
  return 0;
}

/* Whether a register in front of the inner loop can help with the address of A. */
static int has_row(const Jam *j, const Access *a) {
  return a->part == INSIDE && a->place.known && !j->lifted[a->at] &&
         !(a->place.varies && has_term(&a->place, BY_INNER)) &&
         !(a->place.wraps && j->trips && j->trips < LEAST_WRAPS);
}

static void find_rows(Jam *j) {
  j->count_of_rows = 0;
  for (uint32_t k = 0; k < j->access_count; k++) {
    const Access *a = j->accesses + k;
    j->row_of[k] = 0;
    if (j->rests[k] || !has_row(j, a)) {
      continue;
    }
    j->needed |= a->place.wraps;
    for (uint32_t n = 0; n < j->count_of_rows && !j->row_of[k]; n++) {
      const Sum *first = &j->accesses[j->rows[n].first].place;
      int64_t distance = a->place.number - first->number;
      if (is_same_row(first, &a->place) && distance > -LARGE && distance < LARGE) {
        j->row_of[k] = n + 1;
      }
    }
    if (!j->row_of[k]) {
      int64_t step = a->place.inner, outer = a->place.outer;
      j->rows[j->count_of_rows++] =
          (Row){.first = k,
                .step = step,
                .moves = has_term(&a->place, BY_INNER) ||
                         (step && step != 1 && step != 2 && step != 4 && step != 8),
                .is_near = !a->place.varies && !has_term(&a->place, BY_OUTER) &&
                           outer > -LARGE && outer < LARGE};
      j->row_of[k] = j->count_of_rows;
    }
  }
}

/* ---------- whether it is worth it ---------- */

/* How many registers all outer turns need for a value. */
static uint32_t copies_of(const Jam *j) {
  return j->lanes ? j->turns_at_once / j->lanes : j->turns_at_once;
}

typedef struct {
  Jam *j;
  uint32_t floats, *seen, count;
} Pressure;

static void count_floats(void *data, uint32_t *reg) {
  Pressure *p = data;
  const Register *r = p->j->registers + *reg;
  if (p->j->f->types[*reg] < MT_F32 ||
      (p->j->in_inner[*reg] && !r->carried && !r->lifted)) {
    return;
  }
  for (uint32_t n = 0; n < p->count; n++) {
    if (p->seen[n] == *reg) {
      return;
    }
  }
  p->seen[p->count++] = *reg;
  p->floats += r->differs ? copies_of(p->j) : 1;
}

/* Whether the inner loop adds up floats in registers. */
static int has_sums(const Jam *j) {
  for (uint32_t k = 0; k < j->access_count; k++) {
    if (j->rests[k] && op_at(j, j->accesses[k].at)->type >= MT_F32) {
      return 1;
    }
  }
  for (uint32_t k = j->inner; k < j->end; k++) {
    uint32_t to = op_at(j, k)->to;
    if (to != MACHINE_NONE && j->f->types[to] >= MT_F32 && j->registers[to].carried) {
      return 1;
    }
  }
  return 0;
}

/* Whether the registers of the processor are enough for the new inner loop. */
static int has_room(Jam *j) {
  uint32_t seen[3 * MOST_OPERATIONS], size = 0, bases = 0;
  Pressure pressure = {.j = j, .seen = seen};
  for (uint32_t k = j->inner; k < j->end; k++) {
    MachineOp op = *op_at(j, k);
    size += j->lifted[k] ? 0 : j->differs[k] ? copies_of(j) : 1;
    machine_reads(j->f, &op, count_floats, &pressure);
  }
  for (uint32_t k = 0; k < j->access_count; k++) {
    const Access *a = j->accesses + k;
    if (j->rests[k] && place_number(j, a) == k && op_at(j, a->at)->type >= MT_F32) {
      pressure.floats += copies_of(j);
    }
    int is_new =
        a->part == INSIDE && !j->lifted[a->at] && !j->rests[k] && !j->row_of[k];
    for (uint32_t n = 0; is_new && n < k; n++) {
      const Access *b = j->accesses + n;
      is_new = b->part != INSIDE || !is_same_row(&a->place, &b->place);
    }
    if (is_new) {
      uint32_t r = op_at(j, a->at)->a;
      bases += j->registers[r].differs ? j->turns_at_once : 1;
    }
  }
  for (uint32_t k = 0; k < j->count_of_rows; k++) {
    bases += j->rows[k].is_near ? 1 : j->turns_at_once;
  }
  return size <= (has_sums(j) ? MOST_SUMS : MOST_INNER) &&
         pressure.floats <= (j->lanes ? PACKED_FLOATS : MOST_FLOATS) &&
         bases <= MOST_BASES;
}

/* Whether a store and a load of the inner loop become a register, or whether sums, of
 * floats or in memory, no longer wait for each other. */
static int is_worth_it(const Jam *j) {
  if (has_sums(j)) {
    return 1;
  }
  for (uint32_t s = 0; s < j->access_count; s++) {
    const Access *store = j->accesses + s;
    int is_sum = store->stays || (store->is_store && store->part == INSIDE &&
                                  store->place.known && !store->place.inner);
    for (uint32_t k = 0; is_sum && k < j->access_count; k++) {
      const Access *load = j->accesses + k;
      if (!load->is_store && load->part == INSIDE &&
          is_same_place(&store->place, &load->place)) {
        return 1;
      }
    }
  }
  return 0;
}

/* The operation on vectors that does OP in each lane, or MX_KINDS. */
static unsigned packed_kind(const MachineOp *op) {
  static const unsigned char kinds[2][4] = {
      {MX_ADD_F32, MX_SUB_F32, MX_MUL_F32, MX_DIV_F32},
      {MX_ADD_F64, MX_SUB_F64, MX_MUL_F64, MX_DIV_F64}};
  return op->type >= MT_F32 && op->type <= MT_F64 && op->op >= MO_ADD &&
                 op->op <= MO_DIV
             ? kinds[op->type == MT_F64][op->op - MO_ADD]
             : MX_KINDS;
}

static unsigned lane_type(const Jam *j) {
  return j->lanes == 2 ? MT_F64 : MT_F32;
}

/* How many of the floats that the inner loop calculates are in a vector, or 0. */
static uint32_t find_lanes(const Jam *j) {
  for (uint32_t k = j->inner; k < j->end; k++) {
    if (packed_kind(op_at(j, k)) != MX_KINDS) {
      return op_at(j, k)->type == MT_F64 ? 2 : 4;
    }
  }
  return 0;
}

typedef struct {
  const Jam *j;
  int fine;
} Reads;

/* Whether the inner loop gives each outer turn a number in R of its own. */
static int is_own_number(const Jam *j, uint32_t r) {
  const Register *known = j->registers + r;
  return known->parts & 1u << INSIDE && known->differs && !known->lifted &&
         j->f->types[r] < MT_F32;
}

/* A register that the operations behind the inner loop read: vectors have it, or it can
 * be calculated again. */
static void read_after(void *data, uint32_t *reg) {
  Reads *reads = data;
  const Jam *j = reads->j;
  uint32_t r = *reg;
  if (is_own_number(j, r)) {
    uint32_t k = j->inner + j->in_inner[r] - 1;
    reads->fine &= j->simple[k] && !(j->depends[k] & ON_INNER);
  } else if (j->registers[r].parts & 1u << INSIDE && j->registers[r].differs) {
    reads->fine &= j->f->types[r] == lane_type(j) || j->registers[r].lifted;
  }
}

/* Whether each outer turn can be a lane of the vectors: each load of the inner loop is
 * the same for all of them or goes on by one float, and it stores nothing before its
 * end. What else differs between them are only sums of floats, and integers that the
 * addresses no longer need. */
static int can_pack(const Jam *j) {
  unsigned lane = lane_type(j);
  uint32_t turns = machine_trip_count(&j->turns, &j->outer_counter, &j->flow, j->head);
  if (!has_sums(j) || (turns && turns < j->turns_at_once) ||
      (j->trips && j->trips < LEAST_PACKED)) {
    return 0;
  }
  for (uint32_t k = j->inner; k + 1 < j->end; k++) {
    const MachineOp *op = op_at(j, k);
    if (!j->differs[k] || (op->to != MACHINE_NONE && j->f->types[op->to] < MT_F32 &&
                           (op->op != MO_LOAD || j->lifted[k]))) {
      continue;
    }
    if (op->type != lane) {
      return 0;
    }
    if (op->op != MO_LOAD && op->op != MO_STORE) {
      if (op->op != MO_COPY && packed_kind(op) == MX_KINDS) {
        return 0;
      }
      continue;
    }
    const Access *a = access_at(j, k);
    uint32_t n = (uint32_t)(a - j->accesses);
    if (!j->lifted[k] && !j->rests[n] &&
        (op->op == MO_STORE || !j->row_of[n] || !j->rows[j->row_of[n] - 1].is_near ||
         a->place.outer != a->size)) {
      return 0;
    }
  }
  Reads reads = {j, 1};
  for (uint32_t k = j->end; k < j->count; k++) {
    MachineOp op = *op_at(j, k);
    machine_reads(j->f, &op, read_after, &reads);
  }
  return reads.fine;
}

/* ---------- a pair of loops ---------- */

static int find_counters(Jam *j) {
  j->turns.count = j->count;
  j->inner_turns.ops = j->ops + j->inner;
  j->inner_turns.count = j->end - j->inner;
  if (!machine_counter(&j->turns, &j->outer_counter) ||
      !machine_counter(&j->inner_turns, &j->inner_counter)) {
    return 0;
  }
  MachineCounter *c = &j->inner_counter;
  c->advance += j->inner;
  c->written += j->inner;
  c->test += j->inner;
  c = &j->outer_counter;
  return c->advance >= j->end && c->written >= j->end && c->test >= j->end &&
         j->registers[c->turn].writes == 1 && j->registers[c->next].writes == 1 &&
         c->turn != j->inner_counter.turn && j->registers[c->bound].writes <= 1 &&
         j->registers[j->inner_counter.next].parts == 1u << INSIDE &&
         j->registers[j->inner_counter.turn].parts == (1u << BEFORE | 1u << INSIDE) &&
         c->bound != j->inner_counter.turn;
}

/* Whether R is the same in all turns and can be had in front of the loops. */
static int is_ready(const Jam *j, uint32_t r) {
  const Register *known = j->registers + r;
  return !known->writes || (known->writes == 1 && j->fixed[known->now - 1]);
}

/* Notes where each register is written. None is written twice in a part. */
static int find_writes(Jam *j) {
  int fine = 1;
  for (uint32_t k = 0; k < j->count; k++) {
    const MachineOp *op = op_at(j, k);
    int is_test = k + 1 == j->end || k + 1 == j->count;
    fine &= is_test ? op->op == MO_BRANCH : is_plain(op);
    if (op->op == MO_OVERFLOW || op->to == MACHINE_NONE) {
      continue;
    }
    Register *r = j->registers + op->to;
    fine &= !(r->parts & 1u << part_of(j, k));
    r->parts |= (unsigned char)(1u << part_of(j, k));
    r->writes++;
    j->in_loops[op->to] = k + 1;
    if (part_of(j, k) == INSIDE) {
      j->in_inner[op->to] = k - j->inner + 1;
    }
  }
  return fine;
}

static int find_trips(Jam *j) {
  const MachineCounter *c = &j->inner_counter;
  j->first_at = MACHINE_NONE;
  for (uint32_t k = 0; k < j->inner; k++) {
    j->first_at = op_at(j, k)->to == c->turn ? k : j->first_at;
  }
  if (j->first_at == MACHINE_NONE || !j->fixed[j->first_at] || !is_ready(j, c->bound) ||
      !is_ready(j, j->outer_counter.bound) ||
      (j->skips != MACHINE_NONE && !is_ready(j, j->skips))) {
    return 0;
  }
  const Sum *first = j->sums + j->first_at;
  int is_narrow = c->compare == MC_ULT && j->f->types[c->turn] == MT_I32;
  j->knows_first = is_plain_number(first);
  j->start = !j->knows_first ? 0
             : is_narrow     ? (int64_t)(uint32_t)first->number
                             : first->number;
  j->trips = 0;
  const Register *bound = j->registers + c->bound;
  const MachineOp *made =
      bound->writes ? op_at(j, bound->now - 1)
      : j->writes[c->bound] == 1 && c->bound >= j->f->parameter_count
          ? j->code + j->last[c->bound]
          : NULL;
  if (j->knows_first && made && made->op == MO_CONST) {
    int64_t end = is_narrow ? (int64_t)(uint32_t)made->value : machine_number(made);
    if (is_far(end) || is_far(j->start)) {
      return 0;
    }
    j->trips = end > j->start ? end - j->start : 1;
  }
  return j->trips != 1;
}

/* Forgets the pair of loops. */
static void forget_register(void *data, uint32_t *reg) {
  Jam *j = data;
  j->registers[*reg] = (Register){0};
}

static void forget(Jam *j) {
  for (uint32_t k = 0; k < j->count; k++) {
    MachineOp op = *op_at(j, k);
    machine_reads(j->f, &op, forget_register, j);
    if (op.to != MACHINE_NONE) {
      j->registers[op.to] = (Register){0};
      j->in_loops[op.to] = j->in_inner[op.to] = 0;
    }
  }
}

/* Finds out whether TURNS of the outer loop can go side by side and are worth it, as
 * LANES of vectors or, if that is 0, each in registers of its own. */
static int settle(Jam *j, uint32_t turns, uint32_t lanes) {
  j->turns_at_once = turns;
  j->lanes = lanes;
  if (!check_accesses(j)) {
    return 0;
  }
  find_rests(j);
  find_differences(j);
  find_rows(j);
  return is_worth_it(j) && !j->differs[j->first_at] && has_room(j) &&
         (!lanes || can_pack(j));
}

static int study_loops(Jam *j) {
  if (!find_writes(j) || !find_counters(j) || !walk(j) || !find_trips(j)) {
    return 0;
  }
  j->escapes = 0;
  for (uint32_t k = 0; k < j->count; k++) {
    uint32_t to = op_at(j, k)->to;
    j->escapes |= to != MACHINE_NONE && to != j->outer_counter.turn &&
                  j->registers[to].reads != j->reads[to];
  }
  j->plain = j->packed = 0;
  for (uint32_t turns = PLAIN_TURNS; turns > 1 && !j->plain; turns /= 2) {
    j->plain = settle(j, turns, 0) ? turns : 0;
  }
  uint32_t lanes = find_lanes(j);
  for (uint32_t parts = MOST_PARTS; lanes && parts > 1 && !j->packed; parts /= 2) {
    j->packed = settle(j, parts * lanes, lanes) ? parts * lanes : 0;
  }
  if (j->packed && j->plain >= j->packed) {
    j->plain = j->packed > 2 && settle(j, j->packed / 2, 0) ? j->packed / 2 : 0;
  }
  return j->plain || j->packed;
}

static int study(Jam *j, uint32_t body) {
  if (!find_blocks(j, body)) {
    return 0;
  }
  if (study_loops(j)) {
    return 1;
  }
  forget(j);
  return 0;
}

/* ---------- the new loops ---------- */

static uint32_t copy_in_front(Jam *j, uint32_t turn, int last, uint32_t k);

/* What operand SIDE of operation K is in front of the new inner loop, for number TURN
 * of the outer turns, or FRONT, and the first or the last inner turn. */
static uint32_t operand_in_front(Jam *j, uint32_t turn, int last, uint32_t k,
                                 int side) {
  uint32_t r = side ? op_at(j, k)->b : op_at(j, k)->a, from = j->sources[k][side];
  if (r == MACHINE_NONE) {
    return r;
  }
  if (r == j->outer_counter.turn) {
    return name_of(j, r, turn);
  }
  if (r == j->inner_counter.turn && part_of(j, k) == INSIDE) {
    return last ? j->final : j->first;
  }
  if (!from) {
    return r;
  }
  return part_of(j, from - 1) == BEFORE && turn != FRONT
             ? name_of(j, r, turn)
             : copy_in_front(j, turn, last, from - 1);
}

static uint32_t copy_in_front(Jam *j, uint32_t turn, int last, uint32_t k) {
  uint32_t *made = &j->made[turn][last][k];
  if (!*made) {
    MachineOp op = *op_at(j, k);
    if (has_operands(&op)) {
      op.a = operand_in_front(j, turn, last, k, 0);
      op.b = operand_in_front(j, turn, last, k, 1);
    }
    op.to = machine_register(j->f, j->f->types[op.to]);
    *machine_op(j->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    *made = op.to + 1;
  }
  return *made - 1;
}

/* A register that is_ready. */
static uint32_t bring(Jam *j, uint32_t r) {
  const Register *known = j->registers + r;
  return known->writes ? copy_in_front(j, FRONT, 0, known->now - 1) : r;
}

static uint32_t extended(MachineFunction *f, uint32_t r, unsigned kind) {
  return f->types[r] == MT_I32 ? converted(f, kind, MT_I64, r) : r;
}

static uint32_t times(MachineFunction *f, uint32_t r, int64_t factor) {
  return factor == 1 ? r : calculated(f, MO_MUL, MT_I64, r, number(f, MT_I64, factor));
}

/* The register of TERM in front of the inner loop, for number TURN of the outer turns.
 */
static uint32_t term_in_front(Jam *j, const Term *term, uint32_t turn, int last) {
  return !term->from ? term->reg
         : part_of(j, term->from - 1) == BEFORE
             ? name_of(j, term->reg, turn)
             : copy_in_front(j, turn, last, term->from - 1);
}

/* Goes to OTHERWISE if the index of WRAP is not its sum in this corner of the turns. */
static void test_wrap(Jam *j, const Wrap *wrap, uint32_t turn, int last,
                      uint32_t otherwise) {
  MachineFunction *f = j->f;
  unsigned kind = op_at(j, wrap->at)->kind;
  uint32_t outer = extended(f, name_of(j, j->outer_counter.turn, turn), kind);
  uint32_t inner = extended(f, last ? j->final : j->first, kind);
  uint32_t sum = number(f, MT_I64, wrap->sum.number);
  if (wrap->sum.outer) {
    sum = calculated(f, MO_ADD, MT_I64, sum, times(f, outer, wrap->sum.outer));
  }
  if (wrap->sum.inner) {
    sum = calculated(f, MO_ADD, MT_I64, sum, times(f, inner, wrap->sum.inner));
  }
  for (uint32_t n = 0; n < wrap->sum.count; n++) {
    const Term *term = wrap->sum.terms + n;
    uint32_t r = term_in_front(j, term, turn, last);
    r = times(f, extended(f, r, kind), term->factor);
    if (term->times != ONCE) {
      r = calculated(f, MO_MUL, MT_I64, r, term->times == BY_OUTER ? outer : inner);
    }
    sum = calculated(f, MO_ADD, MT_I64, sum, r);
  }
  need(f, MC_EQ, MT_I64, sum, copy_in_front(j, turn, last, wrap->at), otherwise);
}

/* A sum without a wrap in the corners of the turns has none in between. */
static void test_wraps(Jam *j, uint32_t otherwise) {
  for (uint32_t n = 0; n < j->wrap_count; n++) {
    const Wrap *wrap = j->wraps + n;
    unsigned depends = j->depends[wrap->at];
    for (uint32_t corner = 0; j->needed >> n & 1 && corner < 4; corner++) {
      uint32_t turn = corner & 1 ? j->turns_at_once - 1 : 0;
      if ((!turn || depends & ON_OUTER) && (corner < 2 || depends & ON_INNER)) {
        test_wrap(j, wrap, turn, corner >= 2, otherwise);
      }
    }
  }
}

typedef struct {
  uint32_t low, high; /* the first byte and the one behind the last */
} Range;

/* What SIDE of test T touches in outer turn number TURN, or in all of them. */
static Range range_of(Jam *j, const Test *t, int side, uint32_t turn,
                      uint32_t otherwise) {
  MachineFunction *f = j->f;
  const Access *a = j->accesses + t->at[side];
  const MachineOp *op = op_at(j, a->at);
  int64_t below = op->value + t->low[side], above = op->value + t->high[side];
  int goes_down = a->place.inner < 0, is_open = 0, has_rows = 0;
  for (uint32_t n = 0; n < a->place.count; n++) {
    is_open |= a->place.terms[n].times == BY_INNER;
    has_rows |= a->place.terms[n].times == BY_OUTER;
  }
  has_rows &= ranges_of(j, a) == 1;
  int is_long = a->part == INSIDE && (a->place.inner || is_open);
  goes_down &= is_long && !is_open;
  uint32_t end = has_rows ? j->turns_at_once - 1 : turn;
  uint32_t low = operand_in_front(j, turn, goes_down, a->at, 0);
  uint32_t high = operand_in_front(j, end, is_long && !goes_down, a->at, 0);
  if (is_open) {
    need(f, MC_UGE, MT_I64, operand_in_front(j, turn, 1, a->at, 0), low, otherwise);
  }
  if (has_rows) {
    need(f, MC_UGE, MT_I64, operand_in_front(j, end, goes_down, a->at, 0), low,
         otherwise);
  } else if (ranges_of(j, a) == 1) {
    int64_t more = a->place.outer * (j->turns_at_once - 1);
    *(more < 0 ? &below : &above) += more;
  }
  return (Range){calculated(f, MO_ADD, MT_I64, low, number(f, MT_I64, below)),
                 calculated(f, MO_ADD, MT_I64, high, number(f, MT_I64, above))};
}

/* Goes to OTHERWISE if arrays overlap that must not. */
static void test_ranges(Jam *j, uint32_t otherwise) {
  MachineFunction *f = j->f;
  for (uint32_t n = 0; n < j->test_count; n++) {
    const Test *t = j->tests + n;
    for (uint32_t x = 0; x < ranges_of(j, j->accesses + t->at[0]); x++) {
      Range store = range_of(j, t, 0, x, otherwise);
      for (uint32_t y = 0; y < ranges_of(j, j->accesses + t->at[1]); y++) {
        Range other = range_of(j, t, 1, y, otherwise);
        uint32_t flag = machine_register(f, MT_I32), over = machine_label(f);
        uint32_t next = machine_label(f);
        machine_op(f, MO_COMPARE, MT_I64, flag, other.low, store.high)->kind = MC_UGE;
        machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, over)->c = next;
        machine_place(f, next);
        need(f, MC_UGE, MT_I64, store.low, other.high, otherwise);
        machine_place(f, over);
      }
    }
  }
}

typedef struct {
  const Jam *j;
  uint32_t turn;
} Naming;

static void name_read(void *data, uint32_t *reg) {
  const Naming *naming = data;
  *reg = name_of(naming->j, *reg, naming->turn);
}

/* Does operation K for number TURN of the outer turns. */
static void copy_op(Jam *j, uint32_t k, uint32_t turn) {
  MachineOp op = *op_at(j, k);
  Naming naming = {j, turn};
  machine_reads(j->f, &op, name_read, &naming);
  if (op.to != MACHINE_NONE) {
    op.to = name_of(j, op.to, turn);
  }
  *machine_op(j->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
}

/* Names for the registers that the loops write. */
static void name_registers(Jam *j) {
  for (uint32_t k = 0; k < j->count; k++) {
    uint32_t to = op_at(j, k)->to;
    if (to != MACHINE_NONE) {
      j->registers[to].row = 0;
    }
  }
  j->row_count = 0;
  for (uint32_t k = 0; k < j->count; k++) {
    uint32_t to = op_at(j, k)->to;
    if (to == MACHINE_NONE || j->registers[to].row) {
      continue;
    }
    uint32_t *names = j->names[j->row_count++];
    j->registers[to].row = j->row_count;
    for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
      names[turn] = to != j->outer_counter.turn && turn && !j->registers[to].differs
                        ? names[0]
                        : machine_register(j->f, j->f->types[to]);
    }
  }
}

/* What the operations from FIRST on and before END do in all outer turns. */
static void copy_ops(Jam *j, uint32_t first, uint32_t end, int stores) {
  for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
    for (uint32_t k = first; k < end; k++) {
      if ((op_at(j, k)->op == MO_STORE) == stores && (!turn || j->differs[k])) {
        copy_op(j, k, turn);
      }
    }
  }
}

/* Does the loads that give the same in all turns of the inner loop. */
static void lift_loads(Jam *j) {
  for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
    for (uint32_t k = j->inner; k < j->end; k++) {
      if (j->lifted[k] && (!turn || j->differs[k])) {
        MachineOp op = *op_at(j, k);
        op.a = operand_in_front(j, turn, 0, k, 0);
        op.to = name_of(j, op.to, turn);
        *machine_op(j->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
      }
    }
  }
}

/* The accesses to the places that rest, in front of the new inner loop or behind it. */
static void write_rests(Jam *j, int stores) {
  MachineFunction *f = j->f;
  for (uint32_t k = 0; k < j->access_count; k++) {
    const Access *a = j->accesses + k;
    uint32_t place = j->rests[k] ? place_number(j, a) : k;
    if (!j->rests[k] || (stores && !a->is_store)) {
      continue;
    }
    if (place == k && !stores) {
      for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
        j->resting[k][turn] = machine_register(f, op_at(j, a->at)->type);
      }
    }
    /* One of several does. */
    int is_done = a->is_store && !stores;
    for (uint32_t n = 0; n < k; n++) {
      is_done |= j->rests[n] && place_number(j, j->accesses + n) == place &&
                 j->accesses[n].is_store == a->is_store;
    }
    for (uint32_t turn = 0; turn < j->turns_at_once && !is_done; turn++) {
      MachineOp op = *op_at(j, a->at);
      op.a = operand_in_front(j, 0, 0, a->at, 0);
      op.value += turn * a->place.outer;
      *(stores ? &op.b : &op.to) = j->resting[place][turn];
      *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    }
  }
}

/* The number of an inner turn as an i64. */
static uint32_t wide_turn(const Jam *j, uint32_t turn) {
  return extended(j->f, turn, j->inner_counter.compare == MC_LT ? MV_SIGN : MV_ZERO);
}

/* What the addresses of a row go on by from one inner turn to the next. */
static uint32_t step_of(Jam *j, const Row *row) {
  MachineFunction *f = j->f;
  const Sum *place = &j->accesses[row->first].place;
  uint32_t sum = number(f, MT_I64, place->inner);
  for (uint32_t n = 0; n < place->count; n++) {
    const Term *term = place->terms + n;
    if (term->times == BY_INNER) {
      uint32_t r = term_in_front(j, term, 0, 0);
      r = extended(f, r, term->extended ? term->extended - 1u : MV_SIGN);
      sum = calculated(f, MO_ADD, MT_I64, sum, times(f, r, term->factor));
    }
  }
  return sum;
}

/* The registers for the addresses, in front of the new inner loop. */
static void write_rows(Jam *j) {
  MachineFunction *f = j->f;
  for (uint32_t k = 0; k < j->count_of_rows; k++) {
    Row *row = j->rows + k;
    uint32_t at = j->accesses[row->first].at;
    row->more = row->moves ? step_of(j, row) : MACHINE_NONE;
    for (uint32_t turn = 0; turn < (row->is_near ? 1 : j->turns_at_once); turn++) {
      uint32_t base = operand_in_front(j, turn, 0, at, 0);
      if (row->moves) {
        row->base[turn] = machine_register(f, MT_I64);
        machine_op(f, MO_COPY, MT_I64, row->base[turn], base, MACHINE_NONE);
      } else {
        row->base[turn] = calculated(f, MO_SUB, MT_I64, base,
                                     times(f, wide_turn(j, j->first), row->step));
      }
    }
  }
}

/* The rows go on to the next inner turn. */
static void move_rows(Jam *j) {
  for (uint32_t k = 0; k < j->count_of_rows; k++) {
    const Row *row = j->rows + k;
    for (uint32_t turn = 0; row->moves && turn < (row->is_near ? 1 : j->turns_at_once);
         turn++) {
      machine_op(j->f, MO_ADD, MT_I64, row->base[turn], row->base[turn], row->more);
    }
  }
}

/* The load or store A of a row, with its address for number TURN of the outer turns. */
static MachineOp in_row(Jam *j, const Access *a, uint32_t turn) {
  MachineFunction *f = j->f;
  const Row *row = j->rows + j->row_of[a - j->accesses] - 1;
  const Access *first = j->accesses + row->first;
  MachineOp op = *op_at(j, a->at);
  op.a = row->base[row->is_near ? 0 : turn];
  if (!row->moves && row->step) {
    uint32_t inner = wide_turn(j, name_of(j, j->inner_counter.turn, 0));
    op.a = calculated(f, MO_ADD, MT_I64, op.a, times(f, inner, row->step));
  }
  op.value = op_at(j, first->at)->value + a->place.number - first->place.number +
             (row->is_near ? turn * a->place.outer : 0);
  return op;
}

/* Does the load or store A for number TURN of the outer turns. */
static void copy_access(Jam *j, const Access *a, uint32_t turn) {
  if (!j->row_of[a - j->accesses]) {
    copy_op(j, a->at, turn);
    return;
  }
  MachineOp op = in_row(j, a, turn);
  if (op.op == MO_LOAD) {
    op.to = name_of(j, op.to, turn);
  } else {
    op.b = name_of(j, op.b, turn);
  }
  *machine_op(j->f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
}

/* Whether only the end of the inner loop needs the number of the next turn, so that the
 * counter can stay where it is until then. */
static int advances_late(const Jam *j) {
  const MachineCounter *c = &j->inner_counter;
  uint32_t reads = 0;
  for (uint32_t k = j->inner; k < j->end; k++) {
    const MachineOp *op = op_at(j, k);
    reads += (k == c->written || k == c->test) && op->a == c->next;
    reads += k == c->test && op->b == c->next;
  }
  return c->advance != c->written && j->registers[c->next].reads == reads;
}

/* Writes one turn of the new inner loop, without what counts it. */
static void write_inner(Jam *j) {
  MachineFunction *f = j->f;
  const MachineCounter *c = &j->inner_counter;
  uint32_t held[MOST_ACCESSES] = {0}; /* each place: what is to be there plus one */
  int is_late = advances_late(j);
  for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
    for (uint32_t k = j->inner; k + 1 < j->end; k++) {
      const MachineOp *op = op_at(j, k);
      if (k == c->written || k == c->test || j->lifted[k] || (turn && !j->differs[k]) ||
          (k == c->advance && is_late)) {
        continue;
      }
      if (op->op != MO_LOAD && op->op != MO_STORE) {
        copy_op(j, k, turn);
        continue;
      }
      const Access *a = access_at(j, k);
      if (j->rests[a - j->accesses]) {
        uint32_t *rest = &j->resting[place_number(j, a)][turn];
        if (op->op == MO_LOAD) {
          machine_op(f, MO_COPY, op->type, name_of(j, op->to, turn), *rest,
                     MACHINE_NONE);
        } else {
          machine_op(f, MO_COPY, op->type, *rest, name_of(j, op->b, turn),
                     MACHINE_NONE);
        }
        continue;
      }
      int knows = a->place.known && !a->place.varies && a->touched;
      uint32_t place = a->stays || knows ? place_number(j, a) : 0;
      if (op->op == MO_LOAD) {
        if (knows && held[place]) {
          machine_op(f, MO_COPY, op->type, name_of(j, op->to, turn), held[place] - 1,
                     MACHINE_NONE);
        } else {
          copy_access(j, a, turn);
        }
        continue;
      }
      if (a->stays) {
        uint32_t value = name_of(j, op->b, turn);
        held[place] = machine_register(f, op->type) + 1;
        machine_op(f, MO_COPY, op->type, held[place] - 1, value, MACHINE_NONE);
      }
      /* Only the last turn has to write what stays. */
      if (!a->stays || turn + 1 == j->turns_at_once) {
        copy_access(j, a, turn);
      }
    }
  }
}

/* ---------- vectors ---------- */

static uint32_t vector(MachineFunction *f, unsigned kind, uint32_t a, uint32_t b) {
  uint32_t to = calculated(f, MO_VECTOR, MT_V128, a, b);
  f->code[f->count - 1].kind = (unsigned char)kind;
  return to;
}

static uint32_t shuffled(MachineFunction *f, uint32_t a, unsigned lanes) {
  uint32_t to = vector(f, MX_SHUFFLE_32, a, MACHINE_NONE);
  f->code[f->count - 1].value = lanes;
  return to;
}

static uint32_t splat(const Jam *j, uint32_t r) {
  return vector(j->f, j->lanes == 2 ? MX_SET1_F64 : MX_SET1_F32, r, MACHINE_NONE);
}

/* A vector of the floats in the registers from FROM on. */
static uint32_t gather(const Jam *j, const uint32_t *from) {
  MachineFunction *f = j->f;
  if (j->lanes == 2) {
    return vector(f, MX_PAIR_F64, from[0], from[1]);
  }
  uint32_t half[2];
  for (int n = 0; n < 2; n++) {
    half[n] = vector(f, MX_LOW_64, splat(j, from[2 * n]), splat(j, from[2 * n + 1]));
    half[n] = shuffled(f, half[n], 0x88); /* lanes 0 and 2 */
  }
  return vector(f, MX_LOW_64, half[0], half[1]);
}

/* The lanes of FROM go to the registers from TO on. */
static void scatter(const Jam *j, uint32_t from, const uint32_t *to) {
  MachineFunction *f = j->f;
  for (uint32_t n = 0; n < j->lanes; n++) {
    uint32_t lane = !n              ? from
                    : j->lanes == 2 ? vector(f, MX_HIGH_64, from, from)
                                    : shuffled(f, from, n);
    machine_op(f, MO_VECTOR, MT_V128, to[n], lane, MACHINE_NONE)->kind =
        j->lanes == 2 ? MX_FIRST_F64 : MX_FIRST_F32;
  }
}

static uint32_t *vectors_of(Jam *j, uint32_t r) {
  return j->vectors[j->registers[r].row - 1];
}

static int is_packed(const Jam *j, uint32_t r) {
  return j->registers[r].row && j->registers[r].differs &&
         j->f->types[r] == lane_type(j);
}

/* Operand R of operation K of the inner loop, for vector number PART. */
static uint32_t packed_operand(Jam *j, uint32_t k, uint32_t r, uint32_t part) {
  if (is_packed(j, r)) {
    return vectors_of(j, r)[part];
  }
  const Register *known = j->registers + r;
  uint32_t name = name_of(j, r, 0);
  int is_written = known->parts & 1u << INSIDE && j->inner + j->in_inner[r] - 1 < k;
  for (uint32_t n = 0; n < j->splat_count; n++) {
    if (j->splats[n].name == name && j->splats[n].is_written == is_written) {
      return j->splats[n].vector;
    }
  }
  const MachineOp *op = known->parts == 1u << INSIDE ? op_at(j, known->now - 1) : NULL;
  uint32_t from = op && op->op == MO_CONST ? number(j->f, op->type, op->value) : name;
  uint32_t made = splat(j, from);
  j->splats[j->splat_count++] = (Splat){name, made, is_written};
  return made;
}

/* The same in front of the inner loop if all its turns share R. */
static void splat_in_front(Jam *j, uint32_t k, uint32_t r) {
  const Register *known = j->registers + r;
  if (is_packed(j, r)) {
    return;
  }
  if (!(known->parts & 1u << INSIDE) || known->lifted ||
      (known->parts == 1u << INSIDE && op_at(j, known->now - 1)->op == MO_CONST)) {
    packed_operand(j, k, r, 0);
  }
}

/* What R holds in all outer turns in front of the inner loop, if that is the same. */
static uint32_t same_in_front(const Jam *j, uint32_t r) {
  for (uint32_t k = 0; k < j->inner; k++) {
    const MachineOp *op = op_at(j, k);
    if (op->to == r) {
      return op->op == MO_CONST || (op->op == MO_COPY && !j->registers[op->a].differs)
                 ? name_of(j, r, 0)
                 : MACHINE_NONE;
    }
  }
  return MACHINE_NONE;
}

/* The vectors that the inner loop reads before it writes them, or never writes. */
static void write_vectors_in_front(Jam *j) {
  MachineFunction *f = j->f;
  uint32_t parts = copies_of(j);
  j->splat_count = 0;
  memset(j->vectors, 0xff, sizeof j->vectors);
  for (uint32_t k = 0; k < j->count; k++) {
    uint32_t r = op_at(j, k)->to;
    if (r == MACHINE_NONE || !is_packed(j, r) || vectors_of(j, r)[0] != MACHINE_NONE) {
      continue;
    }
    const Register *known = j->registers + r;
    int is_there = known->carried || known->lifted || !(known->parts & 1u << INSIDE);
    uint32_t same = known->lifted ? MACHINE_NONE : same_in_front(j, r);
    for (uint32_t part = 0; part < parts; part++) {
      uint32_t to = vectors_of(j, r)[part] = machine_register(f, MT_V128);
      if (is_there && known->parts != 1u << AFTER) {
        uint32_t from = same != MACHINE_NONE
                            ? splat(j, same)
                            : gather(j, j->names[known->row - 1] + part * j->lanes);
        machine_op(f, MO_COPY, MT_V128, to, from, MACHINE_NONE);
      }
    }
  }
  for (uint32_t k = 0; k < j->access_count; k++) {
    int is_first = j->rests[k] && place_number(j, j->accesses + k) == k;
    for (uint32_t part = 0; part < parts && is_first; part++) {
      uint32_t from = gather(j, j->resting[k] + part * j->lanes);
      j->resting_vectors[k][part] = machine_register(f, MT_V128);
      machine_op(f, MO_COPY, MT_V128, j->resting_vectors[k][part], from, MACHINE_NONE);
    }
  }
  for (uint32_t k = j->inner; k < j->end; k++) {
    const MachineOp *op = op_at(j, k);
    int is_float = j->differs[k] && op->type == lane_type(j) && op->op != MO_LOAD;
    if (is_float && op->op != MO_STORE) {
      splat_in_front(j, k, op->a);
    }
    if (is_float && op->op != MO_COPY) {
      splat_in_front(j, k, op->b);
    }
  }
}

/* Writes one turn of the new inner loop with vectors, without what counts it. */
static void write_packed(Jam *j) {
  MachineFunction *f = j->f;
  const MachineCounter *c = &j->inner_counter;
  int is_late = advances_late(j);
  for (uint32_t part = 0; part < copies_of(j); part++) {
    for (uint32_t k = j->inner; k + 1 < j->end; k++) {
      const MachineOp *op = op_at(j, k);
      if (k == c->written || k == c->test || (k == c->advance && is_late) ||
          j->lifted[k] || (part && !j->differs[k])) {
        continue;
      }
      int is_access = op->op == MO_LOAD || op->op == MO_STORE;
      const Access *a = is_access ? access_at(j, k) : NULL;
      if (!j->differs[k]) {
        if (is_access) {
          copy_access(j, a, 0);
        } else {
          copy_op(j, k, 0);
        }
        continue;
      }
      if (op->type != lane_type(j) ||
          (op->to != MACHINE_NONE && !is_packed(j, op->to))) {
        continue; /* Only the addresses needed it. */
      }
      if (is_access && !j->rests[a - j->accesses]) {
        MachineOp load = in_row(j, a, part * j->lanes);
        load.type = MT_V128;
        load.kind = ML_V128;
        load.aliases = 1;
        load.to = vectors_of(j, op->to)[part];
        *machine_op(f, MO_LOAD, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = load;
      } else if (is_access) {
        uint32_t rest = j->resting_vectors[place_number(j, a)][part];
        int is_load = op->op == MO_LOAD;
        machine_op(f, MO_COPY, MT_V128, is_load ? vectors_of(j, op->to)[part] : rest,
                   is_load ? rest : packed_operand(j, k, op->b, part), MACHINE_NONE);
      } else if (op->op == MO_COPY) {
        machine_op(f, MO_COPY, MT_V128, vectors_of(j, op->to)[part],
                   packed_operand(j, k, op->a, part), MACHINE_NONE);
      } else {
        uint32_t x = packed_operand(j, k, op->a, part),
                 y = packed_operand(j, k, op->b, part);
        machine_op(f, MO_VECTOR, MT_V128, vectors_of(j, op->to)[part], x, y)->kind =
            (unsigned char)packed_kind(op);
      }
    }
  }
}

static void scatter_read(void *data, uint32_t *reg) {
  Jam *j = data;
  uint32_t r = *reg;
  if (is_own_number(j, r)) {
    for (uint32_t turn = 0; turn < j->turns_at_once; turn++) {
      machine_op(j->f, MO_COPY, j->f->types[r], name_of(j, r, turn),
                 copy_in_front(j, turn, 0, j->inner + j->in_inner[r] - 1),
                 MACHINE_NONE);
    }
    return;
  }
  if (!is_packed(j, r) || !(j->registers[r].parts & 1u << INSIDE) ||
      vectors_of(j, r)[0] == MACHINE_NONE) {
    return;
  }
  for (uint32_t part = 0; part < copies_of(j); part++) {
    scatter(j, vectors_of(j, r)[part],
            j->names[j->registers[r].row - 1] + part * j->lanes);
  }
  vectors_of(j, r)[0] = MACHINE_NONE; /* Once is enough. */
}

/* Behind the inner loop each turn has its registers again. */
static void write_vectors_behind(Jam *j) {
  for (uint32_t k = 0; k < j->access_count; k++) {
    for (uint32_t part = 0; part < copies_of(j) && j->rests[k]; part++) {
      if (place_number(j, j->accesses + k) == k) {
        scatter(j, j->resting_vectors[k][part], j->resting[k] + part * j->lanes);
      }
    }
  }
  for (uint32_t k = j->end; k < j->count; k++) {
    MachineOp op = *op_at(j, k);
    machine_reads(j->f, &op, scatter_read, j);
  }
}

/* ---------- both loops ---------- */

/* The end of a turn of the new inner loop, without its branch. */
static void count_inner(Jam *j) {
  const MachineCounter *c = &j->inner_counter;
  move_rows(j);
  if (advances_late(j)) {
    copy_op(j, c->advance, 0);
  }
  copy_op(j, c->written, 0);
  copy_op(j, c->test, 0);
}

/* The turns of the inner loop: the first, the last, and whether they are worth it. */
static void find_inner_turns(Jam *j, uint32_t old) {
  MachineFunction *f = j->f;
  const MachineCounter *c = &j->inner_counter;
  unsigned type = f->types[c->turn];
  j->first = copy_in_front(j, FRONT, 0, j->first_at);
  j->bound = bring(j, c->bound);
  need(f, c->compare, type, j->first, j->bound, old);
  if (j->test_count) {
    need(f, MC_UGE, type, calculated(f, MO_SUB, type, j->bound, j->first),
         number(f, type, LEAST_TESTED), old);
  }
  if (j->lanes && !j->trips) {
    need(f, MC_UGE, type, calculated(f, MO_SUB, type, j->bound, j->first),
         number(f, type, LEAST_PACKED), old);
  }
  j->final = calculated(f, MO_SUB, type, j->bound, number(f, type, 1));
}

/* Writes the new loops. OLD is the label of the old one, LEAVE where it goes at last.
 */
static void write_loops(Jam *j, uint32_t old, uint32_t leave) {
  MachineFunction *f = j->f;
  const MachineCounter *c = &j->outer_counter;
  unsigned type = f->types[c->turn];
  uint32_t turns = j->turns_at_once, left = turns + (j->escapes != 0);
  memset(j->made, 0, sizeof j->made);
  name_registers(j);
  uint32_t bound = bring(j, c->bound);
  need(f, c->compare, type, c->turn, bound, old);
  need(f, MC_UGE, type, calculated(f, MO_SUB, type, bound, c->turn),
       number(f, type, left), old);
  if (j->skips != MACHINE_NONE) {
    uint32_t in = machine_label(f), flag = bring(j, j->skips);
    machine_op(f, MO_BRANCH, f->types[flag], MACHINE_NONE, flag, j->skips_if ? old : in)
        ->c = j->skips_if ? in : old;
    machine_place(f, in);
  }
  find_inner_turns(j, old);
  uint32_t limit = calculated(f, MO_SUB, type, bound, number(f, type, left - 1));
  uint32_t head = machine_label(f), inner = machine_label(f), after = machine_label(f);
  uint32_t end = machine_label(f);
  machine_place(f, head);
  for (uint32_t n = 0; n < turns; n++) {
    if (n) {
      machine_op(f, MO_ADD, type, name_of(j, c->turn, n), c->turn, number(f, type, n));
    } else {
      machine_op(f, MO_COPY, type, name_of(j, c->turn, n), c->turn, MACHINE_NONE);
    }
  }
  copy_ops(j, 0, j->inner, 0);
  test_wraps(j, old);
  test_ranges(j, old);
  copy_ops(j, 0, j->inner, 1);
  lift_loads(j);
  write_rests(j, 0);
  write_rows(j);
  if (j->lanes) {
    write_vectors_in_front(j);
  }
  machine_place(f, inner);
  if (j->lanes) {
    write_packed(j);
  } else {
    write_inner(j);
  }
  count_inner(j);
  uint32_t flag = name_of(j, op_at(j, j->end - 1)->a, 0);
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, inner)->c = after;
  machine_place(f, after);
  if (j->lanes) {
    write_vectors_behind(j);
  }
  write_rests(j, 1);
  for (uint32_t n = 0; n < turns; n++) {
    for (uint32_t k = j->end; k + 1 < j->count; k++) {
      if (k != c->written && k != c->test) {
        copy_op(j, k, n);
      }
    }
  }
  machine_op(f, MO_ADD, type, c->turn, c->turn, number(f, type, turns));
  flag = machine_register(f, MT_I32);
  machine_op(f, MO_COMPARE, type, flag, c->turn, limit)->kind =
      (unsigned char)c->compare;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, head)->c = end;
  machine_place(f, end);
  if (!j->escapes) {
    need(f, c->compare, type, c->turn, bound, leave);
  }
}

/* ---------- the function ---------- */

/* Where a jump to LABEL from outside of the loops there goes now. */
static uint32_t target(const Jam *j, uint32_t label) {
  uint32_t before = j->before[j->flow.label_block[label]];
  return before ? before - 1 : label;
}

static void send(const Jam *j, MachineOp *op) {
  if (op->op == MO_JUMP) {
    op->a = target(j, op->a);
  } else if (op->op == MO_BRANCH) {
    op->b = target(j, op->b);
    op->c = target(j, op->c);
  } else if (op->op == MO_SWITCH) {
    MachineSwitch *s = j->f->switches + op->b;
    for (uint32_t k = 0; k < s->count; k++) {
      j->f->cases[s->first + k].label = target(j, j->f->cases[s->first + k].label);
    }
    s->other = target(j, s->other);
  }
}

/* BODIES has the inner loop of each block that begins an outer one, plus one. */
static void rewrite(Jam *j, const uint32_t *bodies) {
  MachineFunction *f = j->f;
  size_t count = f->count, label_count = f->label_count;
  uint32_t *new_place = NEW(j->m, uint32_t, count + 1);
  for (uint32_t b = 0; b < j->flow.count; b++) {
    j->before[b] = bodies[b] ? machine_label(f) + 1 : 0;
  }
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t b = 0; b < j->flow.count; b++) {
    const MachineBlock *block = j->flow.blocks + b;
    if (bodies[b] && study(j, bodies[b] - 1)) {
      uint32_t old = machine_label(f);
      f->line = j->code[block->first].line;
      machine_place(f, j->before[b] - 1);
      uint32_t leave = target(j, branch_of(j, j->latch)->c), lanes = find_lanes(j);
      if (j->packed && settle(j, j->packed, lanes)) {
        uint32_t next = j->plain ? machine_label(f) : old;
        write_loops(j, next, leave);
        if (j->plain) {
          machine_place(f, next);
        }
      }
      if (j->plain && settle(j, j->plain, 0)) {
        write_loops(j, old, leave);
      }
      machine_place(f, old);
      forget(j);
    }
    for (uint32_t i = block->first; i < block->end; i++) {
      new_place[i] = (uint32_t)f->count;
      MachineOp op = j->code[i];
      /* What goes back to a loop stays. */
      if (op.op == MO_BRANCH && j->is_latch[b]) {
        op.c = target(j, op.c);
      } else {
        send(j, &op);
      }
      *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    }
  }
  new_place[count] = (uint32_t)f->count;
  for (size_t k = 0; k < label_count; k++) {
    if (f->labels[k] != MACHINE_NONE) {
      f->labels[k] = f->labels[k] <= count ? new_place[f->labels[k]] : MACHINE_NONE;
    }
  }
}

static void count_read(void *data, uint32_t *reg) {
  ((uint32_t *)data)[*reg]++;
}

/* Whether F jumps back twice, and nothing in it returns twice. */
static int has_loops(const MachineFunction *f) {
  uint32_t back = 0;
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      return 0;
    }
    back += op->op == MO_BRANCH && f->labels[op->b] <= i;
  }
  return back > 1;
}

static void look_at_registers(Jam *j) {
  MachineFunction *f = j->f;
  for (uint32_t i = 0; i < f->count; i++) {
    MachineOp *op = f->code + i;
    machine_reads(f, op, count_read, j->reads);
    if (op->to != MACHINE_NONE) {
      j->writes[op->to]++;
      j->last[op->to] = i;
    }
    if (op->op == MO_OVERFLOW) {
      j->writes[op->c] += 2;
    }
  }
}

/* Returns whether it changed F. */
int machine_jam(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  if (!has_loops(f)) {
    return 0;
  }
  MachineMemory mark = *m;
  size_t registers = f->register_count + (size_t)1;
  Jam *j = NEW(m, Jam, 1);
  j->m = m;
  j->u = u;
  j->f = f;
  j->code = f->code;
  machine_flow(m, f, &j->flow);
  j->writes = NEW(m, uint32_t, registers);
  j->last = NEW(m, uint32_t, registers);
  j->reads = NEW(m, uint32_t, registers);
  j->in_loops = NEW(m, uint32_t, registers);
  j->in_inner = NEW(m, uint32_t, registers);
  j->registers = NEW(m, Register, registers);
  j->before = NEW(m, uint32_t, j->flow.count + (size_t)1);
  j->is_latch = NEW(m, unsigned char, j->flow.count + (size_t)1);
  uint32_t *bodies = NEW(m, uint32_t, j->flow.count + (size_t)1);
  look_at_registers(j);
  j->turns = (MachineTurns){.f = f,
                            .code = j->code,
                            .ops = j->ops,
                            .inside = j->in_loops,
                            .writes = j->writes,
                            .last = j->last};
  j->inner_turns = j->turns;
  j->inner_turns.inside = j->in_inner;
  int any = 0;
  for (uint32_t b = 0; b < j->flow.count; b++) {
    if (study(j, b)) {
      bodies[j->head] = b + 1;
      j->is_latch[j->latch] = 1;
      any = 1;
      forget(j);
    }
  }
  if (any) {
    MachineOp *old = f->code;
    rewrite(j, bodies);
    free(old);
  }
  machine_back(m, mark);
  return any;
}
