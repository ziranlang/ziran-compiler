#ifndef ZIRAN_COMPILER_CODEGEN_NUMERIC_H
#define ZIRAN_COMPILER_CODEGEN_NUMERIC_H

/* The operations of core/numeric.h as typed operations. A comparison with NaN
 * is false, which decides the order of the operands below, and -0 equals 0, so
 * a result that depends on its sign is computed. Every value is an f64. */
#include "../core/numeric.h"

enum { LESS = 10, LESS_EQUAL = 11, GREATER = 12 };

static uint32_t f64_constant(Lower *l, double x) {
  uint64_t bits;
  /* The sign of a NaN depends on the processor that computed it. */
  x = x == x ? x : NAN;
  memcpy(&bits, &x, sizeof bits);
  return EMIT(CONST, F64, (uint32_t)bits, (uint32_t)(bits >> 32));
}

static uint32_t f64_select(Lower *l, uint32_t predicate, uint32_t x, uint32_t y,
                           uint32_t yes, uint32_t no) {
  uint32_t test = EMIT(COMPARE, BOOL, predicate, x, y);
  return EMIT(SELECT, F64, test, yes, no);
}

/* Whether x is a 32-bit integer, so neither NaN nor -0. */
static int plain_number(WordFact x) {
  return (x.flags & WORD_EXACT) != 0;
}

/* An i32 result as a Number with the range that RESULT gives. */
static uint32_t ranged_word(Lower *l, uint32_t raw, WordFact result) {
  WordFact fact = word_fact(&l->ranges, raw);
  int sign = result.flags & WORD_SIGNED;
  if (result.lo >= 0) {
    fact.possible = result.hi >= 0x1p31 ? UINT32_MAX : INT32_MAX;
    while (fact.possible && fact.possible >> 1 >= result.hi) {
      fact.possible >>= 1;
    }
  }
  fact.lo = result.lo;
  fact.hi = result.hi;
  word_record(&l->ranges, fact);
  return EMIT(CONVERT, F64, sign ? 3 : 4, raw);
}

/* Two Numbers added, subtracted, multiplied, divided or their remainder. The
 * result is an i32 where the operands' ranges, or STATE from a loop, prove that. */
static uint32_t number_arithmetic(Lower *l, uint32_t op, uint32_t x, uint32_t y,
                                  uint32_t state) {
  static const uint32_t words[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL};
  WordFact a = word_fact(&l->ranges, x), b = word_fact(&l->ranges, y);
  WordFact result = {0};
  int constant = a.flags & b.flags & WORD_CONSTANT;
  if (op <= 2 && !constant) {
    if (!integer_range(words[op], a, b, &result) || !(result.flags & WORD_EXACT)) {
      result.flags = state == FLOW_UNSIGNED ? WORD_UNSIGNED : state ? WORD_SIGNED : 0;
      result.lo = state == FLOW_SIGNED ? INT32_MIN : 0;
      result.hi = state == FLOW_UNSIGNED ? UINT32_MAX : INT32_MAX;
    }
    if (result.flags & WORD_EXACT) {
      uint32_t left = word_bits(l, a), right = word_bits(l, b);
      return ranged_word(
          l, instruction(l, words[op], ZX01_I32, 2, (uint32_t[]){left, right}), result);
    }
  }
  if (op == 4 && !constant && divides_words(a, b) && a.lo >= 0) {
    result.flags = WORD_UNSIGNED;
    result.hi = a.hi < b.hi ? a.hi : b.hi - 1;
    uint32_t left = word_bits(l, a), right = word_bits(l, b);
    return ranged_word(l, EMIT(UREM, I32, left, right), result);
  }
  return numeric_binary(l, op, x + 1, y + 1);
}

/* PREDICATE is that of two f64 values. */
static uint32_t number_compare(Lower *l, uint32_t predicate, uint32_t x, uint32_t y) {
  WordFact a = word_fact(&l->ranges, x), b = word_fact(&l->ranges, y);
  uint32_t both = a.flags & b.flags & WORD_EXACT;
  if (!both || !(a.bits || b.bits)) {
    return EMIT(COMPARE, BOOL, predicate, x, y);
  }
  if (predicate >= LESS) {
    predicate -= both & WORD_SIGNED ? LESS - 2 : LESS - 6;
  }
  uint32_t left = word_bits(l, a), right = word_bits(l, b);
  return EMIT(COMPARE, BOOL, predicate, left, right);
}

static uint32_t numeric_order(Lower *l, int maximum, uint32_t x, uint32_t y) {
  WordFact a = word_fact(&l->ranges, x), b = word_fact(&l->ranges, y);
  uint32_t both = a.flags & b.flags & WORD_EXACT;
  if (both && (a.bits || b.bits)) {
    uint32_t left = word_bits(l, a), right = word_bits(l, b);
    int sign = both & WORD_SIGNED;
    uint32_t predicate = maximum ? (sign ? 4 : 8) : (sign ? 2 : 6);
    uint32_t test = EMIT(COMPARE, BOOL, predicate, left, right);
    return EMIT(CONVERT, F64, sign ? 3 : 4, EMIT(SELECT, I32, test, left, right));
  }
  if (!plain_number(a) && plain_number(b)) {
    uint32_t swap = x;
    x = y;
    y = swap;
    a = b;
  }
  if (plain_number(a)) {
    /* The other operand wins where the comparison fails, so also when it is
     * NaN, and for a minimum when it is -0. */
    return maximum ? f64_select(l, LESS_EQUAL, y, x, x, y)
                   : f64_select(l, LESS, x, y, x, y);
  }
  /* Zeros add up to the greater one, and their negatives to the negative of the
   * lesser one. Anything with NaN adds up to NaN. */
  uint32_t sum = maximum ? EMIT(ADD, F64, x, y)
                         : EMIT(NEG, F64, EMIT(SUB, F64, EMIT(NEG, F64, x), y));
  uint32_t same = f64_select(l, 0, x, y, x, sum);
  uint32_t zero = f64_select(l, 0, x, f64_constant(l, 0), sum, same);
  uint32_t second = f64_select(l, maximum ? GREATER : LESS, y, x, y, zero);
  return f64_select(l, maximum ? GREATER : LESS, x, y, x, second);
}

