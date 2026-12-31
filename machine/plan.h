#ifndef ZIRAN_MACHINE_PLAN_H
#define ZIRAN_MACHINE_PLAN_H
#include "machine.h"
#include <stdlib.h>
#include <string.h>

/* How the functions of a unit become the items that the rules in
 * gpu/shaders/machine_rules.glsl turn into machine code:
 *
 *   loops.c     moves what is the same in every turn out of loops
 *   jumps.c     jumps over tests whose outcome is known
 *   flow.c      blocks, which is reached from which, loops
 *   halves.c    structs that go from function to function in registers
 *   signs.c     which floats are never negative
 *   fold.c      known values, repeated and unused operations, division by constants
 *   memory.c    which loads and stores can touch the same bytes
 *   keep.c      variables of the file and repeated loads in registers
 *   expand.c    writes out small loops around loops
 *   rings.c     one round of loops that go around in small tables
 *   rows.c      two turns of a loop around two others at once
 *   jam.c       several turns of a loop around another loop, side by side
 *   lanes.c     several turns at once of a loop whose inner one waits for its floats
 *   vectors.c   several turns of a loop at once, with SSE2
 *   turns.c     the counters of loops and new ones in front of them, for these five
 *   ranges.c    between which numbers the counters of loops stay
 *   pairs.c     two floats at once that go to neighbouring places
 *   sink.c      loads and calculations into the only branch that uses them
 *   select.c    operations to steps of the processor, with addresses and conditions
 *   registers.c where every value lives
 *   blocks.c    the blocks of the steps, loops, and how often each of them runs
 *   webs.c      gives the independent parts of a value their own names
 *   split.c     cuts those that found no register into pieces
 *   saves.c     decides which pieces go to the frame only before calls
 *   spare.c     lets values have rax, rcx and rdx where no step needs them
 *   items.c     steps to items
 *   rules.c     runs the rules on the processor
 *   rules_gpu.c runs them on the GPU
 *   object.c    the object file
 *   machine.c   all of it for the units of a program */

_Noreturn void zx_error(const char *format, ...);

/* Memory for the work on one function. */
typedef struct MachinePage MachinePage;

typedef struct {
  MachinePage *pages;
  size_t used;
} MachineMemory;

/* Zeroed. */
void *machine_new(MachineMemory *, size_t count, size_t size);
/* Not zeroed, for lists that only get longer at their end. */
void *machine_raw(MachineMemory *, size_t count, size_t size);
/* LIST with room for one more than COUNT. */
void *machine_longer(MachineMemory *, void *list, size_t count, size_t *capacity,
                     size_t size);
/* Gives back what was taken since MARK, a copy of the MachineMemory from then. The next
 * pass finds it in the processor's cache. */
void machine_back(MachineMemory *, MachineMemory mark);
/* Forgets everything, but keeps the memory. */
void machine_reset(MachineMemory *);
void machine_release(MachineMemory *);

#define NEW(memory, type, count) ((type *)machine_new(memory, count, sizeof(type)))
#define RAW(memory, type, count) ((type *)machine_raw(memory, count, sizeof(type)))

/* Operations without a jump in or out between the first and the last. */
typedef struct {
  uint32_t first, end;       /* its operations, or its steps after select.c */
  uint32_t next, next_count; /* where it goes to, in MachineFlow.edges */
  uint32_t before, before_count;
  uint32_t order; /* its place in reverse postorder plus one, or 0 if unreachable */
  uint32_t dominator;
  uint32_t enter, leave; /* The blocks it dominates have ENTER within these. */
} MachineBlock;

typedef struct {
  MachineBlock *blocks;
  uint32_t count;
  uint32_t *edges;
  uint32_t *label_block; /* the block that each label begins */
} MachineFlow;

void machine_flow(MachineMemory *, const MachineFunction *, MachineFlow *);
/* Finds the rest from BLOCKS, COUNT, NEXT and NEXT_COUNT. EDGES has room for twice as
 * many. SORTED gets the blocks that are reached in reverse postorder. Returns how many.
 */
uint32_t machine_order(MachineMemory *, MachineFlow *, uint32_t *sorted);

