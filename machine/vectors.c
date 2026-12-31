/* Makes loops over arrays do several turns at once, with vectors of 16 bytes:
 *
 *   for (int i = 0; i < n; i++) c[i] += factor * b[i];
 *
 * After machine_fold such a loop is one block, or one and a second one with the test.
 * In front of it goes a copy that works on vectors, as long as enough turns are left.
 * The old loop does the last ones, and all of them if they are few, or if two arrays
 * are so close to each other that a turn reads what one just before it wrote. */
#include "turns.h"

enum {
  VECTOR = 16,          /* bytes */
  PARTS = 2,            /* vectors in a turn of the new loop */
  MOST_OPERATIONS = 64, /* of a loop */
  MOST_ACCESSES = 12,   /* to memory in it */
  MOST_TESTS = 4,       /* of two addresses in front of it */
  MOST_TERMS = 4,       /* of an address */
  MOST_INDEXES = 8      /* i32 that must not wrap */
};

/* How a block is used when the function is rewritten. */
enum { ORDINARY, VECTOR_BODY, SCALAR_PAIR, SCALAR_FULL };

typedef struct {
  unsigned char role, turns;
} BlockPlan;

/* What an operation of the loop gives. */
typedef enum {
  LINEAR, /* an integer: terms from outside, STEP times the turn and a number */
  SAME,   /* something else that is the same in every turn */
  LANES   /* a value for each turn */
} Kind;

typedef struct {
  uint32_t reg;
  int64_t factor;
} Term;

typedef struct {
  Kind kind;
  int64_t step, number;
  Term terms[MOST_TERMS];
  uint32_t count;
} Value;

typedef struct {
  uint32_t at; /* the operation */
  Value address;
  uint32_t object; /* the symbol or stack object it is in plus one, or 0 */
  unsigned char is_symbol, is_store;
} Access;

typedef struct {
  MachineMemory *m;
  const MachineUnit *u;
  MachineFunction *f;
  MachineFlow flow;
  uint32_t *writes; /* how many operations write each register, */
  uint32_t *last;   /* and the last of them */
  MachineTurns turns;
  /* One loop: */
  uint32_t head,
      body; /* its blocks: that with the test, and the other one or the same */
  uint32_t ops[MOST_OPERATIONS], count; /* its operations, the test last */
  uint32_t turn;                        /* the register that counts the turns */
  uint32_t bound;                       /* and the one that it is compared with */
  unsigned compare;                     /* MC_LT or MC_ULT */
  unsigned lane;                        /* bytes of an element */
  int64_t least, most;                  /* what is added to an i32 that counts */
  /* Conversions of other i32 that go up by one, which end below their limit. They are
   * what they were in the first turn and the turns since then. */
  uint32_t indexes[MOST_INDEXES], index_count;
  uint32_t index_base[MOST_INDEXES]; /* the first one minus the number of its turn */
  const MachineOp *code;             /* the operations of the function before */
  uint32_t
      *inside; /* each register: the operation of the loop that writes it plus one */
  Value values[MOST_OPERATIONS];
  Access accesses[MOST_ACCESSES];
  uint32_t access_count;
  uint32_t tests[MOST_TESTS][2]; /* accesses that may be close to each other */
  uint32_t test_count;
  uint32_t *copy;  /* each register: its copy or vector in the new loop plus one */
  uint32_t *splat; /* and the vector full of its value plus one */
  uint32_t splats[2 * MOST_OPERATIONS], splat_count; /* registers that have one */
  BlockPlan *plan;                                   /* each block */
  uint32_t *before; /* each block: the label of the new loop in front of it plus one */
  uint32_t *
      written_at; /* each block: the head of a loop whose new one goes there plus one */
} Vectors;

/* ---------- what a loop calculates ---------- */

static const MachineOp *op_at(const Vectors *v, uint32_t k) {
  return v->code + v->ops[k];
}

static Value outside(uint32_t r, unsigned type) {
  return type < MT_F32 ? (Value){.kind = LINEAR, .terms = {{r, 1}}, .count = 1}
                       : (Value){.kind = SAME};
}

/* What R holds for operation K. Returns 0 if that is not known. */
static int value_of(const Vectors *v, uint32_t r, uint32_t k, Value *value) {
  if (r == v->turn) {
    *value = (Value){.kind = LINEAR, .step = 1};
    return 1;
  }
  uint32_t inside = v->inside[r];
  if (!inside) {
    *value = outside(r, v->f->types[r]);
    return 1;
  }
  *value = v->values[inside - 1];
  /* Else it comes from the turn before, or tells whether there is another one. */
  return inside - 1 < k && op_at(v, inside - 1)->op != MO_COMPARE;
}

