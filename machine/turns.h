#ifndef ZIRAN_MACHINE_TURNS_H
#define ZIRAN_MACHINE_TURNS_H
#include "plan.h"

/* What vectors.c and jam.c share: they put a loop in front of another one that does
 * several of its turns at once. */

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
