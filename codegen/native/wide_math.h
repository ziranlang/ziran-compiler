#ifndef ZIRAN_NATIVE_WIDE_MATH_H
#define ZIRAN_NATIVE_WIDE_MATH_H

/* Included by llvm.c. Portable code makes the high word of a 64-bit product from four
 * products of halves, and a carry from the sign bits of the operands. Processors have
 * an instruction for each. This finds the exact expressions in the values of a typed
 * body and emits the short form in place of their last operation. */

enum {
  WIDE_UNKNOWN,
  WIDE_CONST,
  WIDE_BIT /* 0 or 1 */
};

/* How an i64 value was made: an operation of ops01.h plus WIDE_OP, or one of the
 * above. K is the constant, or the constant count of a shift. An i32 value is only
 * known as a constant. */
struct WideValue {
  uint32_t kind, a, b;
  uint64_t k;
};

enum { WIDE_OP = 16 };

static const WideValue *wide_value(const TypedEmitter *t, uint32_t v) {
  static const WideValue unknown;
  return v < t->wide_count ? t->wide + v : &unknown;
}

static void wide_note(TypedEmitter *t, uint32_t v, WideValue value) {
  if (v >= t->wide_count) {
    uint32_t count = v + 1 > t->wide_count * 2 ? v + 64 : t->wide_count * 2;
    WideValue *grown = realloc(t->wide, count * sizeof *grown);
    if (!grown) {
      zx_error("out of memory");
    }
    memset(grown + t->wide_count, 0, (count - t->wide_count) * sizeof *grown);
    t->wide = grown;
    t->wide_count = count;
  }
  t->wide[v] = value;
}

static int wide_constant(const TypedEmitter *t, uint32_t v, uint64_t k) {
  const WideValue *w = wide_value(t, v);
  return w->kind == WIDE_CONST && w->k == k;
}

/* The operands of V when it is OP, in the order SWAP. */
static int wide_operands(const TypedEmitter *t, uint32_t v, uint32_t op, int swap,
                         uint32_t *a, uint32_t *b) {
  const WideValue *w = wide_value(t, v);
  if (w->kind != WIDE_OP + op) {
    return 0;
  }
  *a = swap ? w->b : w->a;
  *b = swap ? w->a : w->b;
  return 1;
}

static int wide_shift(const TypedEmitter *t, uint32_t v, uint64_t count, uint32_t *of) {
  const WideValue *w = wide_value(t, v);
  *of = w->a;
  return w->kind == WIDE_OP + ZX01_LSHR && w->k == count;
}

/* V is the other operand of OP with the constant K. */
static int wide_with(const TypedEmitter *t, uint32_t v, uint32_t op, uint64_t k,
                     uint32_t *of) {
  uint32_t b;
  for (int swap = 0; swap < 2; swap++) {
    if (wide_operands(t, v, op, swap, of, &b) && wide_constant(t, b, k)) {
      return 1;
    }
  }
  return 0;
}

/* The low half of X or, with HIGH, the high one. */
static int wide_half(const TypedEmitter *t, uint32_t v, int high, uint32_t x) {
  uint32_t of;
  return (high ? wide_shift(t, v, 32, &of)
               : wide_with(t, v, ZX01_BAND, UINT32_MAX, &of)) &&
         of == x;
}

static int wide_product(const TypedEmitter *t, uint32_t v, uint32_t x, int xh,
                        uint32_t y, int yh) {
  uint32_t a, b;
  for (int swap = 0; swap < 2; swap++) {
    if (wide_operands(t, v, ZX01_MUL, swap, &a, &b) && wide_half(t, a, xh, x) &&
        wide_half(t, b, yh, y)) {
      return 1;
    }
  }
  return 0;
}

/* MIDDLE = x1 * y0 + (x0 * y0 >> 32) */
static int wide_middle(const TypedEmitter *t, uint32_t middle, uint32_t x, uint32_t y) {
  uint32_t a, b, low;
  for (int swap = 0; swap < 2; swap++) {
    if (wide_operands(t, middle, ZX01_ADD, swap, &a, &b) &&
        wide_product(t, a, x, 1, y, 0) && wide_shift(t, b, 32, &low) &&
        wide_product(t, low, x, 0, y, 0)) {
      return 1;
    }
  }
  return 0;
}

/* V = x1 * y1 + (middle >> 32) + (((middle & 0xffffffff) + x0 * y1) >> 32) */
static int wide_high(const TypedEmitter *t, uint32_t v, uint32_t *x, uint32_t *y) {
  uint32_t sum, carried, high, middle, low, a, b, again;
  for (int order = 0; order < 8; order++) {
    if (!wide_operands(t, v, ZX01_ADD, order & 1, &sum, &carried) ||
        !wide_operands(t, sum, ZX01_ADD, order >> 1 & 1, &high, &middle) ||
        !wide_shift(t, middle, 32, &middle) || !wide_shift(t, carried, 32, &carried) ||
        !wide_operands(t, carried, ZX01_ADD, order >> 2 & 1, &low, &again) ||
        !wide_with(t, low, ZX01_BAND, UINT32_MAX, &low) || low != middle ||
        !wide_operands(t, high, ZX01_MUL, 0, &a, &b) || !wide_shift(t, a, 32, x) ||
        !wide_shift(t, b, 32, y)) {
      continue;
    }
    for (int swap = 0; swap < 2; swap++) {
      if (wide_middle(t, middle, *x, *y) && wide_product(t, again, *x, 0, *y, 1)) {
        return 1;
      }
      uint32_t other = *x;
      *x = *y;
      *y = other;
    }
  }
  return 0;
}