/* A = A + B * FACTOR */
static int add(Value *a, const Value *b, int64_t factor) {
  a->step += b->step * factor;
  a->number += b->number * factor;
  for (uint32_t k = 0; k < b->count; k++) {
    uint32_t n = 0;
    while (n < a->count && a->terms[n].reg != b->terms[k].reg) {
      n++;
    }
    if (n == MOST_TERMS) {
      return 0;
    }
    a->terms[n].factor =
        (n < a->count ? a->terms[n].factor : 0) + b->terms[k].factor * factor;
    a->terms[n].reg = b->terms[k].reg;
    a->count += n == a->count;
  }
  return 1;
}

static int is_plain_number(const Value *x) {
  return x->kind == LINEAR && !x->step && !x->count;
}

static int is_same(const Value *x) {
  return x->kind == SAME || (x->kind == LINEAR && !x->step);
}

/* Integers whose turns differ by a constant. */
static int follow_integer(Vectors *v, const MachineOp *op, uint32_t k, Value *made) {
  Value a, b;

  enum { LARGE = 1 << 20 };

  if (!value_of(v, op->a, k, &a) || a.kind != LINEAR) {
    return 0;
  }
  if (op->op == MO_CONVERT) {
    if (!a.step) {
      *made = outside(op->to, MT_I64);
      return 1;
    }
    if (a.step != 1 || (op->kind != MV_SIGN && op->kind != MV_ZERO)) {
      return 0;
    }
    /* The numbers of the turns are below the bound, but not what else is added. */
    if (op->kind != (v->compare == MC_LT ? MV_SIGN : MV_ZERO) || a.count ||
        a.number > LARGE || a.number < -LARGE || v->f->types[v->turn] != MT_I32) {
      if (v->index_count == MOST_INDEXES) {
        return 0;
      }
      v->indexes[v->index_count++] = k;
      *made = outside(op->to, MT_I64);
      made->step = 1;
      return 1;
    }
    v->least = a.number < v->least ? a.number : v->least;
    v->most = a.number > v->most ? a.number : v->most;
    *made = a;
    return 1;
  }
  if (!value_of(v, op->b, k, &b) || b.kind != LINEAR) {
    return 0;
  }
  *made = a;
  switch (op->op) {
  case MO_ADD:
    return add(made, &b, 1);
  case MO_SUB:
    return add(made, &b, -1);
  case MO_SHL:
  case MO_MUL:
    if (!is_plain_number(&b) || b.number < 0 || b.number > LARGE ||
        (op->op == MO_SHL && b.number > 20)) {
      return 0;
    }
    *made = (Value){.kind = LINEAR};
    return add(made, &a, op->op == MO_SHL ? INT64_C(1) << b.number : b.number);
  default:
    return 0;
  }
}

static unsigned size_of(unsigned type) {
  return type == MT_I32 || type == MT_F32 ? 4 : 8;
}

/* The operation on vectors that does OP in each lane, or MX_KINDS. */
static unsigned vector_kind(const MachineOp *op) {
  static const unsigned char floats[2][4] = {
      {MX_ADD_F32, MX_SUB_F32, MX_MUL_F32, MX_DIV_F32},
      {MX_ADD_F64, MX_SUB_F64, MX_MUL_F64, MX_DIV_F64}};
  if (op->type == MT_F32 || op->type == MT_F64) {
    return op->op >= MO_ADD && op->op <= MO_DIV
               ? floats[op->type == MT_F64][op->op - MO_ADD]
               : MX_KINDS;
  }
  int is_wide = op->type == MT_I64;
  switch (op->op) {
  case MO_ADD:
    return is_wide ? MX_ADD_64 : MX_ADD_32;
  case MO_SUB:
    return is_wide ? MX_SUB_64 : MX_SUB_32;
  case MO_AND:
    return MX_AND;
  case MO_OR:
    return MX_OR;
  case MO_XOR:
    return MX_XOR;
  default:
    return MX_KINDS;
  }
}

