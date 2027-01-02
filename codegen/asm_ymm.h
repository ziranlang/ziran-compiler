#ifndef ZIRAN_ASM_YMM_H
#define ZIRAN_ASM_YMM_H

static inline uint32_t asm_widen_float(IrBuilder *b, uint32_t bits) {
  uint32_t x = ir_append(b, ZX01_BITS, ZX01_F32, &bits, 1);
  return ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){7, x}, 2);
}

static inline uint32_t asm_narrow_float(IrBuilder *b, uint32_t x) {
  uint32_t val = ir_append(b, ZX01_CONVERT, ZX01_F32, (uint32_t[]){8, x}, 2);
  return ir_append(b, ZX01_BITS, ZX01_I32, &val, 1);
}

/* A binary32 product is exact in binary64. TwoSum recovers the residual
 * of the addition. Round an inexact even sum to odd before narrowing, so
 * a tiny addend can still break a binary32 midpoint tie in either direction. */
static inline uint32_t asm_fma_ps(const AsmWord *w, uint32_t x, uint32_t y,
                                  uint32_t z) {
  IrBuilder *b = w->builder;
  AsmWord f = {b, ZX01_F64, 64};
  uint32_t p = asm_binary(&f, ZX01_MUL, asm_widen_float(b, x), asm_widen_float(b, y));
  uint32_t a = asm_widen_float(b, z), sum = asm_binary(&f, ZX01_ADD, p, a);
  uint32_t v = asm_binary(&f, ZX01_SUB, sum, p);
  uint32_t err = asm_binary(
      &f, ZX01_ADD, asm_binary(&f, ZX01_SUB, p, asm_binary(&f, ZX01_SUB, sum, v)),
      asm_binary(&f, ZX01_SUB, a, v));
  uint32_t bits = ir_append(b, ZX01_BITS, ZX01_I64, &sum, 1);
  uint32_t one = asm_literal(w, 1), minus = asm_literal(w, UINT64_MAX),
           zero = asm_literal(&f, 0);
  uint32_t positive = asm_compare(&f, 12, sum, zero);
  uint32_t up = asm_choose(b, ZX01_I64, positive, one, minus);
  uint32_t down = asm_choose(b, ZX01_I64, positive, minus, one);
  uint32_t delta = asm_choose(
      b, ZX01_I64, asm_compare(&f, 12, err, zero), up,
      asm_choose(b, ZX01_I64, asm_compare(&f, 10, err, zero), down, asm_literal(w, 0)));
  uint32_t even =
      asm_compare(w, 0, asm_binary(w, ZX01_BAND, bits, one), asm_literal(w, 0));
  bits = asm_choose(b, ZX01_I64, even, asm_binary(w, ZX01_ADD, bits, delta), bits);
  return asm_narrow_float(b, ir_append(b, ZX01_BITS, ZX01_F64, &bits, 1));
}

static inline uint32_t asm_ymm_lane(const AsmWord *w, unsigned kind, unsigned imm,
                                    uint32_t x, uint32_t y) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  switch (kind) {
  case ZIRAN_XMM_COPY:
    return y;
  case ZIRAN_XMM_XOR:
    return asm_binary(&u, ZX01_XOR, x, y);
  case ZIRAN_XMM_AND:
    return asm_binary(&u, ZX01_BAND, x, y);
  case ZIRAN_XMM_OR:
    return asm_binary(&u, ZX01_BOR, x, y);
  case ZIRAN_XMM_PADDD:
    return asm_binary(&u, ZX01_ADD, x, y);
  case ZIRAN_XMM_PSUBD:
    return asm_binary(&u, ZX01_SUB, x, y);
  case ZIRAN_XMM_PSLLD:
  case ZIRAN_XMM_PSRLD:
    return imm >= 32 ? asm_literal(&u, 0)
                     : asm_binary(&u, kind == ZIRAN_XMM_PSLLD ? ZX01_SHL : ZX01_LSHR, y,
                                  asm_literal(&u, imm));
  case ZIRAN_YMM_ROUND: {
    AsmWord f = {b, ZX01_F64, 64};
    uint32_t a = asm_widen_float(b, y), r = asm_fp_round(w, &f, a);
    if (imm & 1) {
      uint32_t one = asm_literal(&f, UINT64_C(0x3ff0000000000000));
      r = asm_fp_select(&f, 12, r, a, asm_binary(&f, ZX01_SUB, r, one), r);
    }
    return asm_narrow_float(b, r);
  }
  default:
    return asm_ps_lane(w, kind, x, y);
  }
}

static inline void asm_ymm(const AsmWord *w, uint32_t base, uint32_t *state,
                           const ZiranAsmStep64 *s, const AsmMemory *memory,
                           uint32_t stack) {
  IrBuilder *b = w->builder;
  unsigned kind = s->condition;
  if (kind == ZIRAN_XMM_LOAD || kind == ZIRAN_XMM_STORE) {
    asm_packed_memory(w, base, state, s, memory, stack, UINT32_MAX);
    return;
  }
  /* Every supported operation is lane-local. Read all inputs to a lane
   * before writing it, including the accumulator for fused operations. */
  for (unsigned i = 0; i < 8; ++i) {
    unsigned bank = (i / 4) * ASM_VECTOR_BANK, off = 4 * (i % 4);
    unsigned left = bank + (s->operand & 255), right = bank + ((s->operand >> 8) & 255),
             dst = bank + s->reg;
    uint32_t x = asm_xmm_read(b, base, left, off, 32);
    uint32_t y = left == right ? x : asm_xmm_read(b, base, right, off, 32), r;
    if (kind == ZIRAN_YMM_FMA213 || kind == ZIRAN_YMM_FMA231) {
      uint32_t acc = asm_xmm_read(b, base, dst, off, 32);
      r = kind == ZIRAN_YMM_FMA213 ? asm_fma_ps(w, x, acc, y)
                                   : asm_fma_ps(w, x, y, acc);
    } else {
      r = asm_ymm_lane(w, kind, (s->operand >> 16) & 255, x, y);
    }
    asm_xmm_write(b, base, dst, off, 32, r);
  }
}
#endif
