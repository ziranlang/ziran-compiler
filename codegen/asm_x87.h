#ifndef ZIRAN_ASM_X87_H
#define ZIRAN_ASM_X87_H

/* Each invocation owns a depth word followed by eight binary64 values.
 * All guest addresses are translated separately from this private area. */
enum { ASM_FP_BYTES = 72 };

static inline unsigned asm_fp_blocks(const ZiranAsmStep64 *s) {
  if (s->op != ZIRAN_ASM_X87 || s->condition == ZIRAN_FP_CLEAR) {
    return 0;
  }
  return s->condition == ZIRAN_FP_SINCOS || s->condition == ZIRAN_FP_EXP ? 4 : 2;
}

static inline uint32_t asm_fp_live(const ZiranAsmStep64 *s, uint32_t live) {
  if (s->condition == ZIRAN_FP_LOAD || s->condition == ZIRAN_FP_STORE) {
    int base = ziran_asm_base(s->operand), index = ziran_asm_index(s->operand);
    if (base >= 0) {
      live |= asm_bit(base);
    }
    if (index >= 0) {
      live |= asm_bit(index);
    }
  }
  return live;
}

static inline void asm_fp_guard(const AsmWord *w, uint32_t valid, uint32_t stack) {
  IrBuilder *b = w->builder;
  uint32_t at = b->next;
  ir_transfer(b, valid, (IrEdge){at + 1, 0, NULL}, (IrEdge){at, 0, NULL});
  ir_position(b, at);
  asm_terminate(w, &(ZiranAsmStep64){.op = ZIRAN_ASM_ABORT}, NULL, stack);
  ir_position(b, at + 1);
}

static inline uint32_t asm_fp_math(IrBuilder *b, unsigned id, uint32_t x, uint32_t y) {
  uint32_t fn = asm_builtin(b, id), a = ir_append(b, ZX01_BOX, ZX01_DYN, &x, 1);
  uint32_t val =
      y == UINT32_MAX
          ? ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_CALL, fn, a}, 3)
          : asm_invoke2(b, fn, a, ir_append(b, ZX01_BOX, ZX01_DYN, &y, 1));
  return ir_append(b, ZX01_UNBOX, ZX01_F64, &val, 1);
}

static inline uint32_t asm_fp_select(const AsmWord *f, unsigned pred, uint32_t x,
                                     uint32_t y, uint32_t a, uint32_t b) {
  return asm_choose(f->builder, ZX01_F64, asm_compare(f, pred, x, y), a, b);
}

/* Adding 2^52 rounds a nonnegative magnitude to nearest-even. Use the
 * original sign bit for negative zero and pass through larger magnitudes. */
static inline uint32_t asm_fp_round(const AsmWord *w, const AsmWord *f, uint32_t x) {
  IrBuilder *b = w->builder;
  uint32_t bits = ir_append(b, ZX01_BITS, ZX01_I64, &x, 1);
  uint32_t sign = asm_binary(w, ZX01_BAND, bits, asm_literal(w, UINT64_C(1) << 63));
  uint32_t mag = asm_binary(w, ZX01_XOR, bits, sign);
  uint32_t a = ir_append(b, ZX01_BITS, ZX01_F64, &mag, 1),
           limit = asm_literal(f, UINT64_C(0x4330000000000000));
  uint32_t r = asm_binary(f, ZX01_SUB, asm_binary(f, ZX01_ADD, a, limit), limit);
  r = asm_binary(w, ZX01_BOR, sign, ir_append(b, ZX01_BITS, ZX01_I64, &r, 1));
  return asm_fp_select(f, 10, a, limit, ir_append(b, ZX01_BITS, ZX01_F64, &r, 1), x);
}

/* Use normal powers of two until the final multiplication, so an underflow
 * into a subnormal rounds once. A finite shift beyond 2098 saturates. */
