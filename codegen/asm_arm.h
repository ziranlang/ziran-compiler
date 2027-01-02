#ifndef ZIRAN_ASM_ARM_H
#define ZIRAN_ASM_ARM_H

/* Bits 0..30 are guest registers, 32 and up are the live condition predicates.
 * W and X views share a slot. Only the flag producer knows its operand
 * width, so carry the live boolean results across joins and back edges. */
enum { ARM_SLOTS = 32 + ZIRAN_ARM_PREDICATES };

typedef struct {
  uint64_t live;
  uint32_t block, incoming, next;
  unsigned char reached, queued;
} ArmPoint;

static inline uint64_t arm_slot(unsigned reg) {
  return reg == 32 ? 0 : UINT64_C(1) << reg;
}

static inline int arm_carry_in(const ZiranArmStep *r) {
  return (r->op == ZIRAN_ASM_ADD || r->op == ZIRAN_ASM_SUB) &&
         (r->flags & ZIRAN_ARM_CARRY_IN);
}

static inline int arm_product_pair(const ZiranArmStep *r) {
  return r->op == ZIRAN_ASM_IMUL && r->width == 32 && (r->flags & ZIRAN_ARM_MUL_LONG);
}

static inline int arm_shifted(const ZiranArmStep *r) {
  return r->op != ZIRAN_ASM_CMOV && r->transform && r->transform < ZIRAN_ARM_UXTB;
}

static inline int arm_falls(const ZiranArmStep *r) {
  return r->op != ZIRAN_ASM_RETURN &&
         (r->op != ZIRAN_ASM_JUMP || r->predicate != ZIRAN_ARM_ALWAYS);
}

static inline void arm_enqueue(ArmPoint *p, uint32_t i, uint32_t *queue,
                               uint32_t *size) {
  if (!p[i].queued) {
    p[i].queued = 1;
    queue[(*size)++] = i;
  }
}

static inline int arm_partial_flags(const ZiranArmStep *r, unsigned bits) {
  return bits == 32 && (r->flags & ZIRAN_ARM_SET_FLAGS) && r->op != ZIRAN_ASM_ADD &&
         r->op != ZIRAN_ASM_SUB && r->op != ZIRAN_ASM_CMP;
}

/* LO, LS, HI and HS are the four predicates that consume carry. */
enum { ARM_CARRY_TESTS = 15u << 6 };

/* Partial writes need the incoming V for signed comparisons and the
 * incoming C for HI/LS unless the shifter supplied a new carry. */
static inline uint64_t arm_partial_inputs(const ZiranArmStep *r, uint64_t live) {
  unsigned tests = live >> 32;
  unsigned need = tests & ((1u << 13) | (1u << 14));
  if (tests & 0x3c) {
    need |= 1u << 13;
  }
  if (arm_shifted(r)) {
    /* Register counts can wrap to zero, leaving the incoming carry intact. */
    if ((r->operand >> 32) >= ZIRAN_ARM_COUNT_REG || !(r->operand >> 32)) {
      if (tests & ARM_CARRY_TESTS) {
        need |= 1u << 9;
      }
    }
  } else if (r->immediate != ZIRAN_ARM_ROTATED_IMMEDIATE &&
             r->transform != ZIRAN_ARM_RRX) {
    need |= tests & ((1u << 6) | (1u << 9));
    if (tests & ((1u << 7) | (1u << 8))) {
      need |= 1u << 9;
    }
  }
  return (uint64_t)need << 32;
}