static inline int machine_dominates(const MachineFlow *flow, uint32_t a, uint32_t b) {
  const MachineBlock *x = flow->blocks + a, *y = flow->blocks + b;
  return x->enter <= y->enter && y->enter <= x->leave;
}

/* Whether nothing but a label leads to what follows an operation. */
int machine_ends(const MachineFunction *, const MachineOp *);

/* The registers that an operation reads, up to all arguments of a call. */
typedef void MachineVisit(void *, uint32_t *reg);
void machine_reads(MachineFunction *, MachineOp *, MachineVisit *, void *);

/* Finds floats that are compared with zero and never less. Returns whether there were
 * some, so that machine_jumps has to look at F. */
int machine_signs(MachineMemory *, MachineFunction *);

/* Makes a load and a store of each move of 1, 2, 4 or 8 bytes, so that the passes after
 * it see the value. */
void machine_moves(MachineMemory *, MachineFunction *);

/* Moves loads and calculations into the only branch that uses them. */
void machine_sink(MachineMemory *, MachineFunction *);

/* Moves what is the same in every turn of a loop in front of it. */
void machine_loops(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Writes out all turns of small loops around loops. Returns whether it changed F, so
 * that machine_jumps and machine_fold have to look at it again. */
int machine_expand(MachineMemory *, MachineFunction *);

/* Writes out a round of loops that go around in small tables. Returns whether it
 * changed F, so that machine_jumps and machine_fold have to look at it again. */
int machine_rings(MachineMemory *, MachineFunction *);

/* Lets a loop around two others do two of its turns at once. Returns whether it changed
 * F, so that machine_fold has to look at it again. */
int machine_rows(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Lets a loop around another loop do several of its turns side by side. Returns whether
 * it changed F, so that machine_fold has to look at it again. */
int machine_jam(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Lets a loop around one that runs until its floats say so do several turns at once.
 * Returns whether it changed F, so that machine_jumps and machine_fold have to look at
 * it again. */
int machine_lanes(MachineMemory *, MachineFunction *);

/* Lets loops over arrays do several turns at once. Returns whether it changed F, so
 * that machine_fold has to look at it again. */
int machine_vectors(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Turns an i32 that is never negative into an i64 without a step. Returns whether it
 * changed F, so that machine_fold has to look at it again. */
int machine_ranges(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Calculates two neighbouring floats at once. Returns whether it changed F, so that
 * machine_fold has to look at it again. */
int machine_pairs(MachineMemory *, const MachineUnit *, MachineFunction *);

/* Passes the structs that machine_objects has in pieces without a way over memory. */
void machine_halves(MachineMemory *, MachineFunction *);

/* Which symbols of the unit only its own loads and stores can reach. The caller frees
 * the list. */
char *machine_private(MachineUnit *);

/* Keeps such variables in registers while loops run. Returns whether it changed F, so
 * that machine_jumps and machine_fold have to look at it again. */
int machine_keep(MachineMemory *, const MachineUnit *, const char *private,
                 MachineFunction *);

/* Uses what an earlier load found if it is still the same on every way. Returns whether
 * it changed F, so that machine_fold has to look at it again. */
int machine_reuse(MachineMemory *, MachineFunction *);

/* Sends the jumps of F straight to where they end up. */
void machine_jumps(MachineMemory *, MachineFunction *);

/* Moves blocks that only lead out of F from the middle of its loops to its end. */
void machine_exits(MachineMemory *, MachineFunction *);

/* The number that MO_CONST writes. An i32 may be there without its sign. */
static inline int64_t machine_number(const MachineOp *op) {
  return op->type == MT_I32 ? (int32_t)op->value : op->value;
}

/* What integers give. The last two return 0 if that has no value. */
int machine_compare(unsigned kind, unsigned type, int64_t x, int64_t y);
int machine_calculate(unsigned op, unsigned type, int64_t x, int64_t y, int64_t *out);
int machine_convert(unsigned kind, int64_t x, int64_t *out); /* MV_SIGN to MV_S32 */
/* The bits of what the MO_CONVERT makes of the number X, a float of type TO. Returns 0
 * for a NaN and for other conversions. */
int machine_float(const MachineOp *, int64_t x, unsigned to, int64_t *out);

/* Simplifies the operations of F and leaves only blocks that something reaches. */
void machine_fold(MachineMemory *, const MachineUnit *, MachineFunction *);

/* ---------- steps ---------- */

/* An operand of a step is a register of the function or one of these. */
#define V_NONE UINT32_MAX
#define V_NUMBER 0xfffffffeu /* the number in `value` */
#define V_MEMORY 0xfffffffdu /* the memory at the address of the step */
#define V_STACK 0xfffffffcu  /* the address of stack object `symbol` */
#define V_SYMBOL 0xfffffffbu /* the address of a symbol */
#define V_OUT 0xfffffffau    /* the place for an argument on the stack at `offset` */
#define V_IN 0xfffffff9u     /* and for one that came that way */
#define V_FIXED 0xffffff00u  /* plus the number of a processor register */
#define IS_FIXED(v) ((v) >= V_FIXED && (v) < V_FIXED + 16)
#define IS_VALUE(v) ((v) < V_FIXED)

/* What becomes one item, mostly. K_ kinds are in gpu/shaders/machine_layout.glsl. */
typedef struct {
  unsigned char kind, type, result, detail, scale, flags;
  unsigned char stays;    /* also if nobody reads the result */
  unsigned char absolute; /* The address of `symbol` is added to that in BASE and INDEX,
                             one or both of which may be V_NONE. */
  uint32_t to, to2;
  uint32_t x, y, base, index;
  uint32_t symbol;      /* of an address, or its stack object */
  uint32_t other;       /* a second stack object, a second label, a group or a table */
  uint32_t target;      /* a label */
  int32_t offset, from; /* FROM: that of X in K_COPY */
  int64_t value;
  uint32_t line;
} MachineStep;

/* Kinds of steps that are no items. */
enum {
  S_LABEL = 64, /* `target` is here. Labels of the function come first. */
  S_PARAMETERS  /* takes the group `other` out of processor registers */
};

/* Relocations of the System V ABI for x86-64 */
enum {
  R_64 = 1,
  R_PC32 = 2,
  R_PLT32 = 4,
  R_32S = 11,
  R_TPOFF32 = 23,
  R_REX_GOTPCRELX = 42
};

/* The address of a symbol comes from the table that the linker makes. */
#define STEP_FAR 2
/* K_CONVERT from i32 to i64 and K_TABLE: the upper half is clear already. */
#define STEP_CLEAN 1
/* What K_CALL_SYMBOL and K_CALL_VALUE have as flags. */
#define STEP_TWICE 1
#define STEP_NEVER 2

/* A value that a call takes in a processor register, or a parameter that comes in one.
 * All moves of a group happen at once. */
typedef struct {
  uint32_t value; /* a register of the function, or V_NUMBER */
  uint32_t fixed; /* a processor register. A parameter: or V_IN with OFFSET. */
  unsigned char type;
  int32_t number;
  int32_t offset;
} MachineMove;

typedef struct {
  uint32_t first, count;
} MachineMoves;

/* What split.c knows about a value. */
typedef struct {
  uint32_t home;         /* a piece: the value that it stands for, or V_NONE */
  uint32_t loop;         /* and the loop, or V_NONE for a part of a block */
  unsigned char round;   /* that made it, or 0 */
  unsigned char is_home; /* It lives in the frame and has pieces. */
} MachinePiece;

/* Blocks of the steps that go around together, or first of all the whole function. */
typedef struct {
  uint32_t head;    /* V_NONE for the function */
  uint32_t outer;   /* the loop around it, or V_NONE */
  uint32_t size;    /* in blocks */
  uint64_t *blocks; /* a bit for each */
} MachineLoop;

/* One function on its way. */
typedef struct {
  MachineMemory *memory;
  MachineUnit *unit;
  MachineFunction *f;
  MachineFlow flow;
  MachineStep *steps;
  size_t step_count, step_capacity;
  MachineMove *moves;
  size_t move_count, move_capacity;
  MachineMoves *groups;
  size_t group_count, group_capacity;
  uint32_t *table_labels; /* where the tables of K_TABLE go to */
  size_t table_count, table_capacity;
  MachineMoves *tables;
  size_t tables_count, tables_capacity;
  uint32_t label_count;       /* of the steps */
  uint32_t *parameter_object; /* a struct that comes in registers, or V_NONE */
  uint32_t out_bytes;         /* for arguments on the stack */
  MachinePiece *pieces;       /* each register of the function */
  uint32_t piece_count;
  MachineLoop *loops; /* of the steps, the largest first */
  uint32_t loop_count;
  uint32_t *block_loop;   /* the innermost loop around each block of the steps, */
  uint32_t *weights;      /* and how often it runs */
  uint32_t *places;       /* where each register of the function lives: an AT_ */
  uint32_t *object_place; /* the offset of each stack object in the frame */
  uint32_t saved;         /* the processor registers that it has to preserve */
  uint32_t frame;         /* bytes below the saved registers */
  int leaf;               /* It calls nothing. */
  int allocates;          /* It has MO_ALLOCATE, so its frame is at rbp. */
  int twice;              /* It calls setjmp or the like. */
  int level, fixed;       /* MachineOptions */
} MachineWork;

/* Whether the address of a symbol is a fixed distance away. */
int machine_is_direct(const MachineUnit *, uint32_t symbol);
/* The symbol of a function of libc that the code generator calls itself. */
uint32_t machine_library(MachineUnit *, const char *name);

/* Gives the structs among the parameters their place, before machine_fold. */
void machine_parameters(MachineWork *);
void machine_select(MachineWork *);
/* The operands of a step, and what it writes. Those of the moves of its group too. */
typedef void MachineOperand(void *, uint32_t reg);
void machine_step_reads(const MachineWork *, const MachineStep *, MachineOperand *,
                        void *);
void machine_step_writes(const MachineWork *, const MachineStep *, MachineOperand *,
                         void *);
void machine_registers(MachineWork *);

/* ---------- items ---------- */

/* A place in the code that the linker fills in. */
typedef struct {
  uint32_t symbol; /* or V_NONE for the item ADDEND of the unit */
  uint32_t type;   /* R_X86_64_ */
  int64_t addend;
} MachineRelocation;

/* What a K_PAD has as MI_DETAIL. */
enum {
  PAD_JUMP, /* in front of a jump, which must not touch the end of a line */
  PAD_LOOP, /* in front of a small loop up to item MI_TO, for the jumps in it */
  PAD_CASE, /* in front of a case of a switch in a loop */
  PAD_START /* in front of a function with such a switch */
};

/* The first instruction of a function with a switch in a loop is at a multiple of this,
 * and so is the code of each object file. */
enum { START_BYTES = 64 };

/* The items of a unit, MI_WORDS words each. */
typedef struct {
  uint32_t *words;
  size_t count, capacity;
  MachineRelocation *relocations;
  size_t relocation_count, relocation_capacity;
  uint32_t *function_item; /* the first item of each function */
} MachineItems;

/* Returns the first item of the function. */
uint32_t machine_items(const MachineWork *, MachineItems *);
/* What machine_items cannot know before all functions are there. */
void machine_finish_items(MachineItems *);

/* What the rules make of the items of a unit. */
typedef struct {
  unsigned char *code;
  size_t size;
  uint32_t *sizes;  /* where each item begins, and the end */
  uint32_t *places; /* RELOCATION_WORDS for each relocation */
} MachineCode;

void machine_rules(const MachineItems *, MachineCode *);

/* Makes places of the sizes FROM of the COUNT items of a unit whose code begins at
 * START, and returns where it ends. The LAST time each K_PAD gets its size. */
uint32_t machine_places(const uint32_t *items, const uint32_t *from, uint32_t *to,
                        size_t count, uint32_t start, int last);
/* The same for COUNT units at once. */
void machine_rules_gpu(MachineGpu *, const MachineItems *, size_t count, MachineCode *);
/* Takes the code out of the MachineCode. */
void machine_object_file(const MachineUnit *, const MachineItems *, MachineCode *,
                         ziran_elf_object *);

#endif