/* Notes what OP does to memory. All elements have one size and follow each other. */
static int follow_access(Vectors *v, const MachineOp *op, uint32_t k) {
  unsigned type = op->op == MO_STORE ? op->type : v->f->types[op->to];
  unsigned size = size_of(type);
  if (op->is_volatile || type == MT_V128 || v->access_count == MOST_ACCESSES ||
      (v->lane && v->lane != size) ||
      (op->op == MO_LOAD ? op->kind < ML_I32 : op->kind < MS_I32)) {
    return 0;
  }
  Access *access = v->accesses + v->access_count++;
  *access = (Access){.at = k, .is_store = op->op == MO_STORE};
  if (!value_of(v, op->a, k, &access->address) || access->address.kind != LINEAR ||
      access->address.step != size) {
    return 0;
  }
  v->lane = size;
  access->address.number += op->value;
  for (uint32_t n = 0; n < access->address.count; n++) {
    unsigned char is_symbol = 0;
    uint32_t object = machine_base(&v->turns, access->address.terms[n].reg, &is_symbol);
    if (object && (access->object || access->address.terms[n].factor != 1)) {
      access->object = 0;
      break;
    }
    if (object) {
      access->object = object;
      access->is_symbol = is_symbol;
    }
  }
  return 1;
}

/* Follows operation K of the loop. Returns 0 if vectors cannot do it. */
static int follow(Vectors *v, uint32_t k) {
  const MachineOp *op = op_at(v, k);
  Value *made = v->values + k, a, b;
  *made = (Value){.kind = SAME};
  switch (op->op) {
  case MO_CONST:
    if (op->type < MT_F32) {
      *made = (Value){.kind = LINEAR, .number = machine_number(op)};
    }
    return 1;
  case MO_SYMBOL:
  case MO_STACK:
    *made = outside(op->to, MT_I64);
    return 1;
  case MO_COPY:
    return value_of(v, op->a, k, made);
  case MO_LOAD:
    made->kind = LANES;
    return follow_access(v, op, k);
  case MO_STORE:
    return follow_access(v, op, k) && value_of(v, op->b, k, &a) &&
           (a.kind == LANES || is_same(&a));
  case MO_CONVERT:
    return op->type == MT_I32 && op->result == MT_I64 && follow_integer(v, op, k, made);
  case MO_DIV:
    if (op->type < MT_F32) {
      return 0;
    }
    break;
  case MO_ADD:
  case MO_SUB:
  case MO_MUL:
  case MO_AND:
  case MO_OR:
  case MO_XOR:
  case MO_SHL:
    break;
  default:
    return 0;
  }
  if (!value_of(v, op->a, k, &a) || !value_of(v, op->b, k, &b)) {
    return 0;
  }
  if (a.kind != LANES && b.kind != LANES) {
    if (op->type < MT_F32 && follow_integer(v, op, k, made)) {
      return 1;
    }
    *made = outside(op->to, op->type);
    return is_same(&a) && is_same(&b);
  }
  made->kind = LANES;
  return (a.kind == LANES || is_same(&a)) && (b.kind == LANES || is_same(&b)) &&
         size_of(op->type) == v->lane && vector_kind(op) != MX_KINDS;
}

/* ---------- which loops ---------- */

static int goes_to(const Vectors *v, uint32_t label) {
  return v->flow.label_block[label] == v->body;
}

/* Finds the register that counts the turns by one, and its bound. */
static int find_turn(Vectors *v, MachineCounter *counter) {
  v->turns.count = v->count;
  if (!goes_to(v, op_at(v, v->count - 1)->b) || !machine_counter(&v->turns, counter)) {
    return 0;
  }
  v->turn = counter->turn;
  v->bound = counter->bound;
  v->compare = counter->compare;
  return 1;
}

static int is_defined(const Vectors *v, const Access *a) {
  return !a->is_symbol || v->u->symbols[a->object - 1].place != MD_UNDEFINED;
}

static int same_terms(const Value *a, const Value *b) {
  Value rest = *a;
  if (a->step != b->step || !add(&rest, b, -1)) {
    return 0;
  }
  for (uint32_t k = 0; k < rest.count; k++) {
    if (rest.terms[k].factor) {
      return 0;
    }
  }
  return 1;
}

/* Whether the turns of a vector can read and write in the order of the operations. What
 * is only known when the program runs goes to v->tests. */
static int check_accesses(Vectors *v) {
  int stores = 0;
  for (uint32_t s = 0; s < v->access_count; s++) {
    const Access *store = v->accesses + s;
    stores += store->is_store;
    for (uint32_t k = 0; store->is_store && k < v->access_count; k++) {
      const Access *other = v->accesses + k;
      if (k == s || (other->is_store && k < s)) {
        continue;
      }
      if (same_terms(&store->address, &other->address)) {
        int64_t distance = store->address.number - other->address.number;
        if (distance && distance > -VECTOR && distance < VECTOR) {
          return 0;
        }
        continue;
      }
      if (are_apart(op_at(v, store->at), op_at(v, other->at))) {
        continue;
      }
      if (store->object && other->object &&
          (store->is_symbol != other->is_symbol ||
           (store->object != other->object &&
            (is_defined(v, store) || is_defined(v, other))))) {
        continue;
      }
      if (v->test_count == MOST_TESTS) {
        return 0;
      }
      v->tests[v->test_count][0] = s;
      v->tests[v->test_count++][1] = k;
    }
  }
  return stores;
}