static inline uint32_t asm_fp_scale(const AsmWord *w, const AsmWord *f, uint32_t x,
                                    uint32_t y) {
  IrBuilder *b = w->builder;
  uint32_t upper = asm_literal(f, UINT64_C(0x40a0660000000000)),
           lower = ir_append(b, ZX01_NEG, ZX01_F64, &upper, 1);
  uint32_t bounded = asm_fp_select(f, 10, y, upper, y, upper);
  bounded = asm_fp_select(f, 12, bounded, lower, bounded, lower);
  uint32_t n = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, bounded}, 2);
  for (int j = 0; j < 2; j++) {
    uint32_t big = asm_compare(w, 4, n, asm_literal(w, 1023)),
             small = asm_compare(w, 2, n, asm_literal(w, 0ULL - 1022));
    uint32_t delta = asm_choose(
        b, ZX01_I64, big, asm_literal(w, 1023),
        asm_choose(b, ZX01_I64, small, asm_literal(w, 0ULL - 969), asm_literal(w, 0)));
    n = asm_binary(w, ZX01_SUB, n, delta);
    uint32_t factor =
        asm_choose(b, ZX01_F64, big, asm_literal(f, UINT64_C(2046) << 52),
                   asm_choose(b, ZX01_F64, small, asm_literal(f, UINT64_C(54) << 52),
                              asm_literal(f, UINT64_C(1023) << 52)));
    x = asm_binary(f, ZX01_MUL, x, factor);
  }
  uint32_t raw =
      asm_binary(w, ZX01_SHL, asm_binary(w, ZX01_ADD, n, asm_literal(w, 1023)),
                 asm_literal(w, 52));
  uint32_t factor = ir_append(b, ZX01_BITS, ZX01_F64, &raw, 1);
  uint32_t inf = asm_literal(f, UINT64_C(0x7ff0000000000000));
  factor = asm_fp_select(f, 0, y, inf, inf, factor);
  factor = asm_fp_select(f, 0, y, ir_append(b, ZX01_NEG, ZX01_F64, &inf, 1),
                         asm_literal(f, 0), factor);
  return asm_fp_select(f, 1, y, y, y, asm_binary(f, ZX01_MUL, x, factor));
}

/* Separate the binary exponent so CSS's subsequent subtraction does not
 * magnify rounding in log2. The high part of y times an 11-bit exponent
 * is exact. Recover the product residual before adding the fraction. */
static inline uint32_t asm_fp_log_product(const AsmWord *w, const AsmWord *f,
                                          uint32_t x, uint32_t y) {
  IrBuilder *b = w->builder;
  uint32_t bits = ir_append(b, ZX01_BITS, ZX01_I64, &x, 1),
           yb = ir_append(b, ZX01_BITS, ZX01_I64, &y, 1);
  uint32_t ym = asm_binary(w, ZX01_BAND, yb, asm_literal(w, INT64_MAX));
  uint32_t split = asm_compare(w, 6, asm_binary(w, ZX01_SUB, bits, asm_literal(w, 1)),
                               asm_literal(w, (UINT64_C(2047) << 52) - 1));
  split = asm_choose(b, ZX01_BOOL, split,
                     asm_compare(w, 6, asm_binary(w, ZX01_SUB, ym, asm_literal(w, 1)),
                                 asm_literal(w, (UINT64_C(2036) << 52) - 1)),
                     ir_constant(b, ZX01_BOOL, 0));
  uint32_t sub = asm_compare(w, 6, bits, asm_literal(w, UINT64_C(1) << 52));
  uint32_t scaled = asm_binary(f, ZX01_MUL, x, asm_literal(f, UINT64_C(1077) << 52));
  bits =
      asm_choose(b, ZX01_I64, sub, ir_append(b, ZX01_BITS, ZX01_I64, &scaled, 1), bits);
  uint32_t m = asm_binary(
      w, ZX01_BOR,
      asm_binary(w, ZX01_BAND, bits, asm_literal(w, (UINT64_C(1) << 52) - 1)),
      asm_literal(w, UINT64_C(1023) << 52));
  uint32_t big = asm_compare(w, 9, m, asm_literal(w, UINT64_C(0x3ff6a09e667f3bcd)));
  m = asm_binary(w, ZX01_SUB, m,
                 asm_choose(b, ZX01_I64, big, asm_literal(w, UINT64_C(1) << 52),
                            asm_literal(w, 0)));
  uint32_t e = asm_binary(
      w, ZX01_SUB, asm_binary(w, ZX01_LSHR, bits, asm_literal(w, 52)),
      asm_choose(b, ZX01_I64, sub, asm_literal(w, 1077), asm_literal(w, 1023)));
  e = asm_binary(w, ZX01_ADD, e,
                 asm_choose(b, ZX01_I64, big, asm_literal(w, 1), asm_literal(w, 0)));
  /* Keep the signed zero from y * log2(1). */
  split = asm_choose(b, ZX01_BOOL, split, asm_compare(w, 1, e, asm_literal(w, 0)),
                     ir_constant(b, ZX01_BOOL, 0));
  e = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){3, e}, 2);
  uint32_t arg =
      asm_choose(b, ZX01_F64, split, ir_append(b, ZX01_BITS, ZX01_F64, &m, 1), x);
  uint32_t frac =
      asm_binary(f, ZX01_MUL, y, asm_fp_math(b, ZX_BUILTIN_LOG2, arg, UINT32_MAX));
  uint32_t hi = asm_binary(w, ZX01_BAND, yb, asm_literal(w, UINT64_MAX << 27));
  hi = ir_append(b, ZX01_BITS, ZX01_F64, &hi, 1);
  uint32_t lo = asm_binary(f, ZX01_SUB, y, hi), prod = asm_binary(f, ZX01_MUL, y, e);
  uint32_t err = asm_binary(
      f, ZX01_ADD, asm_binary(f, ZX01_SUB, asm_binary(f, ZX01_MUL, hi, e), prod),
      asm_binary(f, ZX01_MUL, lo, e));
  return asm_choose(b, ZX01_F64, split,
                    asm_binary(f, ZX01_ADD, prod, asm_binary(f, ZX01_ADD, err, frac)),
                    frac);
}

