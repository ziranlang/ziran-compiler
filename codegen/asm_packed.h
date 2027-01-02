#ifndef ZIRAN_ASM_PACKED_H
#define ZIRAN_ASM_PACKED_H

/* Binary search over halves. Callers choose the result for zero and
 * whether the architectural operation writes condition flags. */
static inline uint32_t asm_bit_index(const AsmWord *w, uint32_t x, unsigned width,
                                     int lowest, uint32_t zero) {
  IrBuilder *b = w->builder;
  if (lowest) {
    x = asm_binary(w, ZX01_BAND, x, asm_binary(w, ZX01_SUB, zero, x));
  }
  uint32_t pos = zero;
  for (unsigned n = width / 2; n; n >>= 1) {
    uint32_t count = asm_literal(w, n), high = asm_binary(w, ZX01_LSHR, x, count);
    uint32_t take = asm_compare(w, 1, high, zero);
    pos = asm_binary(w, ZX01_BOR, pos, asm_choose(b, w->type, take, count, zero));
    if (n > 1) {
      x = asm_choose(b, w->type, take, high, x);
    }
  }
  return pos;
}

static inline void asm_scan(const AsmWord *w, const ZiranAsmStep64 *s, uint32_t *state,
                            unsigned flags) {
  IrBuilder *b = w->builder;
  uint32_t x = asm_slice(w, state[asm_slot(s->operand)], 0, s->width);
  uint32_t zero = asm_literal(w, 0), empty = asm_compare(w, 0, x, zero);
  uint32_t pos = asm_bit_index(w, x, s->width, !s->condition, zero);
  uint32_t old = state[s->reg];
  pos = asm_choose(b, w->type, empty, asm_slice(w, old, 0, s->width), pos);
  state[s->reg] = asm_merge(w, old, pos, s->reg, s->width);
  for (unsigned j = 0; j < 16; j++) {
    if (flags & asm_bit(j)) {
      /* Only ZF is defined. Use zero for the remaining status bits. */
      state[16 + j] = (j == 4 || j == 6 || j == 14) ? empty
                      : (j == 5 || j == 7 || j == 15)
                          ? ir_append(b, ZX01_NOT, ZX01_BOOL, &empty, 1)
                          : ir_constant(b, ZX01_BOOL, j & 1);
    }
  }
}

/* The low halves alias legacy XMM registers. Each bank includes a private
 * register for a checked memory input. */
enum { ASM_VECTOR_BANK = 17 };

/* Validate the complete span before the first guest vector transfer. */
static inline void asm_packed_memory(const AsmWord *w, uint32_t base,
                                     const uint32_t *state, const ZiranAsmStep64 *s,
                                     const AsmMemory *memory, uint32_t stack,
                                     uint32_t displacement) {
  IrBuilder *b = w->builder;
  int store = (s->condition & ZIRAN_XMM_KIND) == ZIRAN_XMM_STORE;
  int aligned = s->condition & ZIRAN_XMM_ALIGNED;
  unsigned bytes = s->op == ZIRAN_ASM_YMM ? 32 : 16;
  uint32_t addr;
  if (ziran_asm_base(s->operand) < 0 && ziran_asm_index(s->operand) < 0) {
    addr = aligned && (s->operand & 15)
               ? asm_ir_const(b, UINT32_MAX)
               : asm_static_address(b, memory, stack, s->operand, bytes, store);
  } else {
    uint32_t pos = asm_effective(w, state, s->operand, displacement);
    addr = asm_stack_address(w, stack, pos, bytes * 8, 0);
    addr = asm_translate(w, memory, addr, pos, bytes * 8, store);
    if (aligned) {
      uint32_t low = asm_binary(w, ZX01_BAND, pos, asm_literal(w, 15));
      addr = asm_choose(b, ZX01_I32, asm_compare(w, 0, low, asm_literal(w, 0)), addr,
                        asm_ir_const(b, UINT32_MAX));
    }
  }
  for (unsigned off = 0; off < bytes; off += 8) {
    unsigned reg = s->reg + (off / 16) * ASM_VECTOR_BANK;
    uint32_t at = off ? ir_arithmetic(b, ZX01_ADD, addr, asm_ir_const(b, off)) : addr;
    if (store) {
      uint32_t value = asm_xmm_read(b, base, reg, off % 16, 64);
      ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){at, value}, 2);
    } else {
      uint32_t value = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &at, 1);
      asm_xmm_write(b, base, reg, off % 16, 64, value);
    }
  }
  if (store) {
    asm_flush_store(b, memory, addr);
  }
}

