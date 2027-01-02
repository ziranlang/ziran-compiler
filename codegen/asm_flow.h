#ifndef ZIRAN_ASM_FLOW_H
#define ZIRAN_ASM_FLOW_H
#include "asm_ir.h"
#include "encode.h"

/* Bits 0..15 are i32 registers. Bits 16..31 are bool condition results.
 * Define only predicates observed before the next flag-setting instruction. */
typedef struct {
  uint32_t live, block, incoming, next;
  unsigned char leader, reached, queued;
} AsmPoint;

static inline uint32_t asm_bit(unsigned i) {
  return UINT32_C(1) << i;
}

static inline uint32_t asm_binary(IrBuilder *b, uint32_t op, uint32_t x, uint32_t y) {
  ir_expect(b, x, ZX01_I32);
  ir_expect(b, y, ZX01_I32);
  return ir_append(b, op, ZX01_I32, (uint32_t[]){x, y}, 2);
}

static inline uint32_t asm_compare(IrBuilder *b, uint32_t pred, uint32_t x,
                                   uint32_t y) {
  ir_expect(b, x, ZX01_I32);
  ir_expect(b, y, ZX01_I32);
  return ir_append(b, ZX01_COMPARE, ZX01_BOOL, (uint32_t[]){pred, x, y}, 3);
}

/* For subtraction, use the unmodified inputs for signed and unsigned
 * comparisons. For addition derive carry from the wrapped unsigned sum.
 * All other flag tests below operate on the sign bit of an i32 mask. */
static inline uint32_t asm_condition(IrBuilder *b, unsigned cc, unsigned op, uint32_t x,
                                     uint32_t y, uint32_t r) {
  int sub = op == ZIRAN_ASM_SUB || op == ZIRAN_ASM_CMP;
  int add = op == ZIRAN_ASM_ADD;
  static const unsigned pred[16] = {0, 0, 6, 9, 0, 1, 7, 8, 0, 0, 0, 0, 2, 5, 3, 4};
  if (sub && ((cc >= 2 && cc <= 7) || cc >= 12)) {
    return asm_compare(b, pred[cc], x, y);
  }
  uint32_t zero = asm_ir_const(b, 0);
  if (cc == 4 || cc == 5) {
    return asm_compare(b, cc - 4, r, zero);
  }
  if (cc == 8 || cc == 9) {
    return asm_compare(b, cc == 8 ? 2 : 5, r, zero);
  }
  if (cc == 10 || cc == 11) {
    for (unsigned shift = 4; shift; shift >>= 1) {
      uint32_t high = asm_binary(b, ZX01_LSHR, r, asm_ir_const(b, shift));
      r = asm_binary(b, ZX01_XOR, r, high);
    }
    return asm_compare(b, cc - 10, asm_binary(b, ZX01_BAND, r, asm_ir_const(b, 1)),
                       zero);
  }
  if (!add && !sub) {
    if (cc < 4) {
      return ir_constant(b, ZX01_BOOL, cc & 1);
    }
    return asm_compare(b, pred[cc], r, zero);
  }
  if (cc == 2 || cc == 3) {
    return asm_compare(b, pred[cc], r, x);
  }
  uint32_t mask;
  if (cc == 6 || cc == 7) {
    uint32_t both = asm_binary(b, ZX01_BAND, x, y);
    uint32_t either = asm_binary(b, ZX01_BOR, x, y);
    uint32_t inverse = asm_binary(b, ZX01_XOR, r, asm_ir_const(b, UINT32_MAX));
    mask = asm_binary(b, ZX01_BOR, both, asm_binary(b, ZX01_BAND, either, inverse));
  } else {
    uint32_t left = asm_binary(b, ZX01_XOR, x, r);
    uint32_t right = asm_binary(b, ZX01_XOR, sub ? x : r, y);
    mask = asm_binary(b, ZX01_BAND, left, right);
    if (cc >= 12) {
      mask = asm_binary(b, ZX01_XOR, r, mask);
    }
  }
  if (cc == 6 || cc == 7 || cc >= 14) {
    uint32_t negative = asm_binary(b, ZX01_SUB, zero, r);
    uint32_t nonzero = asm_binary(b, ZX01_BOR, r, negative);
    uint32_t iszero = asm_binary(b, ZX01_XOR, nonzero, asm_ir_const(b, UINT32_MAX));
    mask = asm_binary(b, ZX01_BOR, mask, iszero);
  }
  return asm_compare(b, cc & 1 ? 5 : 2, mask, zero);
}

/* Only byte registers 16..19 select the high byte. Read both operands
 * before merging a write, since they can alias the same underlying GPR. */