static int wide_bit(const TypedEmitter *t, uint32_t v) {
  const WideValue *w = wide_value(t, v);
  uint32_t of;
  return w->kind == WIDE_BIT || (w->kind == WIDE_CONST && w->k <= 1) ||
         wide_shift(t, v, 63, &of) || wide_with(t, v, ZX01_BAND, 1, &of);
}

/* V = ((x & y) | ((x | y) & ~s)) >> 63 where s = x + y + bit. Then the first sum is
 * PART and S is the whole. */
static int wide_carry(const TypedEmitter *t, uint32_t v, uint32_t *x, uint32_t *part,
                      uint32_t *s) {
  uint32_t either, both, mixed, y, a, b, any, bit;
  if (!wide_shift(t, v, 63, &either)) {
    return 0;
  }
  for (int order = 0; order < 8; order++) {
    if (wide_operands(t, either, ZX01_BOR, order & 1, &both, &mixed) &&
        wide_operands(t, both, ZX01_BAND, 0, x, &y) &&
        wide_operands(t, mixed, ZX01_BAND, order >> 1 & 1, &any, s) &&
        wide_with(t, *s, ZX01_XOR, UINT64_MAX, s) &&
        wide_operands(t, any, ZX01_BOR, 0, &a, &b) &&
        ((a == *x && b == y) || (a == y && b == *x)) &&
        wide_operands(t, *s, ZX01_ADD, order >> 2 & 1, part, &bit) &&
        wide_bit(t, bit) && wide_operands(t, *part, ZX01_ADD, 0, &a, &b) &&
        ((a == *x && b == y) || (a == y && b == *x))) {
      return 1;
    }
  }
  return 0;
}

/* V = ((~x & y) | (~(x ^ y) & d)) >> 63 where d = x - y - bit and PART = x - y. */
static int wide_borrow(const TypedEmitter *t, uint32_t v, uint32_t *x, uint32_t *y,
                       uint32_t *part, uint32_t *bit) {
  uint32_t either, left, right, not_x, same, a, b, d;
  if (!wide_shift(t, v, 63, &either)) {
    return 0;
  }
  for (int order = 0; order < 8; order++) {
    if (wide_operands(t, either, ZX01_BOR, order & 1, &left, &right) &&
        wide_operands(t, left, ZX01_BAND, order >> 1 & 1, &not_x, y) &&
        wide_with(t, not_x, ZX01_XOR, UINT64_MAX, x) &&
        wide_operands(t, right, ZX01_BAND, order >> 2 & 1, &same, &d) &&
        wide_with(t, same, ZX01_XOR, UINT64_MAX, &same) &&
        wide_operands(t, same, ZX01_XOR, 0, &a, &b) &&
        ((a == *x && b == *y) || (a == *y && b == *x)) &&
        wide_operands(t, d, ZX01_SUB, 0, part, bit) && wide_bit(t, *bit) &&
        wide_operands(t, *part, ZX01_SUB, 0, &a, &b) && a == *x && b == *y) {
      return 1;
    }
  }
  return 0;
}

/* Record the i64 value V = X OP Y, and return the value that stands for it. */
static uint32_t wide_operation(TypedEmitter *t, uint32_t op, uint32_t x, uint32_t y,
                               uint32_t v) {
  WideValue value = {.kind = WIDE_OP + op, .a = x, .b = y};
  if (op == ZX01_LSHR) {
    if (wide_value(t, y)->kind != WIDE_CONST) {
      return v;
    }
    value.k = wide_value(t, y)->k & 63;
  } else if (op != ZX01_ADD && op != ZX01_SUB && op != ZX01_MUL && op != ZX01_BAND &&
             op != ZX01_BOR && op != ZX01_XOR) {
    return v;
  }
  wide_note(t, v, value);
  uint32_t a, b, part, bit;
  if (op == ZX01_ADD && wide_high(t, v, &a, &b)) {
    uint32_t n = t->next;
    t->next += 5;
    typed_printf(t->out,
                 "  %%t%u = zext i64 %%t%u to i128\n  %%t%u = zext i64 %%t%u to i128\n"
                 "  %%t%u = mul nuw i128 %%t%u, %%t%u\n  %%t%u = lshr i128 %%t%u, 64\n"
                 "  %%t%u = trunc i128 %%t%u to i64\n",
                 n, a, n + 1, b, n + 2, n, n + 1, n + 3, n + 2, n + 4, n + 3);
    return n + 4;
  }
  int carry = op == ZX01_LSHR && wide_carry(t, v, &a, &part, &b);
  if (carry || (op == ZX01_LSHR && wide_borrow(t, v, &a, &b, &part, &bit))) {
    /* A sum below an operand has wrapped, and so has a difference of a larger one. */
    uint32_t n = t->next;
    t->next += 4;
    typed_printf(t->out,
                 "  %%t%u = icmp ult i64 %%t%u, %%t%u\n"
                 "  %%t%u = icmp ult i64 %%t%u, %%t%u\n"
                 "  %%t%u = or i1 %%t%u, %%t%u\n  %%t%u = zext i1 %%t%u to i64\n",
                 n, carry ? part : a, carry ? a : b, n + 1, carry ? b : part,
                 carry ? part : bit, n + 2, n, n + 1, n + 3, n + 2);
    wide_note(t, n + 3, (WideValue){.kind = WIDE_BIT});
    return n + 3;
  }
  return v;
}

#endif