static inline void arm_analyze(const ZiranArmStep *rows, ArmPoint *p, uint32_t entry,
                               uint32_t *queue, unsigned bits) {
  uint32_t size = 0;
  p[entry].block = 1;
  arm_enqueue(p, entry, queue, &size);
  for (uint32_t j = 0; j < size; j++) {
    uint32_t i = queue[j];
    const ZiranArmStep *r = rows + i;
    p[i].reached = 1;
    if (r->op == ZIRAN_ASM_JUMP) {
      ArmPoint *dest = p + r->operand;
      dest->block = 1;
      p[i].next = dest->incoming;
      dest->incoming = i + 1;
      arm_enqueue(p, r->operand, queue, &size);
      if (arm_falls(r)) {
        p[i + 1].block = 1;
      }
    }
    if (arm_falls(r)) {
      arm_enqueue(p, i + 1, queue, &size);
    }
  }
  while (size) {
    uint32_t i = queue[--size];
    const ZiranArmStep *r = rows + i;
    p[i].queued = 0;
    uint64_t live = arm_falls(r) ? p[i + 1].live : 0;
    if (r->op == ZIRAN_ASM_JUMP) {
      live |= p[r->operand].live;
      if (r->width) {
        live |= arm_slot(r->left);
      } else if (r->predicate != ZIRAN_ARM_ALWAYS) {
        live |= UINT64_C(1) << (32 + r->predicate);
      }
    } else if (r->op == ZIRAN_ASM_RETURN) {
      live = 1;
    } else {
      uint64_t preserved = arm_partial_flags(r, bits) ? arm_partial_inputs(r, live) : 0;
      if (r->predicate == ZIRAN_ARM_ALWAYS || r->op == ZIRAN_ASM_CMOV) {
        if (r->flags & ZIRAN_ARM_SET_FLAGS) {
          live &= UINT32_MAX;
        }
        live &= ~arm_slot(r->dst);
        if (arm_product_pair(r)) {
          live &= ~arm_slot(r->operand >> 32);
        }
      }
      live |= preserved;
      if (r->transform == ZIRAN_ARM_RRX || arm_carry_in(r)) {
        live |= UINT64_C(1) << (32 + 9);
      }
      if (r->predicate != ZIRAN_ARM_ALWAYS) {
        live |= UINT64_C(1) << (32 + r->predicate);
      }
      if (r->op != ZIRAN_ASM_MOV) {
        live |= arm_slot(r->left);
      }
      if (r->op == ZIRAN_ASM_IMUL && (r->flags & ZIRAN_ARM_MUL_ACC)) {
        live |= arm_slot(r->operand >> 32);
        if (arm_product_pair(r)) {
          live |= arm_slot(r->dst);
        }
      }
      if (!r->immediate) {
        live |= arm_slot((uint32_t)r->operand);
        if (arm_shifted(r) && (r->operand >> 32) >= ZIRAN_ARM_COUNT_REG) {
          live |= arm_slot((r->operand >> 32) - ZIRAN_ARM_COUNT_REG);
        }
      }
    }
    if (live == p[i].live) {
      continue;
    }
    p[i].live = live;
    if (i && p[i - 1].reached && arm_falls(rows + i - 1)) {
      arm_enqueue(p, i - 1, queue, &size);
    }
    for (uint32_t k = p[i].incoming; k; k = p[k - 1].next) {
      arm_enqueue(p, k - 1, queue, &size);
    }
  }
}

static inline IrEdge arm_edge(const ArmPoint *p, const uint32_t *state,
                              uint32_t *args) {
  uint32_t count = 0;
  for (unsigned j = 0; j < ARM_SLOTS; j++) {
    if ((p->live >> j) & 1) {
      args[count++] = state[j];
    }
  }
  return (IrEdge){p->block, count, args};
}

static inline uint32_t arm_read(const AsmWord *w, const uint32_t *state, unsigned reg,
                                unsigned bits) {
  if (reg == 32) {
    return asm_literal(w, 0);
  }
  if (w->bits == bits) {
    return state[reg];
  }
  return ir_append(w->builder, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, state[reg]}, 2);
}

/* Signed addition comparisons depend on N xor V. The unsigned ARM tests
 * use carry set for HS and carry clear for LO, including the zero result. */
static inline uint32_t arm_add_test(const AsmWord *w, unsigned j, uint32_t x,
                                    uint32_t y, uint32_t sum, uint32_t incoming) {
  static const unsigned cc[] = {4, 5, 12, 14, 15, 13, 3, 0, 0, 2};
  if (j < 6 || (incoming == UINT32_MAX && j != 7 && j != 8)) {
    return asm_condition(w, cc[j], ZIRAN_ASM_ADD, x, y, sum);
  }
  uint32_t carry = incoming == UINT32_MAX ? asm_compare(w, 6, sum, x)
                                          : asm_propagate_carry(w, sum, x, incoming);
  if (j == 6 || j == 9) {
    return j == 9 ? carry : ir_append(w->builder, ZX01_NOT, ZX01_BOOL, &carry, 1);
  }
  uint32_t test = asm_compare(w, j == 8, sum, asm_literal(w, 0));
  uint32_t absent = ir_constant(w->builder, ZX01_BOOL, j == 7);
  return ir_append(w->builder, ZX01_SELECT, ZX01_BOOL,
                   (uint32_t[]){carry, test, absent}, 3);
}

