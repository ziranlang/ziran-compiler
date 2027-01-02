#ifndef ZIRAN_ASM_PRODUCT_H
#define ZIRAN_ASM_PRODUCT_H

/* Form the high word from four half-word products. Accumulate the two
 * middle terms separately so neither intermediate needs a 65th bit. */
static inline uint32_t asm_upper_product(const AsmWord *w, uint32_t x, uint32_t y) {
  uint32_t shift = asm_literal(w, 32);
  uint32_t a = asm_slice(w, x, 0, 32), b = asm_binary(w, ZX01_LSHR, x, shift);
  uint32_t c = asm_slice(w, y, 0, 32), d = asm_binary(w, ZX01_LSHR, y, shift);
  uint32_t carry = asm_binary(w, ZX01_LSHR, asm_binary(w, ZX01_MUL, a, c), shift);
  uint32_t first = asm_binary(w, ZX01_ADD, asm_binary(w, ZX01_MUL, b, c), carry);
  uint32_t second = asm_binary(w, ZX01_ADD, asm_binary(w, ZX01_MUL, a, d),
                               asm_slice(w, first, 0, 32));
  uint32_t hi = asm_binary(w, ZX01_ADD, asm_binary(w, ZX01_MUL, b, d),
                           asm_binary(w, ZX01_LSHR, first, shift));
  return asm_binary(w, ZX01_ADD, hi, asm_binary(w, ZX01_LSHR, second, shift));
}

static inline uint32_t asm_signed_upper_product(const AsmWord *w, uint32_t x,
                                                uint32_t y, uint32_t hi,
                                                unsigned width) {
  /* Sign extension subtracts the opposite factor from the high word. */
  hi = asm_binary(w, ZX01_SUB, hi,
                  asm_binary(w, ZX01_BAND, asm_div_sign(w, x, width), y));
  hi = asm_binary(w, ZX01_SUB, hi,
                  asm_binary(w, ZX01_BAND, asm_div_sign(w, y, width), x));
  return asm_slice(w, hi, 0, width);
}

static inline void asm_product(const AsmWord *w, const ZiranAsmStep64 *s,
                               uint32_t *state, unsigned live) {
  unsigned width = s->width, high = width == 8 ? 16 : 2;
  uint32_t x = asm_slice(w, state[0], 0, width),
           y = asm_slice(w, state[asm_slot(s->reg)], s->reg, width);
  uint32_t product = asm_binary(w, ZX01_MUL, x, y);
  uint32_t lo = asm_slice(w, product, 0, width);
  uint32_t hi = width == 64 ? asm_upper_product(w, x, y)
                            : asm_binary(w, ZX01_LSHR, product, asm_literal(w, width));
  if (s->condition) {
    hi = asm_signed_upper_product(w, x, y, hi, width);
  }
  if (live) {
    uint32_t expected = s->condition
                            ? asm_slice(w, asm_div_sign(w, lo, width), 0, width)
                            : asm_literal(w, 0);
    if (live & 5) {
      state[16] = state[18] = asm_compare(w, 1, hi, expected);
    }
    if (live & 10) {
      state[17] = state[19] = asm_compare(w, 0, hi, expected);
    }
  }
  state[0] = asm_merge(w, state[0], lo, 0, width);
  state[asm_slot(high)] = asm_merge(w, state[asm_slot(high)], hi, high, width);
}
#endif
