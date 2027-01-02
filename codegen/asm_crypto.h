#ifndef ZIRAN_ASM_CRYPTO_H
#define ZIRAN_ASM_CRYPTO_H

/* Match modules/asm/portable_crypto.inc using ordinary ZX integer operations.
 * Eight independent bytes share one i64. Neither branches nor addresses
 * depend on the contents of a guest vector. */
static inline uint32_t asm_byte_bit(const AsmWord *w, uint32_t x, unsigned bit) {
  if (bit) {
    x = asm_binary(w, ZX01_LSHR, x, asm_literal(w, bit));
  }
  return asm_binary(w, ZX01_BAND, x, asm_literal(w, UINT64_C(0x0101010101010101)));
}

static inline uint32_t asm_aes_double(const AsmWord *w, uint32_t x) {
  uint32_t reduce = asm_binary(w, ZX01_MUL, asm_byte_bit(w, x, 7), asm_literal(w, 27));
  uint32_t next =
      asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_SHL, x, asm_literal(w, 1)),
                 asm_literal(w, UINT64_C(0xfefefefefefefefe)));
  return asm_binary(w, ZX01_XOR, next, reduce);
}

static inline uint32_t asm_aes_product(const AsmWord *w, uint32_t x, uint32_t y) {
  uint32_t r = asm_literal(w, 0);
  for (unsigned i = 0; i < 8; ++i) {
    if (i) {
      x = asm_aes_double(w, x);
    }
    uint32_t mask = asm_binary(w, ZX01_MUL, asm_byte_bit(w, y, i), asm_literal(w, 255));
    r = asm_binary(w, ZX01_XOR, r, asm_binary(w, ZX01_BAND, x, mask));
  }
  return r;
}

/* Squaring is linear in the eight input bits. Compute the reduced basis
 * constants once while emitting each operation, never in guest memory. */
static inline uint32_t asm_aes_square(const AsmWord *w, uint32_t x) {
  uint32_t r = asm_literal(w, 0);
  for (unsigned i = 0; i < 8; ++i) {
    unsigned basis = 1u << (2 * i);
    for (int j = 14; j >= 8; --j) {
      if (basis & (1u << j)) {
        basis ^= 0x11bu << (j - 8);
      }
    }
    uint32_t part =
        asm_binary(w, ZX01_MUL, asm_byte_bit(w, x, i), asm_literal(w, basis));
    r = asm_binary(w, ZX01_XOR, r, part);
  }
  return r;
}

static inline uint32_t asm_aes_sub(const AsmWord *w, uint32_t x) {
  /* FIPS 197 SubBytes. x^254 maps zero to zero before the affine map. */
  uint32_t x2 = asm_aes_square(w, x), x3 = asm_aes_product(w, x2, x);
  uint32_t x12 = asm_aes_square(w, asm_aes_square(w, x3));
  uint32_t x15 = asm_aes_product(w, x12, x3), x240 = x15;
  for (unsigned i = 0; i < 4; ++i) {
    x240 = asm_aes_square(w, x240);
  }
  uint32_t inv = asm_aes_product(w, asm_aes_product(w, x240, x12), x2);
  uint32_t r =
      asm_binary(w, ZX01_XOR, inv, asm_literal(w, UINT64_C(0x6363636363636363)));
  for (unsigned i = 1; i <= 4; ++i) {
    uint64_t mask = UINT64_C(0x0101010101010101) * ((1u << i) - 1);
    uint32_t lo = asm_binary(w, ZX01_LSHR, inv, asm_literal(w, 8 - i));
    uint32_t hi = asm_binary(w, ZX01_SHL, inv, asm_literal(w, i));
    r = asm_binary(w, ZX01_XOR, r, asm_binary(w, ZX01_BAND, lo, asm_literal(w, mask)));
    r = asm_binary(w, ZX01_XOR, r, asm_binary(w, ZX01_BAND, hi, asm_literal(w, ~mask)));
  }
  return r;
}