static inline uint32_t arm_select(IrBuilder *b, uint32_t type, uint32_t condition,
                                  uint32_t yes, uint32_t no) {
  return ir_append(b, ZX01_SELECT, type, (uint32_t[]){condition, yes, no}, 3);
}

static inline uint32_t arm_alternate(const AsmWord *w, unsigned transform, uint32_t y) {
  switch (transform) {
  case ZIRAN_ARM_INC:
    return asm_binary(w, ZX01_ADD, y, asm_literal(w, 1));
  case ZIRAN_ARM_INV:
    return asm_binary(w, ZX01_XOR, y, asm_literal(w, UINT64_MAX));
  case ZIRAN_ARM_NEG:
    return asm_binary(w, ZX01_SUB, asm_literal(w, 0), y);
  default:
    return y;
  }
}

/* A zero ARM divisor yields zero. Make the divisor safe before emitting
 * UDIV because both operands of a select execute. Unsigned magnitudes also
 * keep MIN / -1 defined, with the result wrapping at the register width. */
static inline uint32_t arm_divide(const AsmWord *w, uint32_t x, uint32_t y, int sign) {
  uint32_t zero = asm_literal(w, 0);
  uint32_t empty = asm_compare(w, 0, y, zero);
  uint32_t negative = 0;
  if (sign) {
    negative = asm_compare(w, 2, asm_binary(w, ZX01_XOR, x, y), zero);
    x = arm_select(w->builder, w->type, asm_compare(w, 2, x, zero),
                   asm_binary(w, ZX01_SUB, zero, x), x);
    y = arm_select(w->builder, w->type, asm_compare(w, 2, y, zero),
                   asm_binary(w, ZX01_SUB, zero, y), y);
  }
  y = arm_select(w->builder, w->type, empty, asm_literal(w, 1), y);
  uint32_t q = asm_binary(w, ZX01_UDIV, x, y);
  if (sign) {
    q = arm_select(w->builder, w->type, negative, asm_binary(w, ZX01_SUB, zero, q), q);
  }
  return arm_select(w->builder, w->type, empty, zero, q);
}

/* Mask before each ZX shift, even for the unselected arm of a select.
 * AArch64 wraps counts at the operand width. ARM32 uses the low byte and
 * saturates non-rotating shifts at 32, replicating the sign for ASR. */
static inline uint32_t arm_shift(const AsmWord *w, unsigned op, unsigned bits,
                                 uint32_t x, uint32_t y) {
  uint32_t mask = asm_literal(w, w->bits - 1);
  uint32_t count = asm_binary(w, ZX01_BAND, y, mask);
  if (op == ZIRAN_ASM_ROR) {
    uint32_t back = asm_binary(w, ZX01_SUB, asm_literal(w, 0), count);
    back = asm_binary(w, ZX01_BAND, back, mask);
    return asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_LSHR, x, count),
                      asm_binary(w, ZX01_SHL, x, back));
  }
  uint32_t shift = op == ZIRAN_ASM_SHL   ? ZX01_SHL
                   : op == ZIRAN_ASM_SHR ? ZX01_LSHR
                                         : ZX01_ASHR;
  uint32_t result = asm_binary(w, shift, x, count);
  if (bits == 64) {
    return result;
  }
  uint32_t low = asm_binary(w, ZX01_BAND, y, asm_literal(w, 255));
  uint32_t fill =
      op == ZIRAN_ASM_SAR ? asm_binary(w, ZX01_ASHR, x, mask) : asm_literal(w, 0);
  return arm_select(w->builder, w->type, asm_compare(w, 7, low, mask), result, fill);
}

/* The final outgoing bit is the edge bit after one fewer shift. This
 * also handles saturation and nonzero multiples of 32 for rotations. */
static inline uint32_t arm_shift_carry(const AsmWord *w, const ZiranArmStep *r,
                                       uint32_t x, uint32_t amount, uint32_t incoming) {
  unsigned count = r->operand >> 32;
  if (!count) {
    return incoming;
  }
  uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1);
  uint32_t low = asm_binary(w, ZX01_BAND, amount, asm_literal(w, 255));
  uint32_t prior = arm_shift(w, r->transform, 32, x, asm_binary(w, ZX01_SUB, low, one));
  uint32_t carry = r->transform == ZIRAN_ASM_SHL
                       ? asm_compare(w, 2, prior, zero)
                       : asm_compare(w, 1, asm_binary(w, ZX01_BAND, prior, one), zero);
  return count < ZIRAN_ARM_COUNT_REG
             ? carry
             : arm_select(w->builder, ZX01_BOOL, asm_compare(w, 0, low, zero), incoming,
                          carry);
}

