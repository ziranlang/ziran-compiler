#ifndef ZIRAN_MACHINE_FACTS_H
#define ZIRAN_MACHINE_FACTS_H
#include "plan.h"

/* What is known about the registers of a function at one place of it, while something
 * goes through its blocks. */
typedef struct {
  const MachineFunction *function;
  MachineFlow flow;
  MachineOp *out;      /* the operations so far */
  uint32_t *writes;    /* how many operations write each register */
  uint32_t *def;       /* the last of them in OUT, or V_NONE */
  uint32_t *def_block; /* and its block */
  uint32_t block;
  /* The first operation of the block, or of the first of several that follow each other
   * without another way in, or what follows the last call that returns twice. */
  uint32_t block_start;
} MachineFacts;

/* An operation that gives the same at any time. */
static inline int is_fixed(const MachineOp *op) {
  return op->op == MO_CONST || op->op == MO_SYMBOL || op->op == MO_STACK;
}

/* The operation in OUT whose result R has now, if that is certain. */
static inline uint32_t definition(const MachineFacts *f, uint32_t r) {
  uint32_t d = f->def[r];
  if (d == V_NONE || d >= f->block_start) {
    return d;
  }
  return f->writes[r] == 1 && (is_fixed(f->out + d) ||
                               machine_dominates(&f->flow, f->def_block[r], f->block))
             ? d
             : V_NONE;
}

/* Whether R still has the value that operation SINCE read. */
static inline int unchanged(const MachineFacts *f, uint32_t r, uint32_t since) {
  uint32_t d = f->def[r];
  if (f->writes[r] == 1) {
    if (d == V_NONE) {
      return r < f->function->parameter_count;
    }
    return is_fixed(f->out + d) ||
           (d < since && machine_dominates(&f->flow, f->def_block[r], f->block));
  }
  return since >= f->block_start && (d == V_NONE || d < f->block_start || d < since);
}

/* The register that R is a copy of. */
static inline uint32_t original(const MachineFacts *f, uint32_t r) {
  for (int n = 0; n < 16; n++) {
    uint32_t d = definition(f, r);
    if (d == V_NONE || f->out[d].op != MO_COPY || !unchanged(f, f->out[d].a, d)) {
      break;
    }
    r = f->out[d].a;
  }
  return r;
}

static inline int is_number(const MachineFacts *f, uint32_t r, int64_t *value) {
  uint32_t d = r == MACHINE_NONE ? V_NONE : definition(f, r);
  if (d == V_NONE || f->out[d].op != MO_CONST) {
    return 0;
  }
  *value = machine_number(f->out + d);
  return 1;
}

/* The same for a register that operation SINCE read: then, not now. */
static inline int was_number(const MachineFacts *f, uint32_t r, uint32_t since,
                             int64_t *value) {
  return is_number(f, r, value) && unchanged(f, r, since);
}

/* A call of setjmp comes back with registers that were written after it. */
static inline int returns_twice(const MachineFacts *f, const MachineOp *op) {
  return (op->op == MO_CALL || op->op == MO_CALL_VALUE) &&
         f->function->calls[op->b].twice;
}

/* The bytes that a load or a store touches, and whether they are one float. */
int64_t machine_bytes(const MachineOp *);
int machine_is_float(const MachineOp *);

/* Whether C lets the two accesses touch the same bytes, by their types. */
static inline int may_share(const MachineOp *x, const MachineOp *y) {
  if ((x->aliases | y->aliases) & 1) {
    return 1;
  }
  return machine_bytes(x) == machine_bytes(y) &&
         (x->aliases || y->aliases || machine_is_float(x) == machine_is_float(y));
}

/* Whether the store at AT in OUT may touch what the load or store OP does. Operation
 * SINCE is OP, or V_NONE if OP comes next. */
int machine_overlap(const MachineFacts *, const MachineUnit *, uint32_t at,
                    const MachineOp *op, uint32_t since);

/* The operation at AT writes register R. */
static inline void now_writes(MachineFacts *f, uint32_t r, uint32_t at) {
  f->def[r] = at;
  f->def_block[r] = f->block;
}

/* Which registers have an address in a stack object. */
typedef struct {
  uint32_t count;         /* registers with an entry in the next one */
  uint32_t *of;           /* each register: the stack object it points into plus one */
  unsigned char *escaped; /* each stack object: another address may lead to it */
} MachineOrigins;

/* Finds the stack objects whose addresses only serve to read and write them here. No
 * other pointer leads to one of these. */
void machine_origins(MachineMemory *, MachineFunction *, MachineOrigins *);

#endif