/* Rotate each of the two 32-bit columns independently by one byte. */
static inline uint32_t asm_aes_rotate(const AsmWord *w, uint32_t x) {
  uint32_t mask = asm_literal(w, UINT64_C(0x00ffffff00ffffff));
  uint32_t a =
      asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_LSHR, x, asm_literal(w, 8)), mask);
  uint32_t b =
      asm_binary(w, ZX01_BAND, x, asm_literal(w, UINT64_C(0x000000ff000000ff)));
  return asm_binary(w, ZX01_BOR, a, asm_binary(w, ZX01_SHL, b, asm_literal(w, 24)));
}

static inline void asm_crypto(const AsmWord *w, uint32_t base, unsigned dst,
                              unsigned src, unsigned kind, unsigned imm) {
  IrBuilder *b = w->builder;
  uint32_t r[2];
  if (kind == ZIRAN_XMM_PCLMULQDQ) {
    uint32_t x = asm_xmm_read(b, base, dst, 8 * (imm & 1), 64);
    uint32_t y = asm_xmm_read(b, base, src, 8 * ((imm >> 4) & 1), 64);
    uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1);
    r[0] = r[1] = zero;
    for (unsigned i = 0; i < 64; ++i) {
      uint32_t shift = asm_literal(w, i);
      uint32_t bit = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_LSHR, y, shift), one);
      uint32_t term = asm_binary(w, ZX01_BAND, x, asm_binary(w, ZX01_SUB, zero, bit));
      r[0] = asm_binary(w, ZX01_XOR, r[0], asm_binary(w, ZX01_SHL, term, shift));
      if (i) {
        r[1] = asm_binary(w, ZX01_XOR, r[1],
                          asm_binary(w, ZX01_LSHR, term, asm_literal(w, 64 - i)));
      }
    }
  } else if (kind == ZIRAN_XMM_AESKEYGENASSIST) {
    uint32_t x = asm_xmm_read(b, base, src, 0, 64),
             y = asm_xmm_read(b, base, src, 8, 64);
    uint32_t shift = asm_literal(w, 32), mask = asm_literal(w, UINT32_MAX);
    uint32_t words =
        asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_LSHR, x, shift),
                   asm_binary(w, ZX01_BAND, y, asm_literal(w, UINT64_MAX << 32)));
    uint32_t sub = asm_aes_sub(w, words);
    uint32_t rot = asm_binary(w, ZX01_XOR, asm_aes_rotate(w, sub),
                              asm_literal(w, UINT64_C(0x100000001) * imm));
    r[0] = asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_BAND, sub, mask),
                      asm_binary(w, ZX01_SHL, rot, shift));
    r[1] = asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_LSHR, sub, shift),
                      asm_binary(w, ZX01_BAND, rot, asm_literal(w, UINT64_MAX << 32)));
  } else {
    if (kind != ZIRAN_XMM_AESENC && kind != ZIRAN_XMM_AESENCLAST) {
      zx_error("unknown extended packed operation");
    }
    for (unsigned i = 0; i < 2; ++i) {
      uint32_t input = asm_literal(w, 0);
      for (unsigned j = 0; j < 8; ++j) {
        unsigned lane = (8 * i + j + 4 * (j & 3)) & 15;
        uint32_t byte = asm_lane_load(b, base, dst, lane, 1);
        byte = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, byte}, 2);
        input = asm_binary(w, ZX01_BOR, input,
                           asm_binary(w, ZX01_SHL, byte, asm_literal(w, 8 * j)));
      }
      uint32_t sub = asm_aes_sub(w, input);
      r[i] = asm_binary(w, ZX01_XOR, sub, asm_xmm_read(b, base, src, 8 * i, 64));
      if (kind == ZIRAN_XMM_AESENC) {
        uint32_t pair = asm_binary(w, ZX01_XOR, sub, asm_aes_rotate(w, sub));
        uint32_t total =
            asm_binary(w, ZX01_XOR, pair, asm_aes_rotate(w, asm_aes_rotate(w, pair)));
        r[i] = asm_binary(w, ZX01_XOR, r[i],
                          asm_binary(w, ZX01_XOR, total, asm_aes_double(w, pair)));
      }
    }
  }
  for (unsigned i = 0; i < 2; ++i) {
    asm_xmm_write(b, base, dst, 8 * i, 64, r[i]);
  }
}
#endif