/* Finds the operations of the loop whose test is at the end of block HEAD. */
static int find_operations(Vectors *v, uint32_t head) {
  const MachineBlock *h = v->flow.blocks + head;
  if (!h->order || h->end == h->first) {
    return 0;
  }
  const MachineOp *end = v->code + h->end - 1;
  if (end->op != MO_BRANCH) {
    return 0;
  }
  uint32_t body = v->flow.label_block[end->b], other = v->flow.label_block[end->c];
  const MachineBlock *b = v->flow.blocks + body;
  if (body == other || other == head) {
    return 0;
  }
  uint32_t first = b->first, last = b->end;
  v->head = head;
  v->body = body;
  v->count = 0;
  if (body != head) {
    if (b->before_count != 1 || b->next_count != 1 || v->flow.edges[b->next] != head ||
        last == first) {
      return 0;
    }
    last -= v->code[last - 1].op == MO_JUMP;
  }
  if (last - first + (body == head ? 0 : h->end - h->first) > MOST_OPERATIONS) {
    return 0;
  }
  while (first < last) {
    v->ops[v->count++] = first++;
  }
  for (first = h->first; body != head && first < h->end; first++) {
    v->ops[v->count++] = first;
  }
  return 1;
}

/* A few fixed turns can run without testing the counter. Bound the extra code
 * as well as the number of turns. Longer integer loops may save half the tests. */
static void plan_scalar_turns(Vectors *v, const MachineCounter *c) {
  enum { MOST_SCALAR_OPS = 40, MOST_ADDED = 112, MOST_TURNS = 8, LEAST_PAIRED = 16 };

  if (v->head != v->body || v->count > MOST_SCALAR_OPS) {
    return;
  }
  int loads = 0, stores = 0, floats = 0;
  for (uint32_t k = 0; k + 1 < v->count; k++) {
    const MachineOp *op = op_at(v, k);
    if (op->op > MO_STORE || op->is_volatile) {
      return;
    }
    floats |= op->type >= MT_F32;
    loads += op->op == MO_LOAD;
    stores += op->op == MO_STORE;
  }
  if (!loads || !stores) {
    return;
  }
  uint32_t turns = machine_trip_count(&v->turns, c, &v->flow, v->head);
  if (turns >= 2 && turns <= MOST_TURNS && (turns - 1) * v->count <= MOST_ADDED) {
    v->plan[v->head] = (BlockPlan){SCALAR_FULL, (unsigned char)turns};
  } else if (!floats && turns >= LEAST_PAIRED && !(turns & 1)) {
    v->plan[v->head] = (BlockPlan){SCALAR_PAIR, 2};
  }
}

static int study(Vectors *v, uint32_t head) {
  if (!find_operations(v, head)) {
    return 0;
  }
  int fine = 1;
  uint32_t count = v->count;
  const MachineOp *end = op_at(v, count - 1);
  for (uint32_t k = 0; k < count; k++) {
    const MachineOp *op = op_at(v, k);
    if (op->op == MO_OVERFLOW) {
      fine = 0;
    } else if (op->to != MACHINE_NONE) {
      fine &= !v->inside[op->to];
      v->inside[op->to] = k + 1;
    }
  }
  v->lane = v->access_count = v->test_count = v->index_count = 0;
  v->least = v->most = 0;
  MachineCounter counter;
  int counted = fine && find_turn(v, &counter);
  fine = counted;
  for (uint32_t k = 0; fine && k + 1 < count; k++) {
    const MachineOp *op = op_at(v, k);
    fine = op->op == MO_COMPARE ? op->to == end->a : follow(v, k);
  }
  /* The bound is the same in every turn. */
  Value bound;
  fine = fine && value_of(v, v->bound, count, &bound) && is_same(&bound) &&
         check_accesses(v);
  if (!fine) {
    if (counted) {
      plan_scalar_turns(v, &counter);
    }
    for (uint32_t k = 0; k < count; k++) {
      const MachineOp *op = op_at(v, k);
      if (op->to != MACHINE_NONE) {
        v->inside[op->to] = 0;
      }
    }
  }
  return fine;
}

/* ---------- the new loop ---------- */

