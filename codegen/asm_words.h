#ifndef ZIRAN_ASM_WORDS_H
#define ZIRAN_ASM_WORDS_H

static inline uint32_t asm_lane_load(IrBuilder *b, uint32_t base, unsigned reg,
                                     unsigned i, unsigned size) {
  uint32_t at = asm_xmm_at(b, base, reg, i * size);
  unsigned op = size == 1   ? ZX_LOAD_U8
                : size == 2 ? ZX_LOAD_U16
                : size == 4 ? ZX_LOAD_I32
                            : ZX_LOAD_I64;
  return ir_memory(b, ZX01_LOAD, op, &at, 1);
}

static inline uint32_t asm_signed_word(const AsmWord *u, uint32_t x) {
  uint32_t sign = asm_literal(u, 32768);
  return asm_binary(u, ZX01_SUB, asm_binary(u, ZX01_XOR, x, sign), sign);
}

/* All reads precede all writes. This also handles a shuffle whose mask is
 * the destination and a narrowing pack whose two inputs are identical. */
static inline void asm_words(const AsmWord *w, uint32_t base, uint32_t source,
                             unsigned dst, unsigned src, unsigned kind, unsigned imm) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  unsigned size = 2;
  if (kind == ZIRAN_XMM_PACKUSWB || kind == ZIRAN_XMM_PSHUFB ||
      kind >= ZIRAN_XMM_PSLLDQ) {
    size = 1;
  } else if (kind == ZIRAN_XMM_PADDD || kind == ZIRAN_XMM_PSUBD ||
             kind == ZIRAN_XMM_PSLLD || kind == ZIRAN_XMM_PSRLD) {
    size = 4;
  } else if (kind == ZIRAN_XMM_PSLLQ || kind == ZIRAN_XMM_PSRLQ) {
    size = 8;
  }
  uint32_t r[16];
  for (unsigned i = 0; i < 16 / size; i++) {
    if (kind == ZIRAN_XMM_PACKUSWB) {
      uint32_t x = asm_signed_word(
          &u, asm_lane_load(b, i < 8 ? base : source, i < 8 ? dst : src, i % 8, 2));
      uint32_t zero = asm_literal(&u, 0), max = asm_literal(&u, 255);
      x = asm_choose(b, ZX01_I32, asm_compare(&u, 2, x, zero), zero, x);
      r[i] = asm_choose(b, ZX01_I32, asm_compare(&u, 4, x, max), max, x);
    } else if (kind == ZIRAN_XMM_PSHUFB) {
      uint32_t m = asm_lane_load(b, source, src, i, 1), zero = asm_literal(&u, 0);
      uint32_t at = asm_binary(&u, ZX01_ADD, asm_xmm_at(b, base, dst, 0),
                               asm_binary(&u, ZX01_BAND, m, asm_literal(&u, 15)));
      uint32_t high = asm_binary(&u, ZX01_BAND, m, asm_literal(&u, 128));
      r[i] = asm_choose(b, ZX01_I32, asm_compare(&u, 0, high, zero),
                        ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1), zero);
    } else if (kind == ZIRAN_XMM_PSHUFLW || kind == ZIRAN_XMM_PSHUFHW) {
      unsigned lane = i;
      if ((i >= 4) == (kind == ZIRAN_XMM_PSHUFHW)) {
        lane = (i & 4) + ((imm >> (2 * (i & 3))) & 3);
      }
      r[i] = asm_lane_load(b, source, src, lane, 2);
    } else if (kind >= ZIRAN_XMM_PSLLDQ) {
      unsigned lane = kind == ZIRAN_XMM_PSLLDQ ? i - imm : i + imm;
      r[i] = lane < 16 ? asm_lane_load(b, source, src, lane, 1) : asm_literal(&u, 0);
    } else if (kind >= ZIRAN_XMM_PSRLW) {
      const AsmWord *word = size == 8 ? w : &u;
      uint32_t x = asm_lane_load(b, source, src, i, size);
      if (kind == ZIRAN_XMM_PSRAW) {
        r[i] = asm_binary(&u, ZX01_ASHR, asm_signed_word(&u, x),
                          asm_literal(&u, imm < 16 ? imm : 15));
      } else {
        unsigned op =
            kind == ZIRAN_XMM_PSLLD || kind == ZIRAN_XMM_PSLLQ ? ZX01_SHL : ZX01_LSHR;
        r[i] = imm >= 8 * size ? asm_literal(word, 0)
                               : asm_binary(word, op, x, asm_literal(word, imm));
      }
    } else {
      uint32_t x = asm_lane_load(b, base, dst, i, size),
               y = asm_lane_load(b, source, src, i, size);
      if (kind == ZIRAN_XMM_PADDSW) {
        r[i] = asm_sat_i16(&u, asm_binary(&u, ZX01_ADD, asm_signed_word(&u, x),
                                          asm_signed_word(&u, y)));
      } else if (kind == ZIRAN_XMM_PMULHUW || kind == ZIRAN_XMM_PMULLW) {
        r[i] = asm_binary(&u, ZX01_MUL, x, y);
        if (kind == ZIRAN_XMM_PMULHUW) {
          r[i] = asm_binary(&u, ZX01_LSHR, r[i], asm_literal(&u, 16));
        }
      } else {
        unsigned op =
            kind == ZIRAN_XMM_PADDW || kind == ZIRAN_XMM_PADDD ? ZX01_ADD : ZX01_SUB;
        r[i] = asm_binary(&u, op, x, y);
      }
    }
  }
  unsigned store = size == 1   ? ZX_STORE_I8
                   : size == 2 ? ZX_STORE_I16
                   : size == 4 ? ZX_STORE_I32
                               : ZX_STORE_I64;
  for (unsigned i = 0; i < 16 / size; i++) {
    uint32_t at = asm_xmm_at(b, base, dst, i * size);
    ir_memory(b, ZX01_STORE, store, (uint32_t[]){at, r[i]}, 2);
  }
}
#endif