static inline uint32_t asm_slice(IrBuilder *b, uint32_t value, unsigned reg,
                                 unsigned width) {
  if (width == 32) {
    return value;
  }
  if (reg >= 16) {
    value = asm_binary(b, ZX01_LSHR, value, asm_ir_const(b, 8));
  }
  return asm_binary(b, ZX01_BAND, value, asm_ir_const(b, asm_bit(width) - 1));
}

static inline uint32_t asm_merge(IrBuilder *b, uint32_t old, uint32_t value,
                                 unsigned reg, unsigned width) {
  if (width == 32) {
    return value;
  }
  unsigned shift = reg >= 16 ? 8 : 0;
  uint32_t keep = ~((asm_bit(width) - 1) << shift);
  uint32_t other = asm_binary(b, ZX01_BAND, old, asm_ir_const(b, keep));
  if (shift) {
    value = asm_binary(b, ZX01_SHL, value, asm_ir_const(b, shift));
  }
  return asm_binary(b, ZX01_BOR, other, value);
}

static inline int asm_falls(const ZiranAsmStep *s) {
  return s->op != ZIRAN_ASM_RETURN && !(s->op == ZIRAN_ASM_JUMP && s->condition == 16);
}

static inline uint32_t asm_live_in(const ZiranAsmStep *s, uint32_t out) {
  if (s->op == ZIRAN_ASM_RETURN) {
    return 1;
  }
  if (s->op == ZIRAN_ASM_JUMP) {
    return s->condition == 16 ? out : out | asm_bit(16 + s->condition);
  }
  uint32_t dst = asm_bit(s->reg & 15);
  if (s->op == ZIRAN_ASM_MOV) {
    out = s->condition == 32 ? out & ~dst : out | dst;
  } else {
    out = (out & 65535) | dst;
  }
  return s->immediate ? out : out | asm_bit(s->operand & 15);
}

static inline IrEdge asm_edge(const AsmPoint *p, const uint32_t *state,
                              uint32_t *args) {
  uint32_t n = 0;
  for (unsigned i = 0; i < 32; ++i) {
    if (p->live & asm_bit(i)) {
      args[n++] = state[i];
    }
  }
  return (IrEdge){p->block, n, args};
}

typedef struct {
  IrFunction *fn;
  IrWords *types;
} AsmOutput;

