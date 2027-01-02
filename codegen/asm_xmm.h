#ifndef ZIRAN_ASM_XMM_H
#define ZIRAN_ASM_XMM_H

/* Keep the register bits in private storage across control-flow joins. A
 * scalar merge writes just the low lane. Integer inserts clear the rest. */
static inline int asm_xmm_gpr(const ZiranAsmStep64 *s) {
  unsigned kind = s->condition & ZIRAN_XMM_KIND;
  return kind == ZIRAN_XMM_MASK_PS || kind == ZIRAN_XMM_ROUND_INT ||
         kind == ZIRAN_XMM_BYTE_MASK || kind == ZIRAN_XMM_EXTRACT ||
         kind == ZIRAN_XMM_TRUNC;
}

static inline unsigned asm_xmm_live(const ZiranAsmStep64 *s, unsigned live) {
  unsigned kind = s->condition & ZIRAN_XMM_KIND;
  if (kind == ZIRAN_XMM_LOAD || kind == ZIRAN_XMM_STORE) {
    int base = ziran_asm_base(s->operand), index = ziran_asm_index(s->operand);
    if (base >= 0) {
      live |= asm_bit(base);
    }
    if (index >= 0) {
      live |= asm_bit(index);
    }
    return live;
  }
  if ((s->condition & ZIRAN_XMM_KIND) == ZIRAN_XMM_COMPARE) {
    live &= 65535;
  }
  if (asm_xmm_gpr(s) && s->reg < 16) {
    live &= ~asm_bit(s->reg);
  }
  if ((s->condition & ZIRAN_XMM_GPR) && s->operand < 16) {
    live |= asm_bit(s->operand);
  }
  return live;
}

static inline uint32_t asm_xmm_at(IrBuilder *b, uint32_t base, unsigned reg,
                                  unsigned offset) {
  return ir_arithmetic(b, ZX01_ADD, base, asm_ir_const(b, 16 * reg + offset));
}

static inline uint32_t asm_xmm_read(IrBuilder *b, uint32_t base, unsigned reg,
                                    unsigned offset, unsigned bits) {
  uint32_t at = asm_xmm_at(b, base, reg, offset);
  return ir_memory(b, ZX01_LOAD, bits == 32 ? ZX_LOAD_I32 : ZX_LOAD_I64, &at, 1);
}

static inline void asm_xmm_write(IrBuilder *b, uint32_t base, unsigned reg,
                                 unsigned offset, unsigned bits, uint32_t v) {
  uint32_t at = asm_xmm_at(b, base, reg, offset);
  ir_memory(b, ZX01_STORE, bits == 32 ? ZX_STORE_I32 : ZX_STORE_I64,
            (uint32_t[]){at, v}, 2);
}

/* UCOMI sets CF, PF and ZF together on unordered inputs and clears SF and
 * OF. Signed branches consequently depend only on ZF, or are constant. */
static inline void asm_xmm_compare(const AsmWord *f, uint32_t *state, uint32_t x,
                                   uint32_t y, unsigned flags) {
  IrBuilder *b = f->builder;
  uint32_t no = ir_constant(b, ZX01_BOOL, 0), yes = ir_constant(b, ZX01_BOOL, 1);
  uint32_t greater = asm_compare(f, 12, x, y), less = asm_compare(f, 10, x, y);
  uint32_t different = asm_choose(b, ZX01_BOOL, greater, yes, less);
  uint32_t unordered =
      asm_choose(b, ZX01_BOOL, asm_compare(f, 1, x, x), yes, asm_compare(f, 1, y, y));
  uint32_t odd[] = {yes,       asm_compare(f, 13, x, y),
                    different, greater,
                    yes,       ir_append(b, ZX01_NOT, ZX01_BOOL, &unordered, 1),
                    yes,       different};
  for (unsigned j = 0; j < 16; j++) {
    if (flags & asm_bit(j)) {
      uint32_t v = odd[j / 2];
      state[16 + j] = (j & 1)    ? v
                      : v == yes ? no
                                 : ir_append(b, ZX01_NOT, ZX01_BOOL, &v, 1);
    }
  }
}

/* CVTT returns the signed minimum on NaN or overflow. Guard the actual
 * conversion operand since both sides of a ZX select are evaluated. */
