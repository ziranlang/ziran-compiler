#ifndef ZIRAN_COMPILER_NUMERIC_H
#define ZIRAN_COMPILER_NUMERIC_H

/* Operations on Numbers that a frontend names as further selectors of
 * ZX_OP_UNARY and ZX_OP_ARITH. Every operand is a Number already.
 * codegen/numeric.h writes them as typed operations, so no image holds one. */
enum {
  NUMERIC = 64,
  NUMERIC_FLOOR = NUMERIC,
  NUMERIC_CEIL,
  NUMERIC_TRUNC,
  NUMERIC_SQRT,
  NUMERIC_ABS,
  NUMERIC_ROUND, /* To the nearest integer, a half upwards. */
  NUMERIC_SIGN,
  NUMERIC_FLOAT,      /* To the nearest binary32 value. */
  NUMERIC_INTEGER,    /* The nearest int towards 0, and 0 for NaN, as Java casts. */
  NUMERIC_FLOAT_BITS, /* The bits of a binary32 value as an int, */
  NUMERIC_BITS_FLOAT, /* and the value of such bits. */
  NUMERIC_ZEROS,      /* The leading zeros of the low 32 bits. */
  NUMERIC_BINARY,
  NUMERIC_PRODUCT = NUMERIC_BINARY, /* The low 32 bits of a product, signed. */
  NUMERIC_MINIMUM,
  NUMERIC_MAXIMUM
};

#endif
