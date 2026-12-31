#ifndef ZIRAN_MACHINE_SPLIT_H
#define ZIRAN_MACHINE_SPLIT_H
#include "registers.h"

/* What split.c and saves.c share. */

enum { NOT_CUT, CUT_ALL, CUT_LOOPS };

typedef struct {
  uint32_t value, loop, piece;
  uint32_t late; /* It goes to the frame before calls, not where it is written. */
} LoopPiece;

/* How often a block reads a value that is cut. */
typedef struct {
  uint32_t block, reads;
  uint32_t next; /* of the same value, plus one */
} Reads;

/* Somebody needs the value after a call, and before the next one. The reload is after
 * the call, or behind the loop around it if nothing in there reads the value. */
typedef struct {
  uint32_t value, block;
  uint32_t next; /* of the same value, plus one */
  uint32_t here; /* the next one at the same place, plus one */
} Reload;

/* A piece that goes to the frame before a call. */
typedef struct {
  uint32_t made; /* its place in MADE */
  uint32_t here; /* the next one before the same call, plus one */
} Save;

typedef struct {
  Registers *r;
  MachineWork *w;
  MachineMemory *m;
  uint32_t count;    /* of values before this pass */
  uint32_t *instead; /* the value to use in the place of each */
  char *cut;         /* NOT_CUT and so on, of homes */
  LoopPiece *failed; /* pieces that found no register */
  size_t failed_count;
  LoopPiece *made;
  size_t made_count, made_capacity;
  Reads *reads;
  size_t read_count, read_capacity;
  uint32_t *first_reads; /* of each value, plus one */
  uint32_t *steps;       /* the ones that use a value that is cut, and calls */
  uint32_t *first_step;  /* of each block in STEPS */
  int is_used;           /* by the present step */
  /* Which calls a value has to be read again after, if a piece stands for it there */
  uint32_t numbers; /* of the values that are cut */
  uint32_t *number; /* of each value plus one */
  uint32_t *value_of;
  Reload *reloads;
  size_t reload_count, reload_capacity;
  uint32_t *first_reload; /* of each value plus one */
  uint32_t *call_reload;  /* of each step plus one */
  uint32_t *exit_reload;  /* at the start of each block, plus one */
  uint64_t *unread;       /* for each loop with calls: the values that it never reads */
  uint32_t *now;          /* the piece that stands for each value here, or V_NONE */
  char *late;             /* what LoopPiece says about it */
  Save *saves;
  size_t save_count, save_capacity;
  uint32_t *call_save; /* of each step plus one */
  /* The part of a block that is being written */
  uint32_t part;
  uint32_t *part_of, *part_reads, *part_piece;
  char *part_starts_with_write;
  MachineStep *out;
  size_t out_count, out_capacity;
  unsigned round;
} Split;

static inline int machine_is_call(const MachineStep *p) {
  return p->kind == K_CALL_SYMBOL || p->kind == K_CALL_VALUE;
}

/* Finds the pieces that are late, and where they are saved. */
void machine_find_saves(Split *);

#endif