static inline int asm_flow_emit(void *context, const ZiranAsmStep *s, size_t n) {
  AsmOutput *out = context;
  AsmPoint *p = calloc(n, sizeof *p);
  uint32_t *queue = malloc(n * sizeof *queue);
  if (!p || !queue) {
    zx_error("cannot allocate assembly control flow");
  }
  /* First discover reachable instructions and build the reverse branch lists.
   * A fallthrough predecessor is always the immediately preceding step. */
  uint32_t used = 1;
  queue[0] = 0;
  p[0].leader = p[0].reached = 1;
  for (uint32_t k = 0; k < used; k++) {
    uint32_t i = queue[k];
    p[i].queued = 1;
    if (s[i].op == ZIRAN_ASM_JUMP) {
      uint32_t t = s[i].operand;
      p[t].leader = 1;
      p[i].next = p[t].incoming;
      p[t].incoming = i + 1;
      if (!p[t].reached) {
        p[t].reached = 1;
        queue[used++] = t;
      }
      if (i + 1 < n) {
        p[i + 1].leader = 1;
      }
    }
    if (asm_falls(s + i)) {
      if (i + 1 >= n) {
        goto invalid;
      }
      if (!p[i + 1].reached) {
        p[i + 1].reached = 1;
        queue[used++] = i + 1;
      }
    }
  }
  while (used) {
    uint32_t i = queue[--used];
    p[i].queued = 0;
    uint32_t live = asm_falls(s + i) ? p[i + 1].live : 0;
    if (s[i].op == ZIRAN_ASM_JUMP) {
      live |= p[s[i].operand].live;
    }
    live = asm_live_in(s + i, live);
    if (live == p[i].live) {
      continue;
    }
    p[i].live = live;
    if (i && p[i - 1].reached && asm_falls(s + i - 1) && !p[i - 1].queued) {
      p[i - 1].queued = 1;
      queue[used++] = i - 1;
    }
    for (uint32_t at = p[i].incoming; at; at = p[at - 1].next) {
      if (!p[at - 1].queued) {
        p[at - 1].queued = 1;
        queue[used++] = at - 1;
      }
    }
  }
  /* Incoming arithmetic flags have no defined value at function entry. */
  if (p[0].live >> 16) {
    goto invalid;
  }
  uint32_t blocks = 1;
  for (size_t i = 0; i < n; ++i) {
    if (p[i].reached && p[i].leader) {
      p[i].block = blocks++;
    }
  }
  IrSignature *sig = calloc(blocks, sizeof *sig);
  if (!sig) {
    zx_error("cannot allocate assembly signatures");
  }
  uint32_t kinds[32];
  for (unsigned j = 0; j < 32; j++) {
    kinds[j] = j < 16 ? ZX01_I32 : ZX01_BOOL;
  }
  for (size_t i = 0; i < n; ++i) {
    if (p[i].block) {
      unsigned regs = 0, flags = 0;
      for (unsigned j = 0; j < 16; j++) {
        regs += !!(p[i].live & asm_bit(j));
        flags += !!(p[i].live & asm_bit(16 + j));
      }
      sig[p[i].block] = (IrSignature){kinds + 16 - regs, regs + flags};
    }
  }
  IrBuilder b = ir_begin(&out->fn->body, out->types, ZX01_I32, sig, blocks);
  ir_position(&b, 0);
  uint32_t state[32] = {0}, yes[32], no[32];
  uint32_t zero = asm_ir_const(&b, 0);
  for (unsigned j = 0; j < 16; j++) {
    state[j] = zero;
  }
  if (p[0].live & asm_bit(4)) {
    state[4] = asm_ir_const(&b, 32768);
  }
  ir_transfer(&b, UINT32_MAX, asm_edge(p, state, yes), (IrEdge){0});
  for (size_t i = 0; i < n; i++) {
    if (!p[i].reached) {
      continue;
    }
    if (p[i].block) {
      uint32_t first = ir_position(&b, p[i].block);
      for (unsigned j = 0; j < 32; j++) {
        if (p[i].live & asm_bit(j)) {
          state[j] = first++;
        }
      }
    }
    unsigned op = s[i].op;
    if (op == ZIRAN_ASM_RETURN) {
      ir_return(&b, state[0]);
    } else if (op == ZIRAN_ASM_JUMP) {
      unsigned cc = s[i].condition;
      IrEdge taken = asm_edge(p + s[i].operand, state, yes);
      if (cc == 16) {
        ir_transfer(&b, UINT32_MAX, taken, (IrEdge){0});
      } else {
        ir_transfer(&b, state[16 + cc], taken, asm_edge(p + i + 1, state, no));
      }
    } else {
      unsigned width = s[i].condition, reg = s[i].reg & 15;
      uint32_t old = state[reg];
      uint32_t y = s[i].immediate
                       ? asm_ir_const(&b, s[i].operand & (UINT32_MAX >> (32 - width)))
                       : asm_slice(&b, state[s[i].operand & 15], s[i].operand, width);
      if (op == ZIRAN_ASM_MOV) {
        state[reg] = asm_merge(&b, old, y, s[i].reg, width);
      } else {
        static const unsigned codes[] = {0,         ZX01_ADD, ZX01_SUB, ZX01_SUB,
                                         ZX01_BAND, ZX01_BOR, ZX01_XOR, ZX01_BAND};
        uint32_t x = asm_slice(&b, old, s[i].reg, width);
        uint32_t r = asm_slice(&b, asm_binary(&b, codes[op], x, y), 0, width);
        if (op != ZIRAN_ASM_CMP && op != ZIRAN_ASM_TEST) {
          state[reg] = asm_merge(&b, old, r, s[i].reg, width);
        }
        /* Left alignment preserves the carry, signed order and overflow of
         * narrow arithmetic. Parity always observes the low byte instead. */
        uint32_t live = p[i + 1].live >> 16;
        for (unsigned cc = 0; live; cc++, live >>= 1) {
          if (!(live & 1)) {
            continue;
          }
          uint32_t left = x, right = y, result = r;
          if (width < 32 && cc != 10 && cc != 11) {
            uint32_t shift = asm_ir_const(&b, 32 - width);
            left = asm_binary(&b, ZX01_SHL, x, shift);
            right = asm_binary(&b, ZX01_SHL, y, shift);
            result = asm_binary(&b, ZX01_SHL, r, shift);
          }
          state[16 + cc] = asm_condition(&b, cc, op, left, right, result);
        }
      }
      if (p[i + 1].block) {
        ir_transfer(&b, UINT32_MAX, asm_edge(p + i + 1, state, yes), (IrEdge){0});
      }
    }
  }
  out->fn->values = ir_finish(&b);
  free(sig);
  free(queue);
  free(p);
  return 1;
invalid:
  free(queue);
  free(p);
  return 0;
}

static inline int asm_ir_flow(const char *source, size_t length, int intel,
                              IrFunction *fn, IrWords *types, char *error,
                              size_t capacity) {
  AsmOutput output = {fn, types};
  ZiranAsmFlow flow = {2, &output, asm_flow_emit};
  return ziran_asm_flow_x86_64(source, length, intel, &flow, error, capacity);
}
#endif