static inline uint32_t asm_xmm_trunc(const AsmWord *f, uint32_t y, int wide) {
  IrBuilder *b = f->builder;
  uint32_t t = ir_append(b, ZX01_TRUNC, f->type, &y, 1);
  uint64_t exponent = (wide ? 63 : 31) + (f->bits == 64 ? 1023 : 127);
  uint32_t top = ir_constant(b, f->type, exponent << (f->bits == 64 ? 52 : 23));
  uint32_t bottom = ir_append(b, ZX01_NEG, f->type, &top, 1);
  uint32_t ok = asm_choose(b, ZX01_BOOL, asm_compare(f, 13, t, bottom),
                           asm_compare(f, 10, t, top), ir_constant(b, ZX01_BOOL, 0));
  uint32_t safe = asm_choose(b, f->type, ok, t, bottom);
  return ir_append(b, ZX01_CONVERT, wide ? ZX01_I64 : ZX01_I32, (uint32_t[]){5, safe},
                   2);
}

#include "asm_packed.h"

static inline void asm_xmm(const AsmWord *w, uint32_t base, uint32_t source,
                           uint32_t *state, const ZiranAsmStep64 *s, unsigned flags,
                           const AsmMemory *memory, uint32_t stack) {
  IrBuilder *b = w->builder;
  unsigned dst = s->reg, src = s->operand, bits = s->width,
           kind = s->condition & ZIRAN_XMM_KIND;
  if (bits == 128) {
    asm_packed(w, base, source, state, s, memory, stack);
    return;
  }
  int wide = s->condition & ZIRAN_XMM_INT64;
  unsigned input = kind == ZIRAN_XMM_CONVERT    ? 96 - bits
                   : kind == ZIRAN_XMM_FROM_INT ? (wide ? 64 : 32)
                                                : bits;
  uint32_t y;
  if (s->condition & ZIRAN_XMM_GPR) {
    y = state[asm_slot(src)];
    if (input == 32) {
      y = asm_truncate(b, y);
    }
  } else {
    y = asm_xmm_read(b, source, src, 0, input);
  }
  AsmWord f = {b, bits == 64 ? ZX01_F64 : ZX01_F32, bits};
  if (kind == ZIRAN_XMM_FROM_INT) {
    y = ir_append(b, ZX01_CONVERT, f.type, (uint32_t[]){3, y}, 2);
  } else if (kind == ZIRAN_XMM_CONVERT) {
    y = ir_append(b, ZX01_BITS, input == 64 ? ZX01_F64 : ZX01_F32, &y, 1);
    y = ir_append(b, ZX01_CONVERT, f.type, (uint32_t[]){bits == 64 ? 7u : 8u, y}, 2);
  } else if (kind == ZIRAN_XMM_TRUNC || kind == ZIRAN_XMM_ROUND_INT) {
    y = ir_append(b, ZX01_BITS, f.type, &y, 1);
    if (kind == ZIRAN_XMM_ROUND_INT) {
      if (bits == 32) {
        y = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){7, y}, 2);
        f = (AsmWord){b, ZX01_F64, 64};
      }
      y = asm_fp_round(w, &f, y);
    }
    y = asm_xmm_trunc(&f, y, wide);
    bits = wide ? 64 : 32;
  } else if (kind >= ZIRAN_XMM_COMPARE) {
    y = ir_append(b, ZX01_BITS, f.type, &y, 1);
    if (kind == ZIRAN_XMM_SQRT) {
      y = ir_append(b, ZX01_SQRT, f.type, &y, 1);
    } else {
      uint32_t x = asm_xmm_read(b, base, dst, 0, bits);
      x = ir_append(b, ZX01_BITS, f.type, &x, 1);
      if (kind == ZIRAN_XMM_COMPARE) {
        asm_xmm_compare(&f, state, x, y, flags);
        return;
      }
      if (kind == ZIRAN_XMM_MIN || kind == ZIRAN_XMM_MAX) {
        y = asm_choose(b, f.type,
                       asm_compare(&f, kind == ZIRAN_XMM_MIN ? 10 : 12, x, y), x, y);
      } else {
        static const unsigned ops[] = {ZX01_ADD, ZX01_SUB, ZX01_MUL, ZX01_DIV};
        y = asm_binary(&f, ops[kind - ZIRAN_XMM_ADD], x, y);
      }
    }
  }
  if (asm_xmm_gpr(s)) {
    state[asm_slot(dst)] =
        bits == 64 ? y : ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, y}, 2);
    return;
  }
  if (kind != ZIRAN_XMM_INSERT && kind != ZIRAN_XMM_MERGE) {
    y = ir_append(b, ZX01_BITS, bits == 64 ? ZX01_I64 : ZX01_I32, &y, 1);
  }
  asm_xmm_write(b, base, dst, 0, bits, y);
  if (kind == ZIRAN_XMM_INSERT) {
    if (bits == 32) {
      asm_xmm_write(b, base, dst, 4, 32, asm_ir_const(b, 0));
    }
    asm_xmm_write(b, base, dst, 8, 64, asm_literal(w, 0));
  }
}
#endif