static uint32_t numeric_operation(Lower *l, uint32_t operation, uint32_t x,
                                  uint32_t y) {
  WordFact fact = word_fact(&l->ranges, x);
  switch (operation) {
  case NUMERIC_FLOOR:
    if (fact.op == ZX01_DIV) {
      WordFact a = word_fact(&l->ranges, fact.left),
               b = word_fact(&l->ranges, fact.right);
      if (a.lo >= 0) {
        WordFact result = {.flags = WORD_UNSIGNED, .hi = floor(a.hi / b.lo)};
        return ranged_word(l, low_word(l, fact), result);
      }
    }
    return plain_number(fact) ? x : EMIT(FLOOR, F64, x);
  case NUMERIC_CEIL:
    return plain_number(fact) ? x : EMIT(CEIL, F64, x);
  case NUMERIC_TRUNC:
    return plain_number(fact) ? x : EMIT(TRUNC, F64, x);
  case NUMERIC_ROUND: {
    if (plain_number(fact)) {
      return x;
    }
    uint32_t above = EMIT(CEIL, F64, x);
    uint32_t middle = EMIT(SUB, F64, above, f64_constant(l, 0.5));
    uint32_t below = EMIT(SUB, F64, above, f64_constant(l, 1));
    return f64_select(l, GREATER, middle, x, below, above);
  }
  case NUMERIC_SQRT:
    return EMIT(SQRT, F64, x);
  case NUMERIC_ABS: {
    uint32_t zero = f64_constant(l, 0);
    return f64_select(l, LESS_EQUAL, x, zero, EMIT(SUB, F64, zero, x), x);
  }
  case NUMERIC_SIGN: {
    uint32_t zero = f64_constant(l, 0);
    uint32_t rest = f64_select(l, LESS, x, zero, f64_constant(l, -1), x);
    return f64_select(l, GREATER, x, zero, f64_constant(l, 1), rest);
  }
  case NUMERIC_FLOAT:
    if (fact.flags & WORD_CONSTANT) {
      return f64_constant(l, (float)(fact.flags & WORD_NEGATIVE_ZERO ? -0.0 : fact.lo));
    }
    /* A binary32 value holds every integer of 24 bits. */
    if (plain_number(fact) && (fact.flags & WORD_INTEGER) && fact.lo >= -0x1p24 &&
        fact.hi <= 0x1p24) {
      return x;
    }
    return EMIT(CONVERT, F64, 7, EMIT(CONVERT, F32, 8, x));
  case NUMERIC_INTEGER: {
    if (plain_number(fact) && (fact.flags & WORD_SIGNED)) {
      return x;
    }
    if (fact.flags & WORD_CONSTANT) {
      double most = fact.lo > INT32_MAX ? INT32_MAX : fact.lo;
      int32_t value = most > INT32_MIN ? (int32_t)most : most == most ? INT32_MIN : 0;
      return f64_constant(l, value);
    }
    /* NaN passes both tests and then becomes 0. */
    uint32_t most = f64_constant(l, INT32_MAX), least = f64_constant(l, INT32_MIN);
    uint32_t value = f64_select(l, GREATER, x, most, most, x);
    value = f64_select(l, LESS, value, least, least, value);
    return EMIT(CONVERT, F64, 3, EMIT(CONVERT, I32, 10, value));
  }
  case NUMERIC_FLOAT_BITS:
    return EMIT(CONVERT, F64, 3, EMIT(BITS, I32, EMIT(CONVERT, F32, 8, x)));
  case NUMERIC_BITS_FLOAT:
    return EMIT(CONVERT, F64, 7, EMIT(BITS, F32, word_bits(l, fact)));
  case NUMERIC_ZEROS: {
    /* The exponent of the exact f64 gives the highest set bit. */
    uint32_t word = word_bits(l, fact);
    uint32_t bits = EMIT(BITS, I64, EMIT(CONVERT, F64, 4, word));
    uint32_t shift = EMIT(CONST, I64, 52, 0);
    uint32_t exponent = EMIT(CONVERT, I32, 0, EMIT(LSHR, I64, bits, shift));
    uint32_t zeros = EMIT(SUB, I32, EMIT(CONST, I32, 1054), exponent);
    uint32_t none = EMIT(COMPARE, BOOL, 0, word, EMIT(CONST, I32, 0));
    uint32_t count = EMIT(SELECT, I32, none, EMIT(CONST, I32, 32), zeros);
    WordFact result = word_fact(&l->ranges, count);
    result.flags |= WORD_EXACT;
    result.possible = 63;
    word_record(&l->ranges, result);
    return EMIT(CONVERT, F64, 3, count);
  }
  case NUMERIC_PRODUCT: {
    uint32_t left = word_bits(l, fact), right = word_bits(l, word_fact(&l->ranges, y));
    return EMIT(CONVERT, F64, 3, EMIT(MUL, I32, left, right));
  }
  case NUMERIC_MINIMUM:
  case NUMERIC_MAXIMUM:
    return numeric_order(l, operation == NUMERIC_MAXIMUM, x, y);
  default:
    zx_error("ZX01 unknown numeric operation %u", operation);
  }
}

#endif