/* AArch64 ANDS and TST clear carry and overflow. Signed conditions
 * therefore compare the masked result with zero, and LO and LS hold. */
static inline uint32_t arm_logical_test(const AsmWord *w, unsigned j, uint32_t result) {
  if (j < 6 || j == 11 || j == 12) {
    unsigned pred = j < 6 ? j : j == 11 ? 2 : 5;
    return asm_compare(w, pred, result, asm_literal(w, 0));
  }
  return ir_constant(w->builder, ZX01_BOOL, j == 6 || j == 7 || j == 14);
}

static inline uint32_t arm_bits(const AsmWord *w, unsigned op, uint32_t x) {
  if (op == ZIRAN_ARM_ABS || op == ZIRAN_ARM_CLS) {
    /* Invert negative inputs for CLS. Subtracting the sign mask also
     * completes an absolute value, including signed minimum modulo 2^N. */
    uint32_t sign = asm_binary(w, ZX01_ASHR, x, asm_literal(w, w->bits - 1));
    x = asm_binary(w, ZX01_XOR, x, sign);
    if (op == ZIRAN_ARM_ABS) {
      return asm_binary(w, ZX01_SUB, x, sign);
    }
  }
  if (op == ZIRAN_ARM_CLZ || op == ZIRAN_ARM_CLS || op == ZIRAN_ARM_CTZ) {
    unsigned width = w->bits - (op == ZIRAN_ARM_CLS);
    uint32_t zero = asm_literal(w, 0), empty = asm_compare(w, 0, x, zero);
    uint32_t pos = asm_bit_index(w, x, w->bits, op == ZIRAN_ARM_CTZ, zero);
    if (op != ZIRAN_ARM_CTZ) {
      pos = asm_binary(w, ZX01_SUB, asm_literal(w, width - 1), pos);
    }
    return arm_select(w->builder, w->type, empty, asm_literal(w, width), pos);
  }
  /* Merge adjacent fields in parallel. CNT adds their populations, while
   * RBIT and REV swap them up to the selected group size. */
  unsigned group = op == ZIRAN_ARM_REVSH || op == ZIRAN_ARM_REV16 ? 16
                   : op == ZIRAN_ARM_REV32                        ? 32
                                                                  : w->bits;
  for (unsigned n = op == ZIRAN_ARM_CNT || op == ZIRAN_ARM_RBIT ? 1 : 8; n < group;
       n *= 2) {
    uint32_t mask = asm_literal(w, UINT64_MAX / ((UINT64_C(1) << n) + 1));
    uint32_t shift = asm_literal(w, n);
    uint32_t low = asm_binary(w, ZX01_BAND, x, mask);
    uint32_t high = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_LSHR, x, shift), mask);
    x = op == ZIRAN_ARM_CNT
            ? asm_binary(w, ZX01_ADD, low, high)
            : asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_SHL, low, shift), high);
  }
  if (op == ZIRAN_ARM_REVSH) {
    uint32_t shift = asm_literal(w, 16);
    x = asm_binary(w, ZX01_ASHR, asm_binary(w, ZX01_SHL, x, shift), shift);
  }
  return x;
}

/* Rebuild only live tests. Snapshot the predicate and carry before any
 * writes so a predicated operation observes the old flags throughout. */
