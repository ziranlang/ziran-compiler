#ifndef ZIRAN_MACHINE_REGISTERS_H
#define ZIRAN_MACHINE_REGISTERS_H
#include "../gpu/shaders/machine_layout.glsl"
#include "plan.h"

/* What registers.c and split.c share. */

enum {
  CLASS_INTEGER,
  CLASS_FLOAT,
  CLASSES,
  LARGEST = 16, /* registers of a class */
  ONCE = 256,   /* the weight of a step that runs once for each call of the function */
  NO_REGISTER = 255
};

/* System V ABI 3.2.1: what a function has to preserve: rbx, rbp and r12 to r15 */
#define KEPT_REGISTERS 0xf028u

typedef struct {
  uint32_t start, end, next; /* positions, without END, and the next range or V_NONE */
} Range;

typedef struct {
  uint32_t first;   /* range */
  uint32_t open;    /* where the range ends that is being found, or 0 */
  uint32_t length;  /* of all ranges */
  uint32_t same;    /* the value that this one shares its place with, or itself */
  uint32_t partner; /* a value that would like to have the same register */
  uint32_t weight, partner_weight, wish_weight;
  unsigned char wish; /* a processor register that saves a move */
  unsigned char pinned;
} Value;

/* What a value would like to share its register with. */
typedef struct {
  uint32_t with; /* another value, or V_FIXED plus a processor register */
  uint32_t weight, next;
} Wish;

typedef struct {
  uint32_t first, end;       /* steps */
  uint32_t next, next_count; /* in EDGES */
  uint32_t weight;
  unsigned char cold;
} Block;

typedef struct {
  uint64_t *used; /* a bit for each position */
  uint32_t bytes, offset;
} Slot;

typedef struct {
  MachineWork *w;
  MachineMemory *m;
  uint32_t count; /* of values */
  Value *values;
  Range *ranges;
  size_t range_count, range_capacity;
  Block *blocks;
  uint32_t block_count;
  uint32_t *edges;
  uint32_t words; /* of a map of positions */
  uint64_t *used[CLASSES][LARGEST];
  uint64_t *calls; /* where calls overwrite registers */
  uint32_t first_in[CLASSES]
                   [LARGEST]; /* the values that have each register, plus one */
  uint32_t *next_in;
  Wish *wishes;
  uint32_t *wishes_of; /* each value: the first of its wishes plus one */
  size_t wish_count, wish_capacity;
  Slot *slots;
  uint32_t slot_count, slot_capacity;
  /* While going through the steps */
  uint32_t weight, position;
  uint32_t
      *dense; /* the number of a value that lives in more than one block, plus one */
  uint64_t *reads, *writes; /* of a block, by that number */
  uint32_t *value_of;       /* the value of each of these numbers minus one */
  uint64_t *after;          /* what is alive after each block, */
  uint64_t *alive;          /* before each block, WORDS_ALIVE words each */
  uint32_t words_alive;
} Registers;

/* The value that VALUE shares its place with. */
static inline uint32_t value_for(const Registers *r, uint32_t value) {
  while (r->values[value].same != value) {
    value = r->values[value].same;
  }
  return value;
}

static inline int has_bit(const uint64_t *bits, uint32_t n) {
  return bits[n / 64] >> n % 64 & 1;
}

static inline void set_bit(uint64_t *bits, uint32_t n) {
  bits[n / 64] |= UINT64_C(1) << n % 64;
}

static inline uint32_t lowest_bit(uint64_t bits) {
  return (uint32_t)__builtin_ctzll(bits);
}

/* The bits of a map from START to END, one word at a time. */
static inline uint64_t bits_of(uint32_t word, uint32_t start, uint32_t end) {
  uint64_t bits = ~UINT64_C(0);
  if (word == start / 64) {
    bits &= ~UINT64_C(0) << start % 64;
  }
  if (word == (end - 1) / 64) {
    bits &= ~UINT64_C(0) >> (63 - (end - 1) % 64);
  }
  return bits;
}

static inline int is_free(const Registers *r, const uint64_t *used, const Value *v) {
  for (uint32_t n = v->first; n != V_NONE; n = r->ranges[n].next) {
    const Range *range = r->ranges + n;
    for (uint32_t word = range->start / 64; word <= (range->end - 1) / 64; word++) {
      if (used[word] & bits_of(word, range->start, range->end)) {
        return 0;
      }
    }
  }
  return 1;
}

static inline void take(const Registers *r, uint64_t *used, const Value *v) {
  for (uint32_t n = v->first; n != V_NONE; n = r->ranges[n].next) {
    const Range *range = r->ranges + n;
    for (uint32_t word = range->start / 64; word <= (range->end - 1) / 64; word++) {
      used[word] |= bits_of(word, range->start, range->end);
    }
  }
}

static inline void give_back(const Registers *r, uint64_t *used, const Value *v) {
  for (uint32_t n = v->first; n != V_NONE; n = r->ranges[n].next) {
    const Range *range = r->ranges + n;
    for (uint32_t word = range->start / 64; word <= (range->end - 1) / 64; word++) {
      used[word] &= ~bits_of(word, range->start, range->end);
    }
  }
}

/* A new value of the same type, and a piece of the same home, as LIKE. */
uint32_t machine_piece(MachineWork *, uint32_t like);

/* Reads the copies of values that end in the same block. */
void machine_use_copies(Registers *);

/* Gives the independent parts of each value their own names. Returns whether there are
 * more values now. */
int machine_webs(Registers *);

/* Moves values that gain from it to rax, rcx and rdx, in this order. */
void machine_spare(Registers *, const uint32_t *values, size_t count);

int machine_ends_block(const MachineStep *);

/* Cuts the values that found no register into pieces, which may find one. Returns
 * whether there are any, so that all values have to choose again. */
/* Finds the blocks and their edges, and in the first round their loops and weights. */
void machine_find_blocks(Registers *);
int machine_split(Registers *);

#endif
