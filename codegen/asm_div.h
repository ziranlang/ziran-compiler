#ifndef ZIRAN_ASM_DIV_H
#define ZIRAN_ASM_DIV_H

/* One continuation for narrow DIV. Wide DIV also needs a dispatch, a
 * single-word fast path and a loop for a nonzero upper half. */
static inline unsigned asm_div_blocks(const ZiranAsmStep64 *s) {
  return s->width == 64 ? 4 : 1;
}

static inline void asm_divide(const AsmWord *w, const ZiranAsmStep64 *s,
                              uint32_t *state, uint32_t trap) {
  IrBuilder *b = w->builder;
  unsigned width = s->width, high = width == 8 ? 16 : 2;
  uint32_t x = asm_slice(w, state[asm_slot(s->reg)], s->reg, width);
  uint32_t lo = asm_slice(w, state[0], 0, width);
  uint32_t hi = asm_slice(w, state[asm_slot(high)], high, width);
  uint32_t start = b->next;
  /* The quotient fits exactly when hi < divisor. This also rejects zero. */
  ir_transfer(b, asm_compare(w, 6, hi, x), (IrEdge){start, 0, NULL},
              (IrEdge){trap, 0, NULL});
  ir_position(b, start);
  if (width < 64) {
    uint32_t top = asm_binary(w, ZX01_SHL, hi, asm_literal(w, width));
    uint32_t full = asm_binary(w, ZX01_BOR, top, lo);
    uint32_t q = asm_binary(w, ZX01_UDIV, full, x);
    uint32_t r = asm_binary(w, ZX01_UREM, full, x);
    state[0] = asm_merge(w, state[0], q, 0, width);
    state[asm_slot(high)] = asm_merge(w, state[asm_slot(high)], r, high, width);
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
  state[0] = ir_position(b, start + 3);
  state[2] = state[0] + 1;
}
#endif