static uint32_t copy_of(const Vectors *v, uint32_t r) {
  return r != MACHINE_NONE && v->copy[r] ? v->copy[r] - 1 : r;
}

/* Copies operation K, which calculates with integers or the same in each turn. WIDE is
 * the turn as an i64, which also stands for the turn plus a number that was an i32. */
static void copy_scalar(Vectors *v, uint32_t k, uint32_t wide) {
  MachineOp op = *op_at(v, k);
  if (v->values[k].kind == LINEAR && v->values[k].step) {
    if (op.op == MO_CONVERT) {
      uint32_t n = 0;
      while (n < v->index_count && v->indexes[n] != k) {
        n++;
      }
      uint32_t more = n < v->index_count ? v->index_base[n]
                                         : number(v->f, MT_I64, v->values[k].number);
      v->copy[op.to] = calculated(v->f, MO_ADD, MT_I64, wide, more) + 1;
      return;
    }
    if (op.type == MT_I32) {
      return; /* Only the operation above needs it. */
    }
  }
  uint32_t to = machine_register(v->f, v->f->types[op.to]);
  uint32_t a = op.a, b = op.b;
  if (op.op != MO_CONST && op.op != MO_SYMBOL && op.op != MO_STACK) {
    a = copy_of(v, op.a);
    b = op.op == MO_COPY || op.op == MO_CONVERT ? op.b : copy_of(v, op.b);
  }
  MachineOp *made = machine_op(v->f, op.op, op.type, to, a, b);
  made->result = op.result;
  made->kind = op.kind;
  made->value = op.value;
  v->copy[op.to] = to + 1;
}

static int has_step(const Vectors *v, uint32_t k) {
  return v->values[k].kind == LINEAR && v->values[k].step != 0;
}

/* Copies what changes from turn to turn, or what does not. */
static void copy_all(Vectors *v, int steps, uint32_t wide) {
  for (uint32_t k = 0; k + 1 < v->count; k++) {
    const MachineOp *op = op_at(v, k);
    if (op->to != MACHINE_NONE && op->to != v->turn && op->op != MO_COMPARE &&
        v->values[k].kind != LANES && has_step(v, k) == steps) {
      copy_scalar(v, k, wide);
    }
  }
}

/* A vector with the value of R in each lane, made in front of the loop. */
static void make_splat(Vectors *v, uint32_t r) {
  if (v->splat[r]) {
    return;
  }
  unsigned type = v->f->types[r];
  uint32_t to = calculated(v->f, MO_VECTOR, MT_V128, copy_of(v, r), MACHINE_NONE);
  v->f->code[v->f->count - 1].kind = type == MT_F64   ? MX_SET1_F64
                                     : type == MT_F32 ? MX_SET1_F32
                                     : type == MT_I64 ? MX_SET1_64
                                                      : MX_SET1_32;
  v->splat[r] = to + 1;
  v->splats[v->splat_count++] = r;
}

/* Whether R is a float from outside of the loop that is only in a register. */
static int is_float_outside(const Vectors *v, uint32_t r) {
  return v->f->types[r] >= MT_F32 && !v->inside[r] &&
         !(v->writes[r] == 1 && v->code[v->last[r]].op == MO_CONST);
}

/* The turns that are left need the floats that the new loop has in vectors. If they are
 * many, both do not fit in the registers, so the floats then come from the vectors. */
static void end_splats(Vectors *v) {
  enum { MANY = 5 };

  uint32_t floats = 0;
  for (uint32_t k = 0; k < v->splat_count; k++) {
    floats += is_float_outside(v, v->splats[k]);
  }
  for (uint32_t k = 0; k < v->splat_count && floats >= MANY; k++) {
    uint32_t r = v->splats[k];
    if (is_float_outside(v, r)) {
      machine_op(v->f, MO_VECTOR, MT_V128, r, v->splat[r] - 1, MACHINE_NONE)->kind =
          v->f->types[r] == MT_F64 ? MX_FIRST_F64 : MX_FIRST_F32;
    }
  }
}

static int is_lanes(const Vectors *v, uint32_t r) {
  return v->inside[r] && r != v->turn && v->values[v->inside[r] - 1].kind == LANES;
}

static int commutes(const MachineOp *op) {
  return op->op == MO_ADD || op->op == MO_MUL || op->op == MO_AND || op->op == MO_OR ||
         op->op == MO_XOR;
}

static uint32_t vector_of(const Vectors *v, uint32_t r) {
  return is_lanes(v, r) ? v->copy[r] - 1 : v->splat[r] - 1;
}

