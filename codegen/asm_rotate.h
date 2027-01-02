#ifndef ZIRAN_ASM_ROTATE_H
#define ZIRAN_ASM_ROTATE_H

static inline int asm_is_rotate(unsigned op) {
  return op >= ZIRAN_ASM_ROL && op <= ZIRAN_ASM_RCR;
}

/* ROL/ROR replace only CF and (for one bit) OF. Combined predicates
 * also depend on the preserved zero and sign flags. CL can be zero. */
static inline uint32_t asm_rotate_live(const ZiranAsmStep64 *s, uint32_t out) {
  int fixed = s->reg & ZIRAN_ASM_IMMEDIATE;
  if (fixed && !s->operand) {
    return out;
  }
  uint32_t flags = out >> 16;
  if (!fixed) {
    out |= asm_bit(1);
  } else {
    out &= ~UINT32_C(0x00cc0000);
    if (s->operand == 1) {
      out &= ~UINT32_C(0xf0030000);
    }
  }
  if (s->op >= ZIRAN_ASM_RCL) {
    out |= asm_bit(18);
  }
  if (flags & 0xc0) {
    out |= asm_bit(20);
  }
  if (!fixed || s->operand == 1) {
    if (flags & 0xf000) {
      out |= asm_bit(24);
    }
    if (flags & 0xc000) {
      out |= asm_bit(20);
    }
  }
  return out;
}

static inline void asm_rotate(const AsmWord *w, const ZiranAsmStep64 *s,
                              uint32_t *state, unsigned live) {
  IrBuilder *b = w->builder;
  unsigned width = s->width, dst = s->reg & 31, reg = asm_slot(dst);
  int right = s->op == ZIRAN_ASM_ROR || s->op == ZIRAN_ASM_RCR;
  int through = s->op >= ZIRAN_ASM_RCL, fixed = s->reg & ZIRAN_ASM_IMMEDIATE;
  uint32_t old = state[reg], x = asm_slice(w, old, dst, width);
  if (fixed && !s->operand) {
    state[reg] = asm_merge(w, old, x, dst, width);
    return;
  }
  uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1),
           bits = asm_literal(w, width);
  uint32_t count =
      fixed ? asm_literal(w, s->operand)
            : asm_binary(w, ZX01_BAND, state[1], asm_literal(w, width == 64 ? 63 : 31));
  uint32_t n = count;
  if (width < 32) {
    n = through ? asm_binary(w, ZX01_UREM, count, asm_literal(w, width + 1))
                : asm_binary(w, ZX01_BAND, count, asm_literal(w, width - 1));
  }
  uint32_t empty = asm_compare(w, 0, n, zero);
  /* Keep speculative shifts in range on zero counts. Rotate through
   * carry with two shifts so the 65-bit ring needs no wider IR type. */
  uint32_t k = asm_choose(b, w->type, empty, one, n);
  uint32_t back = asm_binary(w, ZX01_SUB, bits, k);
  unsigned forward = right ? ZX01_LSHR : ZX01_SHL,
           reverse = right ? ZX01_SHL : ZX01_LSHR;
  uint32_t first = asm_binary(w, forward, x, k), last = asm_binary(w, reverse, x, back);
  uint32_t prev = asm_binary(w, ZX01_SUB, k, one);
  if (through) {
    uint32_t cf = asm_choose(b, w->type, state[18], one, zero);
    last = asm_binary(w, reverse, last, one);
    last =
        asm_binary(w, ZX01_BOR, last, asm_binary(w, ZX01_SHL, cf, right ? back : prev));
  }
  uint32_t r = asm_slice(w, asm_binary(w, ZX01_BOR, first, last), 0, width);
  r = asm_choose(b, w->type, empty, x, r);
  state[reg] = asm_merge(w, old, r, dst, width);
  if (!(live & 0xf0cf)) {
    return;
  }
  uint32_t carry;
  if (through) {
    uint32_t bit = asm_binary(w, ZX01_LSHR, x, right ? prev : back);
    carry = asm_compare(w, 1, asm_binary(w, ZX01_BAND, bit, one), zero);
  } else {
    uint32_t bit = right ? asm_literal(w, UINT64_C(1) << (width - 1)) : one;
    carry = asm_compare(w, 1, asm_binary(w, ZX01_BAND, r, bit), zero);
  }
  uint32_t sign = asm_literal(w, UINT64_C(1) << (width - 1));
  uint32_t change = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_XOR, r, x), sign);
  uint32_t overflow = asm_compare(w, 1, change, zero);
  uint32_t moving =
      through ? asm_compare(w, 1, n, zero) : asm_compare(w, 1, count, zero);
  if (through) {
    carry = asm_choose(b, ZX01_BOOL, moving, carry, state[18]);
  }
  uint32_t single = asm_compare(w, 0, count, one);
  for (unsigned cc = 0; cc < 16; cc++) {
    if (!(live & 0xf0cf & asm_bit(cc))) {
      continue;
    }
    int use_cf = cc == 2 || cc == 3 || cc == 6 || cc == 7;
    if (!use_cf && fixed && s->operand != 1) {
      continue;
    }
    uint32_t v = use_cf ? carry : overflow;
    if (cc >= 12) {
      v = asm_choose(b, ZX01_BOOL, state[24], ir_append(b, ZX01_NOT, ZX01_BOOL, &v, 1),
                     v);
    }
    if ((cc >> 1) == 3 || cc >= 14) {
      v = asm_choose(b, ZX01_BOOL, state[20], state[20], v);
    }
    if (cc & 1) {
      v = ir_append(b, ZX01_NOT, ZX01_BOOL, &v, 1);
    }
    if (!fixed) {
      v = asm_choose(b, ZX01_BOOL, use_cf ? moving : single, v, state[16 + cc]);
    }
    state[16 + cc] = v;
  }
}
#endif