static inline void arm_write_nz(const AsmWord *w, const ZiranArmStep *r,
                                uint32_t result, uint32_t *state, uint64_t after,
                                uint32_t shifted_carry) {
  unsigned tests = after >> 32;
  if (!tests) {
    return;
  }
  IrBuilder *b = w->builder;
  int guarded = r->predicate != ZIRAN_ARM_ALWAYS;
  uint32_t guard = guarded ? state[32 + r->predicate] : UINT32_MAX;
  int rotated = r->immediate == ZIRAN_ARM_ROTATED_IMMEDIATE;
  uint32_t carry = shifted_carry != UINT32_MAX ? shifted_carry
                   : rotated ? ir_constant(b, ZX01_BOOL, r->operand >> 31)
                             : state[32 + 9];
  uint32_t zero = asm_literal(w, 0);
  for (unsigned j = 0; j <= 12; ++j) {
    if (!(tests & (1u << j)) || j == ZIRAN_ARM_ALWAYS) {
      continue;
    }
    uint32_t test;
    if (j == 6 || j == 9) {
      if (!rotated && shifted_carry == UINT32_MAX) {
        continue;
      }
      test = j == 9 ? carry : ir_append(b, ZX01_NOT, ZX01_BOOL, &carry, 1);
    } else if (j == 7 || j == 8) {
      test = arm_select(b, ZX01_BOOL, carry, asm_compare(w, j == 8, result, zero),
                        ir_constant(b, ZX01_BOOL, j == 7));
    } else if (j >= 2 && j <= 5) {
      /* With V set, LT means nonnegative and GT means strictly negative. */
      static const unsigned overflow[] = {5, 5, 2, 2};
      test = arm_select(b, ZX01_BOOL, state[32 + 13],
                        asm_compare(w, overflow[j - 2], result, zero),
                        asm_compare(w, j, result, zero));
    } else {
      test = asm_compare(w, j < 2 ? j : j == 11 ? 2 : 5, result, zero);
    }
    state[32 + j] =
        guarded ? arm_select(b, ZX01_BOOL, guard, test, state[32 + j]) : test;
  }
}

/* Compute the full product and read the accumulator before either output
 * is written. ARM32 long forms can alias either factor with either result. */
static inline void arm_product(IrBuilder *b, const ZiranArmStep *r, unsigned bits,
                               uint32_t *state, uint64_t after) {
  int widen = r->flags & ZIRAN_ARM_MUL_LONG, sign = r->flags & ZIRAN_ARM_MUL_SIGNED;
  unsigned extra = r->operand >> 32;
  AsmWord input = {b, widen || r->width == 32 ? ZX01_I32 : ZX01_I64,
                   widen ? 32 : r->width};
  AsmWord w = widen ? (AsmWord){b, ZX01_I64, 64} : input;
  uint32_t x = arm_read(&input, state, r->left, bits);
  uint32_t y = arm_read(&input, state, (uint32_t)r->operand, bits);
  if (widen) {
    unsigned conversion = sign ? 1 : 2;
    x = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){conversion, x}, 2);
    y = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){conversion, y}, 2);
  }
  uint32_t result;
  if (r->flags & ZIRAN_ARM_MUL_HIGH) {
    result = asm_upper_product(&w, x, y);
    if (sign) {
      result = asm_signed_upper_product(&w, x, y, result, 64);
    }
  } else {
    result = asm_binary(&w, ZX01_MUL, x, y);
  }
  if (r->flags & (ZIRAN_ARM_MUL_ACC | ZIRAN_ARM_MUL_SUB)) {
    uint32_t acc;
    if (!(r->flags & ZIRAN_ARM_MUL_ACC)) {
      acc = asm_literal(&w, 0);
    } else if (arm_product_pair(r)) {
      uint32_t lo =
          ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, state[r->dst]}, 2);
      uint32_t hi =
          ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, state[extra]}, 2);
      acc = asm_binary(&w, ZX01_BOR, lo,
                       asm_binary(&w, ZX01_SHL, hi, asm_literal(&w, 32)));
    } else {
      acc = arm_read(&w, state, extra, bits);
    }
    result =
        asm_binary(&w, r->flags & ZIRAN_ARM_MUL_SUB ? ZX01_SUB : ZX01_ADD, acc, result);
  }
  uint32_t full = result;
  int guarded = r->predicate != ZIRAN_ARM_ALWAYS;
  if (arm_product_pair(r)) {
    uint32_t hi = asm_binary(&w, ZX01_LSHR, result, asm_literal(&w, 32));
    hi = ir_append(b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, hi}, 2);
    result = ir_append(b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, result}, 2);
    if (guarded && (after & arm_slot(extra))) {
      hi = arm_select(b, ZX01_I32, state[32 + r->predicate], hi, state[extra]);
    }
    state[extra] = hi;
  }
  if (r->dst != 32) {
    if (guarded && (after & arm_slot(r->dst))) {
      result = arm_select(b, ZX01_I32, state[32 + r->predicate], result, state[r->dst]);
    }
    state[r->dst] = r->width == bits ? result
                                     : ir_append(b, ZX01_CONVERT, ZX01_I64,
                                                 (uint32_t[]){2, result}, 2);
  }
  if (r->flags & ZIRAN_ARM_SET_FLAGS) {
    arm_write_nz(&w, r, full, state, after, UINT32_MAX);
  }
}