/* Writes what vector number PART of a turn of the new loop does. */
static void write_vectors(Vectors *v, uint32_t turn, unsigned part) {
  MachineFunction *f = v->f;
  for (uint32_t k = 0; k + 1 < v->count; k++) {
    MachineOp op = *op_at(v, k);
    if (op.op == MO_COMPARE || op.to == v->turn) {
      continue;
    }
    if (op.op == MO_STORE) {
      MachineOp *made = machine_op(f, MO_STORE, MT_V128, MACHINE_NONE, copy_of(v, op.a),
                                   vector_of(v, op.b));
      made->kind = MS_V128;
      made->value = op.value + VECTOR * part;
      made->aliases = 1;
      continue;
    }
    if (v->values[k].kind != LANES) {
      if (has_step(v, k) && !part) {
        copy_scalar(v, k, turn);
      }
      continue;
    }
    if (op.op == MO_COPY) {
      v->copy[op.to] = v->copy[op.a];
      continue;
    }
    uint32_t to = machine_register(f, MT_V128);
    if (op.op == MO_LOAD) {
      MachineOp *made =
          machine_op(f, MO_LOAD, MT_V128, to, copy_of(v, op.a), MACHINE_NONE);
      made->kind = ML_V128;
      made->value = op.value + VECTOR * part;
      made->aliases = 1;
    } else {
      /* The result can take the place of a vector that nothing else needs. */
      int swaps = commutes(&op) && !is_lanes(v, op.a);
      uint32_t a = vector_of(v, op.a), b = vector_of(v, op.b);
      machine_op(f, MO_VECTOR, MT_V128, to, swaps ? b : a, swaps ? a : b)->kind =
          (unsigned char)vector_kind(&op);
    }
    v->copy[op.to] = to + 1;
  }
}

/* What the i32 in R is in the first turn. */
static uint32_t first_value(const Vectors *v, uint32_t r) {
  uint32_t inside = r == v->turn ? 0 : v->inside[r];
  if (!inside || !has_step(v, inside - 1)) {
    return copy_of(v, r);
  }
  MachineOp op = *op_at(v, inside - 1);
  uint32_t a = first_value(v, op.a);
  return op.op == MO_COPY ? a
                          : calculated(v->f, op.op, MT_I32, a, first_value(v, op.b));
}

/* The loop is only for indexes that do not wrap: FIRST is its first turn and BOUND
 * comes after its last one. */
static void write_indexes(Vectors *v, uint32_t first, uint32_t bound, uint32_t label) {
  MachineFunction *f = v->f;
  uint32_t turns = v->index_count ? calculated(f, MO_SUB, MT_I64, bound, first) : 0;
  for (uint32_t n = 0; n < v->index_count; n++) {
    const MachineOp *op = op_at(v, v->indexes[n]);
    uint32_t index = converted(f, op->kind, MT_I64, first_value(v, op->a));
    int64_t limit = (op->kind == MV_SIGN ? INT32_MAX : UINT32_MAX) + INT64_C(1);
    need(f, MC_ULE, MT_I64, turns,
         calculated(f, MO_SUB, MT_I64, number(f, MT_I64, limit), index), label);
    v->index_base[n] = calculated(f, MO_SUB, MT_I64, index, first);
  }
}

