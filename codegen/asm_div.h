#ifndef ZIRAN_ASM_DIV_H
#define ZIRAN_ASM_DIV_H

/* One continuation for narrow DIV. Wide DIV also needs a dispatch, a
 * single-word fast path and a loop for a nonzero upper half. */
static inline unsigned asm_div_blocks(const ZiranAsmStep64 *s) {
  return (s->width == 64 ? 4 : 1) + !!s->condition;
}

static inline void asm_unsigned_divide(const AsmWord *w, unsigned width, uint32_t lo,
                                       uint32_t hi, uint32_t x, uint32_t trap,
                                       uint32_t result[2]) {
  IrBuilder *b = w->builder;
  uint32_t start = b->next;
  /* The quotient fits exactly when hi < divisor. This also rejects zero. */
  ir_transfer(b, asm_compare(w, 6, hi, x), (IrEdge){start, 0, NULL},
              (IrEdge){trap, 0, NULL});
  ir_position(b, start);
  if (width < 64) {
    uint32_t top = asm_binary(w, ZX01_SHL, hi, asm_literal(w, width));
    uint32_t full = asm_binary(w, ZX01_BOR, top, lo);
    result[0] = asm_binary(w, ZX01_UDIV, full, x);
    result[1] = asm_binary(w, ZX01_UREM, full, x);
    return;
  }
  uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1), top = asm_literal(w, 63);
  uint32_t init[] = {lo, hi, asm_literal(w, 64)};
  ir_transfer(b, asm_compare(w, 0, hi, zero), (IrEdge){start + 1, 0, NULL},
              (IrEdge){start + 2, 3, init});
  ir_position(b, start + 1);
  uint32_t fast[] = {asm_binary(w, ZX01_UDIV, lo, x), asm_binary(w, ZX01_UREM, lo, x)};
  ir_transfer(b, UINT32_MAX, (IrEdge){start + 3, 2, fast}, (IrEdge){0});
  /* Shift in one bit at a time. The old high bit represents the carry
   * beyond 64 bits, in which case subtraction is always required. */
  uint32_t q = ir_position(b, start + 2), r = q + 1, remaining = q + 2;
  uint32_t carry = asm_compare(w, 2, r, zero);
  uint32_t bit = asm_binary(w, ZX01_LSHR, q, top);
  uint32_t shifted = asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_SHL, r, one), bit);
  uint32_t ge = asm_compare(w, 9, shifted, x);
  uint32_t take =
      ir_append(b, ZX01_SELECT, ZX01_BOOL, (uint32_t[]){carry, carry, ge}, 3);
  uint32_t reduced = asm_binary(w, ZX01_SUB, shifted, x);
  uint32_t digit = ir_append(b, ZX01_SELECT, w->type, (uint32_t[]){take, one, zero}, 3);
  uint32_t next[] = {
      asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_SHL, q, one), digit),
      ir_append(b, ZX01_SELECT, w->type, (uint32_t[]){take, reduced, shifted}, 3),
      asm_binary(w, ZX01_SUB, remaining, one)};
  ir_transfer(b, asm_compare(w, 1, next[2], zero), (IrEdge){start + 2, 3, next},
              (IrEdge){start + 3, 2, next});
  result[0] = ir_position(b, start + 3);
  result[1] = result[0] + 1;
}

static inline uint32_t asm_div_sign(const AsmWord *w, uint32_t x, unsigned width) {
  return asm_binary(w, ZX01_SUB, asm_literal(w, 0),
                    asm_binary(w, ZX01_LSHR, x, asm_literal(w, width - 1)));
}

static inline uint32_t asm_div_negate(const AsmWord *w, uint32_t x, uint32_t mask,
                                      unsigned width) {
  return asm_slice(w, asm_binary(w, ZX01_SUB, asm_binary(w, ZX01_XOR, x, mask), mask),
                   0, width);
}

static inline void asm_divide(const AsmWord *w, const ZiranAsmStep64 *s,
                              uint32_t *state, uint32_t trap) {
  IrBuilder *b = w->builder;
  unsigned width = s->width, high = width == 8 ? 16 : 2;
  uint32_t x = asm_slice(w, state[asm_slot(s->reg)], s->reg, width);
  uint32_t lo = asm_slice(w, state[0], 0, width);
  uint32_t hi = asm_slice(w, state[asm_slot(high)], high, width);
  uint32_t dividend = 0, quotient = 0, result[2];
  if (s->condition) {
    dividend = asm_div_sign(w, hi, width);
    uint32_t divisor = asm_div_sign(w, x, width);
    quotient = asm_binary(w, ZX01_XOR, dividend, divisor);
    x = asm_div_negate(w, x, divisor, width);
    /* Negate the double-width dividend, propagating carry only when the
     * low word was zero. No signed host arithmetic, even for INT_MIN. */
    uint32_t carry = ir_append(b, ZX01_SELECT, w->type,
                               (uint32_t[]){asm_compare(w, 0, lo, asm_literal(w, 0)),
                                            dividend, asm_literal(w, 0)},
                               3);
    hi = asm_slice(
        w, asm_binary(w, ZX01_SUB, asm_binary(w, ZX01_XOR, hi, dividend), carry), 0,
        width);
    lo = asm_div_negate(w, lo, dividend, width);
  }
  asm_unsigned_divide(w, width, lo, hi, x, trap, result);
  if (s->condition) {
    uint32_t limit = asm_binary(
        w, ZX01_SUB, asm_literal(w, (UINT64_C(1) << (width - 1)) - 1), quotient);
    uint32_t at = b->next;
    ir_transfer(b, asm_compare(w, 7, result[0], limit), (IrEdge){at, 0, NULL},
                (IrEdge){trap, 0, NULL});
    ir_position(b, at);
    result[0] = asm_div_negate(w, result[0], quotient, width);
    result[1] = asm_div_negate(w, result[1], dividend, width);
  }
  state[0] = asm_merge(w, state[0], result[0], 0, width);
  state[asm_slot(high)] = asm_merge(w, state[asm_slot(high)], result[1], high, width);
}
#endif
