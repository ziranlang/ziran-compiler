#ifndef ZIRAN_MACHINE_TURNS_H
#define ZIRAN_MACHINE_TURNS_H
#include "facts.h"

/* What vectors.c, jam.c, rows.c, lanes.c and rings.c share: they put a loop in front of
 * another one that does several of its turns at once. */

/* The operations of a loop in the order in which a turn does them, its test last. */
typedef struct {
  MachineFunction *f;
  const MachineOp *code; /* of the function, before anything changed */
  const uint32_t *ops;
  uint32_t count;
  const uint32_t *inside; /* each register: the last of OPS that writes it plus one */
  const uint32_t *writes; /* how many operations of the function write it, */
  const uint32_t *last;   /* and the last of them */
} MachineTurns;

/* How a loop counts its turns by one: turn = turn + 1, or next = turn + 1 and then
 * turn = next. ADVANCE, WRITTEN and TEST are places in OPS. */
typedef struct {
  uint32_t turn, next, bound; /* registers */
  uint32_t advance;           /* adds one */
  uint32_t written;           /* writes TURN */
  uint32_t test;              /* compares it with BOUND */
  unsigned compare;           /* MC_LT or MC_ULT */
} MachineCounter;

/* Finds the counter of a loop that goes on while it is less than its bound. Nothing but
 * the test reads TURN after its new number is there. Returns 0 if there is none. */
int machine_counter(const MachineTurns *, MachineCounter *);

/* Number of turns of a single-block loop with constant limits, or zero if unknown. */
uint32_t machine_trip_count(const MachineTurns *, const MachineCounter *,
                            const MachineFlow *, uint32_t head);

/* The symbol or stack object that register R is an address in, plus one, or 0. */
uint32_t machine_base(const MachineTurns *, uint32_t r, unsigned char *is_symbol);

/* ---------- loops in loops ---------- */

/* A loop around another one that is only block BODY, with no other blocks than one in
 * front of that, or two, and one behind it. */
typedef struct {
  uint32_t head, enter, body, latch; /* ENTER is HEAD or between it and BODY. */
  /* BODY does not run at all if this register, unless it is MACHINE_NONE, is not 0
   * with SKIPS_IF, or is 0 without. */
  uint32_t skips;
  int skips_if;
} MachineNest;

/* The branch at the end of a block of CODE, or NULL. */
static inline const MachineOp *branch_of(const MachineOp *code, const MachineFlow *flow,
                                         uint32_t block) {
  const MachineBlock *b = flow->blocks + block;
  const MachineOp *end = code + b->end - 1;
  return b->end > b->first && end->op == MO_BRANCH ? end : NULL;
}

/* Finds the loop around the one that is only block BODY. Returns 0 if there is none. */
int machine_nest(const MachineOp *code, const MachineFlow *, uint32_t body,
                 MachineNest *);

/* Whether OP does nothing but calculate or read or write memory once. */
static inline int is_plain(const MachineOp *op) {
  if (op->op == MO_LOAD || op->op == MO_STORE) {
    return !op->is_volatile;
  }
  return op->op != MO_OVERFLOW && (op->op <= MO_UHIGH || op->op == MO_SYMBOL ||
                                   op->op == MO_STACK || op->op == MO_VECTOR);
}

/* Integer operations with the operands A and B that never fail. */
static inline int is_simple(const MachineOp *op) {
  return op->op == MO_CONST || op->op == MO_COPY || op->op == MO_ADD ||
         op->op == MO_SUB || op->op == MO_MUL ||
         (op->op >= MO_AND && op->op <= MO_COMPARE) || op->op == MO_SYMBOL ||
         op->op == MO_STACK || op->op == MO_CONVERT;
}

/* Whether A and B of OP are registers, if they are there. */
static inline int has_operands(const MachineOp *op) {
  return op->op != MO_NOTHING && op->op != MO_CONST && op->op != MO_SYMBOL &&
         op->op != MO_STACK && op->op != MO_BRANCH;
}

/* Whether two accesses of a loop never touch the same bytes, because C lets none of
 * these types do so or because rows.c has proven it. */
static inline int are_apart(const MachineOp *x, const MachineOp *y) {
  return (x->apart && y->apart && x->apart != y->apart) ||
         (!x->aliases && !y->aliases &&
          (machine_bytes(x) != machine_bytes(y) ||
           machine_is_float(x) != machine_is_float(y)));
}

/* A block that gets new code in front of it: the beginning of a loop, whose block LATCH
 * goes back to it. */
typedef struct {
  int is_new;
  uint32_t latch;
  uint32_t what; /* for the caller */
} MachineInsertion;

/* Writes the new code. It goes on at label OLD, where the old loop is, or at LEAVE,
 * where that one goes at last, or MACHINE_NONE if LATCH has no branch. */
typedef void MachineWrite(void *data, uint32_t what, uint32_t old, uint32_t leave);

/* Writes F again, with new code where NEWS, one for each block, wants some. Everything
 * but the latches goes to the new code instead of the old loops. */
void machine_insert(MachineMemory *, MachineFunction *f, const MachineFlow *,
                    const MachineInsertion *news, MachineWrite *, void *data);

/* ---------- writing operations ---------- */

static inline uint32_t number(MachineFunction *f, unsigned type, int64_t value) {
  uint32_t to = machine_register(f, type);
  machine_op(f, MO_CONST, type, to, MACHINE_NONE, MACHINE_NONE)->value = value;
  return to;
}

static inline uint32_t calculated(MachineFunction *f, unsigned op, unsigned type,
                                  uint32_t a, uint32_t b) {
  uint32_t to = machine_register(f, type);
  machine_op(f, op, type, to, a, b);
  return to;
}

static inline uint32_t converted(MachineFunction *f, unsigned kind, unsigned type,
                                 uint32_t a) {
  uint32_t to = machine_register(f, type);
  MachineOp *op = machine_op(f, MO_CONVERT, f->types[a], to, a, MACHINE_NONE);
  op->kind = (unsigned char)kind;
  op->result = (unsigned char)type;
  return to;
}

/* Goes on behind the branch if A KIND B, else to label OTHERWISE. */
static inline void need(MachineFunction *f, unsigned kind, unsigned type, uint32_t a,
                        uint32_t b, uint32_t otherwise) {
  uint32_t flag = machine_register(f, MT_I32), on = machine_label(f);
  machine_op(f, MO_COMPARE, type, flag, a, b)->kind = (unsigned char)kind;
  machine_op(f, MO_BRANCH, MT_I32, MACHINE_NONE, flag, on)->c = otherwise;
  machine_place(f, on);
}

#endif