static inline void arm_operation(IrBuilder *b, const ZiranArmStep *r, unsigned bits,
                                 uint32_t *state, uint64_t after) {
  if (r->op == ZIRAN_ASM_IMUL && r->flags) {
    arm_product(b, r, bits, state, after);
    return;
  }
  AsmWord w = {b, r->width == 64 ? ZX01_I64 : ZX01_I32, r->width};
  int field = r->transform == ZIRAN_ARM_FIELD_U || r->transform == ZIRAN_ARM_FIELD_S;
  uint32_t y = r->immediate ? asm_literal(&w, field ? (uint32_t)r->operand : r->operand)
                            : arm_read(&w, state, (uint32_t)r->operand, bits);
  uint32_t shifted_carry = UINT32_MAX;
  int need_carry = arm_partial_flags(r, bits) && ((after >> 32) & ARM_CARRY_TESTS);
  uint64_t preserve = 0;
  if (field) {
    unsigned src = (r->operand >> 32) & 255, dst = (r->operand >> 40) & 255;
    unsigned width = r->operand >> 48;
    if (src) {
      y = asm_binary(&w, ZX01_LSHR, y, asm_literal(&w, src));
    }
    if (r->transform == ZIRAN_ARM_FIELD_S && width < w.bits) {
      uint32_t offset = asm_literal(&w, w.bits - width);
      y = asm_binary(&w, ZX01_ASHR, asm_binary(&w, ZX01_SHL, y, offset), offset);
    } else if (!r->immediate) {
      y = asm_slice(&w, y, 0, width);
    }
    if (dst) {
      y = asm_binary(&w, ZX01_SHL, y, asm_literal(&w, dst));
    }
    preserve = ~(asm_mask(width) << dst);
  } else if (r->transform == ZIRAN_ARM_EXTR) {
    /* Extract from left:y. A zero shift takes y directly and never emits
     * a shift by the word width. Both operands precede the writeback. */
    unsigned shift = r->operand >> 32;
    if (shift) {
      uint32_t x = arm_read(&w, state, r->left, bits);
      uint32_t hi = asm_binary(&w, ZX01_SHL, x, asm_literal(&w, w.bits - shift));
      y = asm_binary(&w, ZX01_BOR, hi,
                     asm_binary(&w, ZX01_LSHR, y, asm_literal(&w, shift)));
    }
  } else if (r->transform == ZIRAN_ARM_RRX) {
    uint32_t one = asm_literal(&w, 1), zero = asm_literal(&w, 0);
    if (need_carry) {
      shifted_carry = asm_compare(&w, 1, asm_binary(&w, ZX01_BAND, y, one), zero);
    }
    uint32_t top =
        arm_select(b, w.type, state[32 + 9], asm_literal(&w, UINT32_C(1) << 31), zero);
    y = asm_binary(&w, ZX01_BOR, top, asm_binary(&w, ZX01_LSHR, y, one));
  } else if (r->transform >= ZIRAN_ARM_CLZ) {
    y = arm_bits(&w, r->transform, y);
  } else if (r->transform >= ZIRAN_ARM_UXTB) {
    unsigned width = 8u << ((r->transform - ZIRAN_ARM_UXTB) & 3);
    if (width < w.bits) {
      if (r->transform >= ZIRAN_ARM_SXTB) {
        uint32_t offset = asm_literal(&w, w.bits - width);
        y = asm_binary(&w, ZX01_ASHR, asm_binary(&w, ZX01_SHL, y, offset), offset);
      } else {
        y = asm_slice(&w, y, 0, width);
      }
    }
    if (r->operand >> 32) {
      y = asm_binary(&w, ZX01_SHL, y, asm_literal(&w, r->operand >> 32));
    }
  } else if (arm_shifted(r)) {
    unsigned count = r->operand >> 32;
    uint32_t amount = count >= ZIRAN_ARM_COUNT_REG
                          ? arm_read(&w, state, count - ZIRAN_ARM_COUNT_REG, bits)
                          : asm_literal(&w, count);
    if (need_carry) {
      shifted_carry = arm_shift_carry(&w, r, y, amount, state[32 + 9]);
    }
    y = arm_shift(&w, r->transform, bits, y, amount);
  }
  if (r->flags & ZIRAN_ARM_INVERT_RIGHT) {
    y = asm_binary(&w, ZX01_XOR, y, asm_literal(&w, UINT64_MAX));
  }
  /* Snapshot the incoming predicate before a conditional flag write. */
  int guarded = r->predicate != ZIRAN_ARM_ALWAYS;
  uint32_t guard = guarded ? state[32 + r->predicate] : UINT32_MAX;
  uint32_t result = y;
  if (r->op != ZIRAN_ASM_MOV && r->transform != ZIRAN_ARM_EXTR) {
    uint32_t x = arm_read(&w, state, r->left, bits);
    if (field) {
      x = asm_binary(&w, ZX01_BAND, x, asm_literal(&w, preserve));
    }
    static const uint32_t ops[] = {
        [ZIRAN_ASM_ADD] = ZX01_ADD,  [ZIRAN_ASM_SUB] = ZX01_SUB,
        [ZIRAN_ASM_AND] = ZX01_BAND, [ZIRAN_ASM_OR] = ZX01_BOR,
        [ZIRAN_ASM_XOR] = ZX01_XOR,  [ZIRAN_ASM_IMUL] = ZX01_MUL};
    unsigned arithmetic = r->op;
    uint32_t incoming = UINT32_MAX;
    if (r->op == ZIRAN_ASM_SUB && (r->flags & ZIRAN_ARM_REVERSE)) {
      uint32_t tmp = x;
      x = y;
      y = tmp;
    }
    if (arm_carry_in(r)) {
      /* SBC is x + ~y + C. Keep the two addends separate for overflow. */
      incoming = state[32 + 9];
      if (r->op == ZIRAN_ASM_SUB) {
        y = asm_binary(&w, ZX01_XOR, y, asm_literal(&w, UINT64_MAX));
      }
      arithmetic = ZIRAN_ASM_ADD;
      uint32_t c =
          arm_select(b, w.type, incoming, asm_literal(&w, 1), asm_literal(&w, 0));
      result = asm_binary(&w, ZX01_ADD, asm_binary(&w, ZX01_ADD, x, y), c);
    } else if (r->op == ZIRAN_ASM_CMOV) {
      result = guarded
                   ? arm_select(b, w.type, guard, x, arm_alternate(&w, r->transform, y))
                   : x;
      guarded = 0;
    } else if (r->op == ZIRAN_ASM_DIV) {
      result = arm_divide(&w, x, y, r->flags & ZIRAN_ARM_SIGNED_DIV);
    } else if (asm_is_shift(r->op) || r->op == ZIRAN_ASM_ROR) {
      result = arm_shift(&w, r->op, bits, x, y);
    } else if (r->op == ZIRAN_ASM_CMP) {
      if (after >> (33 + ZIRAN_ARM_ALWAYS)) {
        result = asm_binary(&w, ZX01_SUB, x, y);
      }
    } else {
      result = asm_binary(&w, ops[r->op], x, y);
    }
    if ((r->flags & ZIRAN_ARM_SET_FLAGS) && !arm_partial_flags(r, bits)) {
      for (unsigned j = 0; j < ZIRAN_ARM_PREDICATES; j++) {
        if (j != ZIRAN_ARM_ALWAYS && ((after >> (32 + j)) & 1)) {
          static const unsigned extra[] = {8, 9, 0, 1};
          uint32_t test = r->op == ZIRAN_ASM_AND ? arm_logical_test(&w, j, result)
                          : j > ZIRAN_ARM_ALWAYS
                              ? asm_condition(&w, extra[j - ZIRAN_ARM_ALWAYS - 1],
                                              arithmetic, x, y, result)
                          : arithmetic == ZIRAN_ASM_ADD
                              ? arm_add_test(&w, j, x, y, result, incoming)
                              : asm_compare(&w, j, x, y);
          state[32 + j] =
              guarded ? arm_select(b, ZX01_BOOL, guard, test, state[32 + j]) : test;
        }
      }
    }
  }
  if (arm_partial_flags(r, bits)) {
    arm_write_nz(&w, r, result, state, after, shifted_carry);
  }
  if (r->dst != 32) {
    if (guarded && (after & arm_slot(r->dst))) {
      result = arm_select(b, w.type, guard, result, state[r->dst]);
    }
    state[r->dst] = r->width == bits ? result
                                     : ir_append(b, ZX01_CONVERT, ZX01_I64,
                                                 (uint32_t[]){2, result}, 2);
  }
}