/* Writes the tests and the loop on vectors. LABEL is that of the old loop. */
static void write_loop(Vectors *v, uint32_t label) {
  MachineFunction *f = v->f;
  uint32_t count = v->count, bound;
  v->splat_count = 0;
  unsigned type = f->types[v->turn], lanes = PARTS * VECTOR / v->lane;
  copy_all(v, 0, MACHINE_NONE);
  bound = copy_of(v, v->bound);
  need(f, v->compare, type, v->turn, bound, label);
  need(f, MC_UGT, type, calculated(f, MO_SUB, type, bound, v->turn),
       number(f, type, lanes + VECTOR / v->lane), label);
  if (v->most) {
    int64_t end = v->compare == MC_LT ? INT32_MAX : UINT32_MAX;
    need(f, v->compare == MC_LT ? MC_LE : MC_ULE, type, bound,
         number(f, type, (int32_t)(end - v->most)), label);
  }
  if (v->least) {
    int64_t start = v->compare == MC_LT ? INT32_MIN : 0;
    need(f, v->compare == MC_LT ? MC_GE : MC_UGE, type, v->turn,
         number(f, type, (int32_t)(start - v->least)), label);
  }
  uint32_t limit = calculated(f, MO_SUB, type, bound, number(f, type, lanes));
  uint32_t turn = v->turn;
  if (type == MT_I32) {
    unsigned extends = v->compare == MC_LT ? MV_SIGN : MV_ZERO;
    limit = converted(f, extends, MT_I64, limit);
    turn = converted(f, extends, MT_I64, turn);
    bound = v->index_count ? converted(f, extends, MT_I64, bound) : bound;
  }
  write_indexes(v, turn, bound, label);
  copy_all(v, 1, turn); /* the addresses of the first turn */
  for (uint32_t k = 0; k < v->test_count; k++) {
    const MachineOp *a = op_at(v, v->accesses[v->tests[k][0]].at);
    const MachineOp *b = op_at(v, v->accesses[v->tests[k][1]].at);
    uint32_t distance =
        calculated(f, MO_SUB, MT_I64, copy_of(v, a->a), copy_of(v, b->a));
    distance = calculated(f, MO_ADD, MT_I64, distance,
                          number(f, MT_I64, a->value - b->value + VECTOR - 1));
    need(f, MC_UGE, MT_I64, distance, number(f, MT_I64, 2 * VECTOR - 1), label);
  }
  for (uint32_t k = 0; k + 1 < count; k++) {
    const MachineOp *op = op_at(v, k);
    if (op->op == MO_STORE) {
      if (!is_lanes(v, op->b)) {
        make_splat(v, op->b);
      }
    } else if (op->to != MACHINE_NONE && op->op != MO_LOAD && op->op != MO_COPY &&
               op->op != MO_COMPARE && v->values[k].kind == LANES) {
      if (!is_lanes(v, op->a)) {
        make_splat(v, op->a);
      }
      if (!is_lanes(v, op->b)) {
        make_splat(v, op->b);
      }
    }
  }
  uint32_t head = machine_label(f);
  machine_place(f, head);
  for (unsigned part = 0; part < PARTS; part++) {
    write_vectors(v, turn, part);
  }
  machine_op(f, MO_ADD, MT_I64, turn, turn, number(f, MT_I64, lanes));
  uint32_t flag = machine_register(f, MT_I32), end = machine_label(f);
  machine_op(f, MO_COMPARE, MT_I64, flag, turn, limit)->kind =
      (unsigned char)v->compare;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, head)->c = end;
  machine_place(f, end);
  end_splats(v);
  if (turn != v->turn) {
    machine_op(f, MO_COPY, MT_I32, v->turn, converted(f, MV_WRAP, MT_I32, turn),
               MACHINE_NONE);
  }
}

/* Forgets the loop. */
static void forget(Vectors *v) {
  for (uint32_t k = 0; k < v->count; k++) {
    MachineOp op = *op_at(v, k);
    uint32_t used[4] = {op.to, op.a, op.b, op.c};
    if (op.op == MO_BRANCH || op.op == MO_SYMBOL || op.op == MO_STACK) {
      used[1] = used[2] = used[3] = MACHINE_NONE;
    }
    for (int n = 0; n < 4; n++) {
      if (used[n] != MACHINE_NONE) {
        v->inside[used[n]] = v->copy[used[n]] = v->splat[used[n]] = 0;
      }
    }
  }
}

/* Where a jump to LABEL from outside of the loop there goes now. */
static uint32_t target(const Vectors *v, uint32_t label) {
  uint32_t before = v->before[v->flow.label_block[label]];
  return before ? before - 1 : label;
}

static void send(const Vectors *v, MachineOp *op) {
  if (op->op == MO_JUMP) {
    op->a = target(v, op->a);
  } else if (op->op == MO_BRANCH) {
    op->b = target(v, op->b);
    op->c = target(v, op->c);
  } else if (op->op == MO_SWITCH) {
    MachineSwitch *s = v->f->switches + op->b;
    for (uint32_t k = 0; k < s->count; k++) {
      v->f->cases[s->first + k].label = target(v, v->f->cases[s->first + k].label);
    }
    s->other = target(v, s->other);
  }
}

static void use_copy(void *data, uint32_t *reg) {
  *reg = copy_of(data, *reg);
}

/* Preserve the order of all loads and stores. Give intermediate turns private
 * registers, so adjacent floats can still be paired. The last turn writes the
 * original registers, including any results read after the loop. */