/* Set bit 7 of each equal byte without carrying across byte boundaries,
 * then expand those bits to complete byte masks. */
static inline uint32_t asm_equal_bytes(const AsmWord *w, uint32_t x, uint32_t y) {
  uint32_t low = asm_literal(w, UINT64_C(0x7f7f7f7f7f7f7f7f));
  uint32_t high = asm_literal(w, UINT64_C(0x8080808080808080));
  uint32_t diff = asm_binary(w, ZX01_XOR, x, y);
  uint32_t sum = asm_binary(w, ZX01_ADD, asm_binary(w, ZX01_BAND, diff, low), low);
  uint32_t neq = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_BOR, sum, diff), high);
  uint32_t eq = asm_binary(w, ZX01_XOR, neq, high);
  uint32_t ones = asm_binary(w, ZX01_LSHR, eq, asm_literal(w, 7));
  return asm_binary(w, ZX01_BOR, eq, asm_binary(w, ZX01_SUB, eq, ones));
}

#include "asm_lanes.h"
#include "asm_words.h"
#include "asm_crypto.h"

static inline void asm_packed(const AsmWord *w, uint32_t base, uint32_t source,
                              uint32_t *state, const ZiranAsmStep64 *s,
                              const AsmMemory *memory, uint32_t stack) {
  IrBuilder *b = w->builder;
  unsigned dst = s->reg, src = s->operand & 255, kind = s->condition & ZIRAN_XMM_KIND;
  if (kind == ZIRAN_XMM_LOAD || kind == ZIRAN_XMM_STORE) {
    asm_packed_memory(w, base, state, s, memory, stack, UINT32_MAX);
    return;
  }
  if (kind == ZIRAN_XMM_EXTENDED) {
    asm_crypto(w, base, dst, src, s->operand >> 16, (s->operand >> 8) & 255);
    return;
  }
  if (kind >= ZIRAN_XMM_PADDW) {
    asm_words(w, base, source, dst, src, kind, (s->operand >> 8) & 255);
    return;
  }
  if (kind >= ZIRAN_XMM_ADD_PS) {
    asm_lanes(w, base, source, state, dst, src, kind);
    return;
  }
  if (kind == ZIRAN_XMM_SHUFFLE || kind == ZIRAN_XMM_SHUF_PS) {
    uint32_t lanes[4];
    for (unsigned i = 0; i < 4; i++) {
      unsigned lane = (s->operand >> (8 + 2 * i)) & 3;
      int left = kind == ZIRAN_XMM_SHUF_PS && i < 2;
      lanes[i] = asm_xmm_read(b, left ? base : source, left ? dst : src, 4 * lane, 32);
    }
    for (unsigned i = 0; i < 4; i++) {
      asm_xmm_write(b, base, dst, 4 * i, 32, lanes[i]);
    }
    return;
  }
  uint32_t mask = 0;
  for (unsigned off = 0; off < 16; off += 8) {
    uint32_t y = asm_xmm_read(b, source, src, off, 64);
    if (kind == ZIRAN_XMM_BYTE_MASK) {
      /* Multiplication gathers the eight sign bits into the top byte. */
      uint32_t sign =
          asm_binary(w, ZX01_BAND, y, asm_literal(w, UINT64_C(0x8080808080808080)));
      uint32_t bits =
          asm_binary(w, ZX01_MUL, sign, asm_literal(w, UINT64_C(0x0002040810204081)));
      bits = asm_binary(w, ZX01_LSHR, bits, asm_literal(w, 56));
      mask = off ? asm_binary(w, ZX01_BOR, mask,
                              asm_binary(w, ZX01_SHL, bits, asm_literal(w, 8)))
                 : bits;
      continue;
    }
    if (kind != ZIRAN_XMM_COPY) {
      uint32_t x = asm_xmm_read(b, base, dst, off, 64);
      y = kind == ZIRAN_XMM_EQ_BYTE ? asm_equal_bytes(w, x, y)
                                    : asm_binary(w,
                                                 kind == ZIRAN_XMM_XOR   ? ZX01_XOR
                                                 : kind == ZIRAN_XMM_AND ? ZX01_BAND
                                                                         : ZX01_BOR,
                                                 x, y);
    }
    asm_xmm_write(b, base, dst, off, 64, y);
  }
  if (kind == ZIRAN_XMM_BYTE_MASK) {
    state[dst] = mask;
  }
}
#endif