static inline int asm_arm_emit(void *context, const ZiranArmStep *rows, size_t count,
                               unsigned entry, unsigned bits) {
  ASM_GRAPH_BEGIN(count);
  AsmOutput *out = context;
  ArmPoint *p = calloc(count, sizeof *p);
  uint32_t *queue = malloc(count * sizeof *queue);
  IrSignature *sig = calloc(count + 1, sizeof *sig);
  if (!p || !queue || !sig) {
    zx_error("cannot allocate ARM flow graph");
  }
  arm_analyze(rows, p, entry, queue, bits);
  free(queue);
  uint32_t blocks = 1, types[ARM_SLOTS], type = bits == 64 ? ZX01_I64 : ZX01_I32;
  for (unsigned j = 0; j < ARM_SLOTS; j++) {
    types[j] = j < 32 ? type : ZX01_BOOL;
  }
  for (size_t i = 0; i < count; i++) {
    if (p[i].block) {
      unsigned regs = 0, flags = 0;
      for (unsigned j = 0; j < ARM_SLOTS; j++) {
        if ((p[i].live >> j) & 1) {
          if (j < 32) {
            regs++;
          } else {
            flags++;
          }
        }
      }
      p[i].block = blocks;
      sig[blocks++] = (IrSignature){types + 32 - regs, regs + flags};
    }
  }
  IrBuilder b = ir_begin(&out->fn->body, out->types, ZX01_I32, sig, blocks);
  ir_position(&b, 0);
  uint32_t state[ARM_SLOTS] = {0}, yes[ARM_SLOTS], no[ARM_SLOTS];
  /* Initial NZCV is 0000 in both guest ABIs. */
  static const unsigned initial[] = {0, 1, 0, 0, 1, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1};
  for (unsigned j = 0; j < ARM_SLOTS; j++) {
    if ((p[entry].live >> j) & 1) {
      state[j] = ir_constant(&b, types[j], j < 32 ? 0 : initial[j - 32]);
    }
  }
  ir_transfer(&b, UINT32_MAX, arm_edge(p + entry, state, yes), (IrEdge){0});
  for (size_t i = 0; i < count; i++) {
    if (!p[i].reached) {
      continue;
    }
    if (p[i].block) {
      uint32_t first = ir_position(&b, p[i].block);
      for (unsigned j = 0; j < ARM_SLOTS; j++) {
        if ((p[i].live >> j) & 1) {
          state[j] = first++;
        }
      }
    }
    const ZiranArmStep *r = rows + i;
    if (r->op == ZIRAN_ASM_RETURN) {
      AsmWord w = {&b, ZX01_I32, 32};
      ir_return(&b, asm_binary(&w, ZX01_BAND, arm_read(&w, state, 0, bits),
                               asm_literal(&w, 255)));
    } else if (r->op == ZIRAN_ASM_JUMP) {
      IrEdge taken = arm_edge(p + r->operand, state, yes);
      if (r->predicate == ZIRAN_ARM_ALWAYS) {
        ir_transfer(&b, UINT32_MAX, taken, (IrEdge){0});
      } else {
        uint32_t test;
        if (r->width) {
          AsmWord w = {&b, r->width == 64 ? ZX01_I64 : ZX01_I32, r->width};
          uint32_t value = arm_read(&w, state, r->left, bits);
          if (r->immediate) {
            value = asm_binary(&w, ZX01_BAND, value,
                               asm_literal(&w, UINT64_C(1) << (r->immediate - 1)));
          }
          test = asm_compare(&w, r->predicate, value, asm_literal(&w, 0));
        } else {
          test = state[32 + r->predicate];
        }
        ir_transfer(&b, test, taken, arm_edge(p + i + 1, state, no));
      }
    } else {
      arm_operation(&b, r, bits, state, p[i + 1].live);
      if (p[i + 1].block) {
        ir_transfer(&b, UINT32_MAX, arm_edge(p + i + 1, state, yes), (IrEdge){0});
      }
    }
  }
  out->fn->values = ir_finish(&b);
  free(sig);
  free(p);
  ASM_GRAPH_END();
  return 1;
}
#endif
