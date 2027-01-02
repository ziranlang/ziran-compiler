#ifndef ZIRAN_COMPILER_WORD_RANGE_H
#define ZIRAN_COMPILER_WORD_RANGE_H

#include "../../zx/i32.h"
#include <math.h>
#include <stdlib.h>

/* A Number can be both signed and unsigned in [0, INT32_MAX]. Neither
 * representation includes negative zero. A set bit in possible means that
 * bit may survive ToUint32, not that the bit must be set. */
enum {
  WORD_NUMBER = 1,
  WORD_SIGNED = 2,
  WORD_UNSIGNED = 4,
  WORD_CONSTANT = 8,
  WORD_IMUL = 16,
  WORD_INTEGER = 32,       /* A whole number between lo and hi. */
  WORD_NEGATIVE_ZERO = 64, /* Its zero may be -0. */
  WORD_EXACT = WORD_SIGNED | WORD_UNSIGNED
};

typedef struct {
  uint32_t id, flags, possible;
  uint32_t bits;   /* i32 SSA value plus one, including signed projections */
  uint32_t number; /* f64 SSA value plus one, for a conversion modulo 2^32 */
  /* The f64 operation, if i32 operations on the low words of its operands give
     the low word of its value. */
  uint32_t op, left, right;
  uint32_t low; /* That i32 SSA value plus one, */
  size_t block; /* within this block. */
  double lo, hi;
} WordFact;

typedef struct {
  WordFact *values;
  size_t capacity;
} WordRanges;

/* Facts belong to immutable graph values. A reused register, debug local
 * or a new block parameter never inherits its predecessor's proof. */
static WordFact word_fact(const WordRanges *ranges, uint32_t id) {
  if (id < ranges->capacity && ranges->values[id].flags) {
    return ranges->values[id];
  }
  return (WordFact){.id = id, .possible = UINT32_MAX};
}

/* A word as a Number, read signed or unsigned. Its bits limit its range. */
static WordFact word_projection(WordFact fact, int sign) {
  int both = fact.possible <= INT32_MAX;
  fact.flags = WORD_NUMBER | WORD_INTEGER | (both || sign ? WORD_SIGNED : 0) |
               (both || !sign ? WORD_UNSIGNED : 0);
  double lo = sign && !both ? INT32_MIN : 0;
  double hi = sign && !both ? INT32_MAX : fact.possible;
  if (!(fact.lo >= lo && fact.hi <= hi && fact.lo < fact.hi)) {
    fact.lo = lo;
    fact.hi = hi;
  }
  return fact;
}

/* The range of x + y, x - y or x * y, if the f64 operation is exact. */
static int integer_range(uint32_t op, WordFact x, WordFact y, WordFact *out) {
  if (!(x.flags & y.flags & WORD_INTEGER)) {
    return 0;
  }
  int zero_x = x.lo <= 0 && x.hi >= 0, zero_y = y.lo <= 0 && y.hi >= 0;
  int minus_x = x.flags & WORD_NEGATIVE_ZERO, minus_y = y.flags & WORD_NEGATIVE_ZERO;
  double lo, hi;
  int minus;
  switch (op) {
  case ZX01_ADD:
    lo = x.lo + y.lo;
    hi = x.hi + y.hi;
    minus = minus_x && minus_y;
    break;
  case ZX01_SUB:
    lo = x.lo - y.hi;
    hi = x.hi - y.lo;
    minus = minus_x && zero_y;
    break;
  case ZX01_MUL: {
    double a = x.lo * y.lo, b = x.lo * y.hi, c = x.hi * y.lo, d = x.hi * y.hi;
    lo = fmin(fmin(a, b), fmin(c, d));
    hi = fmax(fmax(a, b), fmax(c, d));
    minus = (zero_x || zero_y) && (minus_x || minus_y || x.lo < 0 || y.lo < 0);
    break;
  }
  default:
    return 0;
  }
  if (!(lo > -0x1p53 && hi < 0x1p53)) {
    return 0;
  }
  out->lo = lo;
  out->hi = hi;
  out->flags = (out->flags & ~(uint32_t)(WORD_EXACT | WORD_NEGATIVE_ZERO)) |
               WORD_NUMBER | WORD_INTEGER | (minus ? WORD_NEGATIVE_ZERO : 0);
  if (!minus) {
    out->flags |= (lo >= INT32_MIN && hi <= INT32_MAX ? WORD_SIGNED : 0) |
                  (lo >= 0 && hi <= UINT32_MAX ? WORD_UNSIGNED : 0);
  }
  return 1;
}

/* Whether an integer division of the words x and y gives the whole part of x / y,
 * and its remainder x % y but for the sign of a zero. */
