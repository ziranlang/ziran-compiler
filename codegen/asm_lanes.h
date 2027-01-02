#ifndef ZIRAN_ASM_LANES_H
#define ZIRAN_ASM_LANES_H

/* Clamp signed dwords before narrowing. The two inputs can name the same
 * register, so callers read every lane before writing any result. */
static inline uint32_t asm_sat_i16(const AsmWord *u, uint32_t x) {
  uint32_t lo = asm_literal(u, 0xffff8000), hi = asm_literal(u, 32767);
  x = asm_choose(u->builder, ZX01_I32, asm_compare(u, 2, x, lo), lo, x);
  x = asm_choose(u->builder, ZX01_I32, asm_compare(u, 4, x, hi), hi, x);
  return asm_binary(u, ZX01_BAND, x, asm_literal(u, 65535));
}

/* Interleave the low halves by spreading each field into alternate slots. */
static inline uint32_t asm_interleave(const AsmWord *u, uint32_t x, uint32_t y,
                                      unsigned bits) {
  uint32_t mask = asm_literal(u, asm_mask(bits)), result = asm_literal(u, 0);
  for (unsigned i = 0; i < 16; i += bits) {
    uint32_t shift = asm_literal(u, i);
    uint32_t a = asm_binary(u, ZX01_BAND, asm_binary(u, ZX01_LSHR, x, shift), mask);
    uint32_t b = asm_binary(u, ZX01_BAND, asm_binary(u, ZX01_LSHR, y, shift), mask);
    uint32_t pair =
        asm_binary(u, ZX01_BOR, a, asm_binary(u, ZX01_SHL, b, asm_literal(u, bits)));
    result = asm_binary(u, ZX01_BOR, result,
                        asm_binary(u, ZX01_SHL, pair, asm_literal(u, 2 * i)));
  }
  return result;
}

static inline uint32_t asm_ps_lane(const AsmWord *w, unsigned kind, uint32_t x,
                                   uint32_t y) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32}, f = {b, ZX01_F32, 32};
  if (kind == ZIRAN_XMM_AND_NOT) {
    return asm_binary(&u, ZX01_BAND,
                      asm_binary(&u, ZX01_XOR, x, asm_literal(&u, UINT32_MAX)), y);
  }
  if (kind == ZIRAN_XMM_INT_PS) {
    y = ir_append(b, ZX01_CONVERT, ZX01_F32, (uint32_t[]){3, y}, 2);
  } else {
    uint32_t a = ir_append(b, ZX01_BITS, ZX01_F32, &x, 1),
             c = ir_append(b, ZX01_BITS, ZX01_F32, &y, 1);
    if (kind == ZIRAN_XMM_TRUNC_PS) {
      return asm_xmm_trunc(&f, c, 0);
    }
    if (kind == ZIRAN_XMM_ROUND_PS) {
      AsmWord d = {b, ZX01_F64, 64};
      c = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){7, c}, 2);
      return asm_xmm_trunc(&d, asm_fp_round(w, &d, c), 0);
    }
    if (kind == ZIRAN_XMM_LT_PS) {
      return asm_choose(b, ZX01_I32, asm_compare(&f, 10, a, c),
                        asm_literal(&u, UINT32_MAX), asm_literal(&u, 0));
    }
    if (kind == ZIRAN_XMM_MIN_PS || kind == ZIRAN_XMM_MAX_PS) {
      return asm_choose(
          b, ZX01_I32, asm_compare(&f, kind == ZIRAN_XMM_MIN_PS ? 10 : 12, a, c), x, y);
    }
    static const unsigned ops[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV};
    if (kind < ZIRAN_XMM_ADD_PS || kind > ZIRAN_XMM_DIV_PS) {
      zx_error("invalid packed arithmetic operation");
    }
    y = asm_binary(&f, ops[kind - ZIRAN_XMM_ADD_PS], a, c);
  }
  return ir_append(b, ZX01_BITS, ZX01_I32, &y, 1);
}

static inline void asm_lanes(const AsmWord *w, uint32_t base, uint32_t source,
                             uint32_t *state, unsigned dst, unsigned src,
                             unsigned kind) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t x[4], y[4], r[4];
  for (unsigned i = 0; i < 4; i++) {
    y[i] = asm_xmm_read(b, source, src, 4 * i, 32);
    if (kind != ZIRAN_XMM_MASK_PS) {
      x[i] = asm_xmm_read(b, base, dst, 4 * i, 32);
    }
  }
  if (kind == ZIRAN_XMM_MASK_PS) {
    uint32_t mask = asm_literal(&u, 0);
    for (unsigned i = 0; i < 4; i++) {
      uint32_t bit = asm_binary(&u, ZX01_LSHR, y[i], asm_literal(&u, 31));
      mask = asm_binary(&u, ZX01_BOR, mask,
                        asm_binary(&u, ZX01_SHL, bit, asm_literal(&u, i)));
    }
    state[dst] = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, mask}, 2);
    return;
  }
  for (unsigned i = 0; i < 4; i++) {
    if (kind == ZIRAN_XMM_PACK_I16) {
      uint32_t *a = (i < 2 ? x : y) + 2 * (i & 1);
      r[i] = asm_binary(
          &u, ZX01_BOR, asm_sat_i16(&u, a[0]),
          asm_binary(&u, ZX01_SHL, asm_sat_i16(&u, a[1]), asm_literal(&u, 16)));
    } else if (kind == ZIRAN_XMM_UNPACK_64) {
      r[i] = (i < 2 ? x : y)[i & 1];
    } else if (kind == ZIRAN_XMM_UNPACK_32) {
      r[i] = (i & 1 ? y : x)[i / 2];
    } else if (kind == ZIRAN_XMM_UNPACK_16 || kind == ZIRAN_XMM_UNPACK_8) {
      uint32_t shift = asm_literal(&u, 16 * (i & 1));
      r[i] = asm_interleave(&u, asm_binary(&u, ZX01_LSHR, x[i / 2], shift),
                            asm_binary(&u, ZX01_LSHR, y[i / 2], shift),
                            kind == ZIRAN_XMM_UNPACK_8 ? 8 : 16);
    } else {
      r[i] = asm_ps_lane(w, kind, x[i], y[i]);
    }
  }
  for (unsigned i = 0; i < 4; i++) {
    asm_xmm_write(b, base, dst, 4 * i, 32, r[i]);
  }
}
#endif
