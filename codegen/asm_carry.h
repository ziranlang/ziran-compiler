#ifndef ZIRAN_ASM_CARRY_H
#define ZIRAN_ASM_CARRY_H

static inline uint32_t asm_propagate_carry(const AsmWord *w, uint32_t left,
                                           uint32_t right, uint32_t incoming) {
  return asm_choose(w->builder, ZX01_BOOL, asm_compare(w, 0, left, right), incoming,
                    asm_compare(w, 6, left, right));
}

/* Compare the original operands for borrow, or result and first operand
 * for carry. Equality in either comparison propagates the incoming CF.
 * Keeping y unchanged also preserves its sign at the overflow boundary. */
static inline void asm_with_carry(const AsmWord *w, const ZiranAsmStep64 *s,
                                  uint32_t *state, uint32_t y, unsigned flags) {
  IrBuilder *b = w->builder;
  unsigned dst = s->reg & 31, reg = asm_slot(dst), width = s->width;
  int sub = s->op == ZIRAN_ASM_SUB;
  unsigned code = sub ? ZX01_SUB : ZX01_ADD;
  uint32_t old = state[reg], x = asm_slice(w, old, dst, width), incoming = state[18];
  uint32_t zero = asm_literal(w, 0),
           c = asm_choose(b, w->type, incoming, asm_literal(w, 1), zero);
  uint32_t r =
      asm_slice(w, asm_binary(w, code, asm_binary(w, code, x, y), c), 0, width);
  state[reg] = asm_merge(w, old, r, dst, width);
  if (!flags) {
    return;
  }
  uint32_t cf = 0, of = 0, negative = 0, equal = 0;
  if (flags & 0xcc) {
    uint32_t left = sub ? x : r, right = sub ? y : x;
    cf = asm_propagate_carry(w, left, right, incoming);
  }
  if (flags & 0xc0f0) {
    equal = asm_compare(w, 0, r, zero);
  }
  if (flags & 0xf303) {
    uint32_t sign = asm_literal(w, UINT64_C(1) << (width - 1));
    negative = asm_compare(w, 9, r, sign);
    if (flags & 0xf003) {
      uint32_t changed = asm_binary(w, ZX01_XOR, x, r);
      uint32_t other = asm_binary(w, ZX01_XOR, y, sub ? x : r);
      of = asm_compare(w, 9, asm_binary(w, ZX01_BAND, changed, other), sign);
    }
  }
  for (unsigned j = 0; j < 16; j += 2) {
    if (!(flags & (3u << j))) {
      continue;
    }
    uint32_t v;
    switch (j) {
    case 0:
      v = of;
      break;
    case 2:
      v = cf;
      break;
    case 4:
      v = equal;
      break;
    case 6:
      v = asm_choose(b, ZX01_BOOL, cf, cf, equal);
      break;
    case 8:
      v = negative;
      break;
    case 10:
      v = asm_condition(w, 10, s->op, x, y, r);
      break;
    default:
      v = asm_choose(b, ZX01_BOOL, negative, ir_append(b, ZX01_NOT, ZX01_BOOL, &of, 1),
                     of);
      if (j == 14) {
        v = asm_choose(b, ZX01_BOOL, equal, equal, v);
      }
    }
    if (flags & asm_bit(j)) {
      state[16 + j] = v;
    }
    if (flags & asm_bit(j + 1)) {
      state[17 + j] = ir_append(b, ZX01_NOT, ZX01_BOOL, &v, 1);
    }
  }
}
#endif