static int divides_words(WordFact x, WordFact y) {
  return (x.flags & y.flags & WORD_INTEGER) && (x.flags & y.flags & WORD_EXACT) &&
         y.lo > 0;
}

static void word_record(WordRanges *ranges, WordFact fact) {
  if (fact.id >= ranges->capacity) {
    size_t n = 2 * (size_t)fact.id + 32;
    if (n < fact.id || n > SIZE_MAX / sizeof *ranges->values) {
      zx_error("ZX01 word analysis too large");
    }
    ranges->values = realloc(ranges->values, n * sizeof *ranges->values);
    if (!ranges->values) {
      zx_error("out of memory");
    }
    memset(ranges->values + ranges->capacity, 0,
           (n - ranges->capacity) * sizeof *ranges->values);
    ranges->capacity = n;
  }
  ranges->values[fact.id] = fact;
}

static void word_number(WordRanges *ranges, uint32_t id, uint32_t op,
                        const uint32_t *args) {
  WordFact fact = {
      .id = id, .flags = WORD_NUMBER, .possible = UINT32_MAX, .number = id + 1};
  if (op == ZX01_ADD || op == ZX01_SUB || op == ZX01_MUL || op == ZX01_DIV ||
      op == ZX01_FREM) {
    WordFact x = word_fact(ranges, args[0]), y = word_fact(ranges, args[1]);
    int words = op == ZX01_DIV || op == ZX01_FREM;
    if (words ? divides_words(x, y) : integer_range(op, x, y, &fact)) {
      fact.flags &= ~(uint32_t)WORD_EXACT;
      fact.op = op;
      fact.left = args[0];
      fact.right = args[1];
    }
  }
  if (op == ZX01_CONST) {
    uint64_t bits = (uint64_t)args[1] << 32 | args[0];
    double x;
    memcpy(&x, &bits, sizeof x);
    fact.flags |= WORD_CONSTANT;
    fact.possible = zx_to_uint32(x);
    fact.lo = fact.hi = x;
    if (!(x == 0 && signbit(x))) {
      if (x == zx_i32_signed(fact.possible)) {
        fact.flags |= WORD_SIGNED;
      }
      if (x == fact.possible) {
        fact.flags |= WORD_UNSIGNED;
      }
    } else {
      fact.flags |= WORD_NEGATIVE_ZERO;
    }
    if (x > -0x1p53 && x < 0x1p53 && x == trunc(x)) {
      fact.flags |= WORD_INTEGER;
      fact.lo = fact.hi = x + 0.0;
    }
  }
  word_record(ranges, fact);
}

/* These are the Number bitwise operations of ZX_OP_ARITH. A successful
 * operation with one Number cannot produce BigInt. Keep the original
 * operation whenever a conversion could still invoke user code or throw. */
static uint32_t word_binary(WordFact x, WordFact y, uint32_t op, WordFact *out) {
  uint32_t id = out->id, left = x.id, right = y.id;
  if (op != 17 && !((x.flags | y.flags) & WORD_NUMBER)) {
    return id;
  }
  WordFact result = {
      .id = id, .flags = WORD_NUMBER | WORD_SIGNED, .possible = UINT32_MAX};
  switch (op) {
  case 12: /* & */
    result.possible = x.possible & y.possible;
    if ((x.flags & WORD_SIGNED) && (y.flags & WORD_CONSTANT) &&
        result.possible == x.possible) {
      return left;
    }
    if ((y.flags & WORD_SIGNED) && (x.flags & WORD_CONSTANT) &&
        result.possible == y.possible) {
      return right;
    }
    break;
  case 13: /* | */
  case 14: /* ^ */
    if ((x.flags & WORD_SIGNED) && (y.flags & WORD_CONSTANT) && !y.possible) {
      return left;
    }
    if ((y.flags & WORD_SIGNED) && (x.flags & WORD_CONSTANT) && !x.possible) {
      return right;
    }
    result.possible = x.possible | y.possible;
    break;
  case 15: /* << */
  case 16: /* >> */
  case 17: /* >>> */
    if (op == 17) {
      result.flags = WORD_NUMBER | WORD_UNSIGNED;
    }
    if (y.flags & WORD_CONSTANT) {
      unsigned shift = y.possible & 31;
      if (!shift && (x.flags & (op == 17 ? WORD_UNSIGNED : WORD_SIGNED))) {
        return left;
      }
      result.possible = op == 15   ? x.possible << shift
                        : op == 16 ? zx_i32_ashr(x.possible, shift)
                                   : x.possible >> shift;
    }
    break;
  default:
    return id;
  }
  if (result.possible <= INT32_MAX) {
    result.flags |= WORD_SIGNED | WORD_UNSIGNED;
  }
  *out = result;
  return id;
}

#endif
