#ifndef ZIRAN_ASM_SHIFT_H
#define ZIRAN_ASM_SHIFT_H

static inline int asm_is_shift(unsigned op) {
  return op >= ZIRAN_ASM_SHL && op <= ZIRAN_ASM_SAR;
}

static inline void asm_shift(const AsmWord *w, const ZiranAsmStep64 *s, uint32_t *state,
                             unsigned live) {
  unsigned width = s->width, dst = s->reg & 31, reg = asm_slot(dst);
  int fixed = s->reg & ZIRAN_ASM_IMMEDIATE;
  uint32_t old = state[reg], x = asm_slice(w, old, dst, width);
  uint32_t count =
      fixed ? asm_literal(w, s->operand)
            : asm_binary(w, ZX01_BAND, state[1], asm_literal(w, width == 64 ? 63 : 31));
  int left = s->op == ZIRAN_ASM_SHL;
  unsigned code = left ? ZX01_SHL : s->op == ZIRAN_ASM_SAR ? ZX01_ASHR : ZX01_LSHR;
  uint32_t sign = asm_literal(w, UINT64_C(1) << (width - 1));
  if (code == ZX01_ASHR && width < w->bits) {
    x = asm_binary(w, ZX01_SUB, asm_binary(w, ZX01_XOR, x, sign), sign);
  }
  uint32_t r = asm_slice(w, asm_binary(w, code, x, count), 0, width);
  if ((s->condition & ZIRAN_ASM_DOUBLE_SHIFT) && (!fixed || s->operand)) {
    uint32_t other = asm_slice(w, state[s->condition & 15], 0, width);
    uint32_t inverse = asm_binary(w, ZX01_SUB, asm_literal(w, width), count);
    /* At count zero the complementary shift can equal the IR word size.
     * Keep both SELECT arms defined and discard the incoming bits. */
    inverse = asm_binary(w, ZX01_BAND, inverse, asm_literal(w, w->bits - 1));
    uint32_t incoming = asm_binary(w, left ? ZX01_LSHR : ZX01_SHL, other, inverse);
    if (!fixed) {
      uint32_t zero = asm_literal(w, 0);
      incoming =
          ir_append(w->builder, ZX01_SELECT, w->type,
                    (uint32_t[]){asm_compare(w, 0, count, zero), zero, incoming}, 3);
    }
    r = asm_slice(w, asm_binary(w, ZX01_BOR, r, incoming), 0, width);
  }
  state[reg] = asm_merge(w, old, r, dst, width);
  if (!live || (fixed && !s->operand)) {
    return;
  }
  uint32_t zero = asm_literal(w, 0);
  uint32_t keep = fixed ? 0 : asm_compare(w, 0, count, zero);
  /* OF is defined for a one-bit shift. The change in sign implements all
   * three forms. CF is the last bit shifted out. Mask count-1 even when
   * CL is zero because both arms of SELECT are evaluated. */
  uint32_t carry = 0;
  if (live & 0xcc) {
    uint32_t prev = asm_binary(w, ZX01_SUB, count, asm_literal(w, 1));
    prev = asm_binary(w, ZX01_BAND, prev, asm_literal(w, w->bits - 1));
    carry = asm_binary(w, ZX01_BAND, asm_binary(w, code, x, prev),
                       left ? sign : asm_literal(w, 1));
  }
  for (unsigned cc = 0; live; cc++, live >>= 1) {
    if (!(live & 1)) {
      continue;
    }
    uint32_t value;
    if (cc == 10 || cc == 11) {
      value = asm_condition(w, cc, s->op, x, count, r);
    } else {
      uint32_t mask;
      switch (cc >> 1) {
      case 0:
        mask = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_XOR, x, r), sign);
        break;
      case 1:
      case 3:
        mask = carry;
        break;
      case 2:
        mask = r;
        break;
      case 4:
        mask = asm_binary(w, ZX01_BAND, r, sign);
        break;
      default: /* SF xor OF equals the old sign for a unit shift. */
        mask = asm_binary(w, ZX01_BAND, x, sign);
        break;
      }
      value = asm_compare(w, (cc >> 1) == 2 ? cc & 1 : !(cc & 1), mask, zero);
      if ((cc >> 1) == 3 || (cc >> 1) == 7) {
        uint32_t equal = ir_constant(w->builder, ZX01_BOOL, !(cc & 1));
        value = ir_append(w->builder, ZX01_SELECT, ZX01_BOOL,
                          (uint32_t[]){asm_compare(w, 0, r, zero), equal, value}, 3);
      }
    }
    if (!fixed) {
      value = ir_append(w->builder, ZX01_SELECT, ZX01_BOOL,
                        (uint32_t[]){keep, state[16 + cc], value}, 3);
    }
    state[16 + cc] = value;
  }
}
#endif