static inline void asm_fp_store(IrBuilder *b, uint32_t addr, uint32_t value) {
  ir_memory(b, ZX01_STORE, ZX_STORE_F64, (uint32_t[]){addr, value}, 2);
}

static inline void asm_fp_depth(IrBuilder *b, uint32_t base, uint32_t n) {
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){base, n}, 2);
}

static inline void asm_x87(const AsmWord *w, uint32_t base, const AsmMemory *m,
                           const uint32_t *state, uint32_t stack,
                           const ZiranAsmStep64 *s) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32}, f = {b, ZX01_F64, 64};
  unsigned k = s->condition;
  if (k == ZIRAN_FP_CLEAR) {
    asm_fp_depth(b, base, asm_ir_const(b, 0));
    return;
  }
  uint32_t n = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &base, 1);
  int push = k == ZIRAN_FP_ONE || k == ZIRAN_FP_LOAD || k == ZIRAN_FP_DUP;
  unsigned need = k == ZIRAN_FP_ONE || k == ZIRAN_FP_LOAD                          ? 0
                  : k == ZIRAN_FP_LOG || k == ZIRAN_FP_ATAN || k == ZIRAN_FP_SCALE ? 2
                  : k >= ZIRAN_FP_DUP && k <= ZIRAN_FP_RSUB
                      ? 1 + (s->reg > s->operand ? s->reg : s->operand)
                      : 1;
  uint32_t valid = asm_compare(&u, 9, n, asm_ir_const(b, need));
  if (push) {
    valid = asm_choose(b, ZX01_BOOL, valid, asm_compare(&u, 6, n, asm_ir_const(b, 8)),
                       ir_constant(b, ZX01_BOOL, 0));
  }
  uint32_t addr = UINT32_MAX;
  if (k == ZIRAN_FP_LOAD || k == ZIRAN_FP_STORE) {
    uint32_t pos = asm_effective(w, state, s->operand, UINT32_MAX);
    addr = asm_stack_address(w, stack, pos, s->width, 0);
    addr = asm_translate(w, m, addr, pos, s->width, k == ZIRAN_FP_STORE);
    valid = asm_choose(b, ZX01_BOOL, valid,
                       asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX)),
                       ir_constant(b, ZX01_BOOL, 0));
  }
  asm_fp_guard(w, valid, stack);
  uint32_t top =
      asm_binary(&u, ZX01_ADD, base, asm_binary(&u, ZX01_MUL, n, asm_ir_const(b, 8)));
  uint32_t one = asm_ir_const(b, 1), eight = asm_ir_const(b, 8);
  uint32_t down = asm_binary(&u, ZX01_SUB, n, one),
           up = asm_binary(&u, ZX01_ADD, n, one);
  uint32_t next = asm_binary(&u, ZX01_ADD, top, eight);
  if (push) {
    uint32_t value;
    if (k == ZIRAN_FP_ONE) {
      value = asm_literal(&f, UINT64_C(1023) << 52);
    } else if (k == ZIRAN_FP_DUP) {
      uint32_t other = asm_binary(&u, ZX01_SUB, top, asm_ir_const(b, s->reg * 8));
      value = ir_memory(b, ZX01_LOAD, ZX_LOAD_F64, &other, 1);
    } else {
      value =
          ir_memory(b, ZX01_LOAD, s->width == 32 ? ZX_LOAD_F32 : ZX_LOAD_F64, &addr, 1);
      if (s->width == 32) {
        value = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){7, value}, 2);
      }
    }
    asm_fp_store(b, next, value);
    asm_fp_depth(b, base, up);
    return;
  }
  uint32_t x = ir_memory(b, ZX01_LOAD, ZX_LOAD_F64, &top, 1);
  if (k == ZIRAN_FP_STORE) {
    if (s->width == 32) {
      x = ir_append(b, ZX01_CONVERT, ZX01_F32, (uint32_t[]){8, x}, 2);
    }
    ir_memory(b, ZX01_STORE, s->width == 32 ? ZX_STORE_F32 : ZX_STORE_F64,
              (uint32_t[]){addr, x}, 2);
    asm_flush_store(b, m, addr);
    asm_fp_depth(b, base, down);
    return;
  }
  if (k >= ZIRAN_FP_POP && k <= ZIRAN_FP_RSUB) {
    uint32_t dst = asm_binary(&u, ZX01_SUB, top, asm_ir_const(b, s->reg * 8));
    uint32_t y = ir_memory(b, ZX01_LOAD, ZX_LOAD_F64, &dst, 1);
    if (k == ZIRAN_FP_SWAP) {
      asm_fp_store(b, top, y);
    }
    if (k == ZIRAN_FP_ADD_POP) {
      x = asm_binary(&f, ZX01_ADD, y, x);
    }
    if (k == ZIRAN_FP_SUB || k == ZIRAN_FP_RSUB) {
      uint32_t src = asm_binary(&u, ZX01_SUB, top, asm_ir_const(b, s->operand * 8));
      uint32_t z = ir_memory(b, ZX01_LOAD, ZX_LOAD_F64, &src, 1);
      x = k == ZIRAN_FP_SUB ? asm_binary(&f, ZX01_SUB, y, z)
                            : asm_binary(&f, ZX01_SUB, z, y);
    }
    asm_fp_store(b, dst, x);
    if (k == ZIRAN_FP_ADD_POP || k == ZIRAN_FP_POP) {
      asm_fp_depth(b, base, down);
    }
    return;
  }
  if (k == ZIRAN_FP_LOG || k == ZIRAN_FP_ATAN || k == ZIRAN_FP_SCALE) {
    uint32_t below = asm_binary(&u, ZX01_SUB, top, eight),
             y = ir_memory(b, ZX01_LOAD, ZX_LOAD_F64, &below, 1);
    if (k == ZIRAN_FP_SCALE) {
      asm_fp_store(b, top, asm_fp_scale(w, &f, x, y));
      return;
    }
    uint32_t result = k == ZIRAN_FP_ATAN ? asm_fp_math(b, ZX_BUILTIN_ATAN2, y, x)
                                         : asm_fp_log_product(w, &f, x, y);
    asm_fp_store(b, below, result);
    asm_fp_depth(b, base, down);
    return;
  }
  if (k == ZIRAN_FP_ROUND) {
    asm_fp_store(b, top, asm_fp_round(w, &f, x));
    return;
  }
  uint32_t raw = ir_append(b, ZX01_BITS, ZX01_I64, &x, 1);
  uint32_t mag = asm_binary(w, ZX01_BAND, raw, asm_literal(w, INT64_MAX));
  uint32_t inf = asm_literal(w, UINT64_C(2047) << 52);
  if (k == ZIRAN_FP_EXP) {
    uint32_t good = asm_compare(w, 7, mag, asm_literal(w, UINT64_C(1023) << 52));
    asm_fp_guard(w, asm_choose(b, ZX01_BOOL, good, good, asm_compare(w, 8, mag, inf)),
                 stack);
    uint32_t z =
        asm_binary(&f, ZX01_MUL, x, asm_literal(&f, UINT64_C(0x3fe62e42fefa39ef)));
    asm_fp_store(b, top, asm_fp_math(b, ZX_BUILTIN_EXPM1, z, UINT32_MAX));
    return;
  }
  uint32_t finite = asm_compare(w, 6, mag, inf);
  uint32_t reduce =
      asm_choose(b, ZX01_BOOL, finite,
                 asm_compare(w, 6, mag, asm_literal(w, UINT64_C(1086) << 52)),
                 ir_constant(b, ZX01_BOOL, 1));
  if (k == ZIRAN_FP_SINCOS) {
    asm_fp_guard(w,
                 asm_choose(b, ZX01_BOOL, reduce,
                            asm_compare(&u, 6, n, asm_ir_const(b, 8)),
                            ir_constant(b, ZX01_BOOL, 1)),
                 stack);
    /* Outside the reduction range, write back the original top and depth. */
    uint32_t dest = asm_choose(b, ZX01_I32, reduce, next, top);
    asm_fp_store(b, dest,
                 asm_choose(b, ZX01_F64, reduce,
                            asm_fp_math(b, ZX_BUILTIN_COS, x, UINT32_MAX), x));
    asm_fp_depth(b, base, asm_choose(b, ZX01_I32, reduce, up, n));
  }
  uint32_t result = asm_fp_math(b, k == ZIRAN_FP_COS ? ZX_BUILTIN_COS : ZX_BUILTIN_SIN,
                                x, UINT32_MAX);
  asm_fp_store(b, top, asm_choose(b, ZX01_F64, reduce, result, x));
}
#endif