static void write_scalar_turns(Vectors *v, uint32_t b) {
  MachineFunction *f = v->f;
  const MachineBlock *block = v->flow.blocks + b;
  for (unsigned left = v->plan[b].turns; left; left--) {
    for (uint32_t i = block->first; i + 1 < block->end; i++) {
      MachineOp op = v->code[i];
      machine_reads(f, &op, use_copy, v);
      if (op.to != MACHINE_NONE) {
        uint32_t reg = op.to;
        if (left > 1) {
          op.to = machine_register(f, f->types[reg]);
        }
        v->copy[reg] = left > 1 ? op.to + 1 : 0;
      }
      *machine_op(f, op.op, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = op;
    }
  }
  MachineOp end = v->code[block->end - 1];
  if (v->plan[b].role == SCALAR_FULL) {
    f->line = end.line;
    machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, target(v, end.c), MACHINE_NONE);
  } else {
    end.c = target(v, end.c);
    *machine_op(f, MO_BRANCH, 0, MACHINE_NONE, MACHINE_NONE, MACHINE_NONE) = end;
  }
}

static void rewrite(Vectors *v) {
  MachineFunction *f = v->f;
  size_t count = f->count, label_count = f->label_count;
  uint32_t *new_place = NEW(v->m, uint32_t, count + 1);
  uint32_t *of_head = NEW(v->m, uint32_t, v->flow.count + (size_t)1);
  for (uint32_t b = 0; b < v->flow.count; b++) {
    v->before[b] = v->before[b] ? machine_label(f) + 1 : 0;
  }
  f->code = NULL;
  f->count = f->capacity = 0;
  for (uint32_t b = 0; b < v->flow.count; b++) {
    const MachineBlock *block = v->flow.blocks + b;
    uint32_t head = v->written_at[b];
    if (head-- && study(v, head)) {
      f->line = v->code[block->first].line;
      machine_place(f, v->before[head] - 1);
      of_head[head] = machine_label(f) + 1;
      write_loop(v, of_head[head] - 1);
      if (head != b) {
        machine_op(f, MO_JUMP, MT_VOID, MACHINE_NONE, of_head[head] - 1, MACHINE_NONE);
      }
      forget(v);
    }
    if (of_head[b]) {
      machine_place(f, of_head[b] - 1);
    }
    if (v->plan[b].turns) {
      new_place[block->first] = (uint32_t)f->count;
      write_scalar_turns(v, b);
      continue;
    }
    for (uint32_t i = block->first; i < block->end; i++) {
      new_place[i] = (uint32_t)f->count;
      MachineOp op = v->code[i];
      /* What goes to a loop from inside of it stays. */
      if (op.op == MO_BRANCH && v->before[b]) {
        op.c = target(v, op.c);
      } else if (op.op != MO_JUMP || v->plan[b].role != VECTOR_BODY) {
        send(v, &op);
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

/* Returns whether it changed F. */
int machine_vectors(MachineMemory *m, const MachineUnit *u, MachineFunction *f) {
  MachineMemory mark = *m;
  Vectors *v = NEW(m, Vectors, 1);
  int any = 0;
  v->m = m;
  v->u = u;
  v->f = f;
  v->code = f->code;
  machine_flow(m, f, &v->flow);
  size_t registers = f->register_count + (size_t)1;
  v->writes = NEW(m, uint32_t, registers);
  v->last = NEW(m, uint32_t, registers);
  v->inside = NEW(m, uint32_t, registers);
  v->copy = NEW(m, uint32_t, registers);
  v->splat = NEW(m, uint32_t, registers);
  v->before = NEW(m, uint32_t, v->flow.count + (size_t)1);
  v->written_at = NEW(m, uint32_t, v->flow.count + (size_t)1);
  v->plan = NEW(m, BlockPlan, v->flow.count + (size_t)1);
  v->turns = (MachineTurns){.f = f,
                            .code = v->code,
                            .ops = v->ops,
                            .inside = v->inside,
                            .writes = v->writes,
                            .last = v->last};
  for (uint32_t i = 0; i < f->count; i++) {
    const MachineOp *op = f->code + i;
    if ((op->op == MO_CALL || op->op == MO_CALL_VALUE) && f->calls[op->b].twice) {
      machine_back(m, mark);
      return 0;
    }
    if (op->to != MACHINE_NONE) {
      v->writes[op->to]++;
      v->last[op->to] = i;
    }
    if (op->op == MO_OVERFLOW) {
      v->writes[op->c] += 2;
    }
  }
  for (uint32_t b = 0; b < v->flow.count; b++) {
    if (study(v, b)) {
      v->before[b] = any = 1;
      v->plan[v->body].role = VECTOR_BODY;
      v->written_at[v->body < b ? v->body : b] = b + 1;
      forget(v);
    } else if (v->plan[b].turns) {
      any = 1;
    }
  }
  if (any) {
    MachineOp *old = f->code;
    rewrite(v);
    free(old);
  }
  machine_back(m, mark);
  return any;
}
