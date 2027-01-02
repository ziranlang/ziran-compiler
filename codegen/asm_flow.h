#ifndef ZIRAN_ASM_FLOW_H
#define ZIRAN_ASM_FLOW_H
#include "asm_ir.h"
#include "encode.h"

/* Bits 0..15 are integer registers. Bits 16..31 are bool condition results.
 * Define only predicates observed before the next flag-setting instruction. */
typedef struct {
  uint32_t live, block, incoming, next;
  unsigned char leader, reached, queued, direction;
} AsmPoint;

static inline uint32_t asm_bit(unsigned i) {
  return UINT32_C(1) << i;
}

typedef struct {
  IrBuilder *builder;
  uint32_t type;
  unsigned bits;
} AsmWord;

static inline uint64_t asm_mask(unsigned width) {
  return UINT64_MAX >> (64 - width);
}

static inline uint32_t asm_literal(const AsmWord *word, uint64_t bits) {
  return ir_constant(word->builder, word->type, bits & asm_mask(word->bits));
}

static inline uint32_t asm_binary(const AsmWord *b, uint32_t op, uint32_t x,
                                  uint32_t y) {
  ir_expect(b->builder, x, b->type);
  ir_expect(b->builder, y, b->type);
  return ir_append(b->builder, op, b->type, (uint32_t[]){x, y}, 2);
}

static inline uint32_t asm_compare(const AsmWord *b, uint32_t pred, uint32_t x,
                                   uint32_t y) {
  ir_expect(b->builder, x, b->type);
  ir_expect(b->builder, y, b->type);
  return ir_append(b->builder, ZX01_COMPARE, ZX01_BOOL, (uint32_t[]){pred, x, y}, 3);
}

/* For subtraction, use the unmodified inputs for signed and unsigned
 * comparisons. For addition derive carry from the wrapped unsigned sum.
 * All other flag tests below operate on the sign bit of a register-width mask. */
static inline uint32_t asm_condition(const AsmWord *b, unsigned cc, unsigned op,
                                     uint32_t x, uint32_t y, uint32_t r) {
  int sub = op == ZIRAN_ASM_SUB || op == ZIRAN_ASM_CMP;
  int add = op == ZIRAN_ASM_ADD;
  static const unsigned pred[16] = {0, 0, 6, 9, 0, 1, 7, 8, 0, 0, 0, 0, 2, 5, 3, 4};
  if (sub && ((cc >= 2 && cc <= 7) || cc >= 12)) {
    return asm_compare(b, pred[cc], x, y);
  }
  uint32_t zero = asm_literal(b, 0);
  if (cc == 4 || cc == 5) {
    return asm_compare(b, cc - 4, r, zero);
  }
  if (cc == 8 || cc == 9) {
    return asm_compare(b, cc == 8 ? 2 : 5, r, zero);
  }
  if (cc == 10 || cc == 11) {
    for (unsigned shift = 4; shift; shift >>= 1) {
      uint32_t high = asm_binary(b, ZX01_LSHR, r, asm_literal(b, shift));
      r = asm_binary(b, ZX01_XOR, r, high);
    }
    return asm_compare(b, cc - 10, asm_binary(b, ZX01_BAND, r, asm_literal(b, 1)),
                       zero);
  }
  if (!add && !sub) {
    if (cc < 4) {
      return ir_constant(b->builder, ZX01_BOOL, cc & 1);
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
    uint32_t inverse = asm_binary(b, ZX01_XOR, r, asm_literal(b, UINT64_MAX));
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
    uint32_t iszero = asm_binary(b, ZX01_XOR, nonzero, asm_literal(b, UINT64_MAX));
    mask = asm_binary(b, ZX01_BOR, mask, iszero);
  }
  return asm_compare(b, cc & 1 ? 5 : 2, mask, zero);
}

/* TEMP and SAVED are private to one normalized instruction. Neither
 * crosses a branch or occupies a guest register or a block argument. */
static inline unsigned asm_slot(unsigned reg) {
  return reg >= ZIRAN_ASM_TEMP ? 32 + reg - ZIRAN_ASM_TEMP : reg & 15;
}

/* Only byte registers 16..19 select the high byte. Read both operands
 * before merging a write, since they can alias the same underlying GPR. */
static inline uint32_t asm_slice(const AsmWord *b, uint32_t value, unsigned reg,
                                 unsigned width) {
  if (width == b->bits) {
    return value;
  }
  if (reg >= 16 && reg < 20) {
    value = asm_binary(b, ZX01_LSHR, value, asm_literal(b, 8));
  }
  return asm_binary(b, ZX01_BAND, value, asm_literal(b, asm_mask(width)));
}

static inline uint32_t asm_merge(const AsmWord *b, uint32_t old, uint32_t value,
                                 unsigned reg, unsigned width) {
  if (width >= 32 || reg >= ZIRAN_ASM_TEMP) {
    return value;
  }
  unsigned shift = reg >= 16 ? 8 : 0;
  uint64_t keep = ~((asm_mask(width)) << shift);
  uint32_t other = asm_binary(b, ZX01_BAND, old, asm_literal(b, keep));
  if (shift) {
    value = asm_binary(b, ZX01_SHL, value, asm_literal(b, shift));
  }
  return asm_binary(b, ZX01_BOR, other, value);
}

/* Test magnitudes against the signed limit without a double-width type.
 * Generate this only when CF or OF is consumed. A zero multiplier makes
 * the left magnitude zero and the divisor one, so it never traps. */
static inline void asm_product_flags(const AsmWord *w, uint32_t *state, unsigned width,
                                     uint32_t x, uint32_t y, unsigned live) {
  uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1);
  uint32_t sign = asm_literal(w, UINT64_C(1) << (width - 1));
  uint32_t nx = asm_compare(w, 9, x, sign), ny = asm_compare(w, 9, y, sign);
  uint32_t ax = asm_slice(w, asm_binary(w, ZX01_SUB, zero, x), 0, width);
  uint32_t ay = asm_slice(w, asm_binary(w, ZX01_SUB, zero, y), 0, width);
  ax = ir_append(w->builder, ZX01_SELECT, w->type, (uint32_t[]){nx, ax, x}, 3);
  ay = ir_append(w->builder, ZX01_SELECT, w->type, (uint32_t[]){ny, ay, y}, 3);
  uint32_t negative = asm_compare(w, 9, asm_binary(w, ZX01_XOR, x, y), sign);
  uint32_t positive_limit = asm_binary(w, ZX01_SUB, sign, one);
  uint32_t limit = ir_append(w->builder, ZX01_SELECT, w->type,
                             (uint32_t[]){negative, sign, positive_limit}, 3);
  uint32_t empty = asm_compare(w, 0, y, zero);
  ax = ir_append(w->builder, ZX01_SELECT, w->type, (uint32_t[]){empty, zero, ax}, 3);
  ay = ir_append(w->builder, ZX01_SELECT, w->type, (uint32_t[]){empty, one, ay}, 3);
  uint32_t bound = asm_binary(w, ZX01_UDIV, limit, ay);
  if (live & 5) {
    state[16] = state[18] = asm_compare(w, 8, ax, bound);
  }
  if (live & 10) {
    state[17] = state[19] = asm_compare(w, 7, ax, bound);
  }
}

/* Swap adjacent bytes, then pairs, then halves. Each round operates on
 * all lanes at once, using the same word type as the containing body. */
static inline uint32_t asm_swap_bytes(const AsmWord *w, uint32_t x, unsigned width) {
  static const uint64_t masks[] = {UINT64_C(0x00ff00ff00ff00ff),
                                   UINT64_C(0x0000ffff0000ffff), UINT64_C(0xffffffff)};
  for (unsigned shift = 8, i = 0; shift < width; shift *= 2, ++i) {
    uint32_t mask = asm_literal(w, masks[i]), count = asm_literal(w, shift);
    uint32_t lo = asm_binary(w, ZX01_SHL, asm_binary(w, ZX01_BAND, x, mask), count);
    uint32_t hi = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_LSHR, x, count), mask);
    x = asm_binary(w, ZX01_BOR, lo, hi);
  }
  return x;
}

#include "asm_memory.h"
#include "asm_string.h"
#include "asm_calls.h"
#include "asm_shift.h"
#include "asm_div.h"
#include "asm_cpu.h"

static inline int asm_falls(const ZiranAsmStep64 *s) {
  return s->op != ASM_BAD_TOKEN && s->op != ZIRAN_ASM_RETURN &&
         !(s->op == ZIRAN_ASM_JUMP && s->condition == 16);
}

static inline uint32_t asm_live_in(const ZiranAsmStep64 *s, uint32_t out, int balance) {
  if (s->op == ASM_BAD_TOKEN) {
    return 0;
  }
  if (s->op == ZIRAN_ASM_RETURN) {
    return 1 | (balance ? asm_bit(4) : 0);
  }
  if (s->op == ZIRAN_ASM_JUMP) {
    if (s->condition == ASM_STACK_EMPTY || s->condition == ASM_POP_TOKEN) {
      return out | asm_bit(4);
    }
    return s->condition >= 16 ? out : out | asm_bit(16 + s->condition);
  }
  if (s->op == ZIRAN_ASM_CARRY) {
    /* JBE/JA reduce to ZF/!ZF after CLC and to constants after STC. */
    uint32_t combined = out & (asm_bit(22) | asm_bit(23));
    return (out & ~(asm_bit(18) | asm_bit(19) | combined)) |
           (s->operand ? 0 : combined >> 2);
  }
  if (s->op == ZIRAN_ASM_DIRECTION) {
    return out;
  }
  if (asm_string_op(s->op)) {
    if (s->condition) {
      out |= asm_bit(1);
    }
    if (s->op != ZIRAN_ASM_STOS) {
      out |= asm_bit(6);
    }
    if (s->op != ZIRAN_ASM_LODS) {
      out |= asm_bit(7);
    }
    if (s->op != ZIRAN_ASM_MOVS) {
      out |= 1;
    }
    return out;
  }
  uint32_t dst = (s->reg & 31) >= ZIRAN_ASM_TEMP ? 0 : asm_bit(s->reg & 15);
  if (s->op == ZIRAN_ASM_CMOV || s->op == ZIRAN_ASM_SET ||
      s->op == ZIRAN_ASM_WRITE_IF) {
    out |= dst | asm_bit(16 + s->condition);
    return s->op == ZIRAN_ASM_SET || s->operand >= ZIRAN_ASM_TEMP
               ? out
               : out | asm_bit(s->operand & 15);
  }
  if (s->op == ZIRAN_ASM_NOT || s->op == ZIRAN_ASM_BSWAP) {
    return out | dst;
  }
  if (s->op == ZIRAN_ASM_NEG) {
    return (out & 65535) | dst;
  }
  if (s->op == ZIRAN_ASM_CPUID) {
    return (out & ~15u) | 3;
  }
  if (s->op == ZIRAN_ASM_XGETBV) {
    return (out & ~5u) | 2;
  }
  if (s->op == ZIRAN_ASM_DIV) {
    return (out & 65535) | dst | 1 | (s->width == 8 ? 0 : asm_bit(2));
  }
  if (asm_is_shift(s->op)) {
    if (!(s->reg & ZIRAN_ASM_IMMEDIATE)) {
      return out | dst | asm_bit(1);
    }
    return (s->operand ? out & 65535 : out) | dst;
  }
  if (s->op == ZIRAN_ASM_PUSH) {
    return out | asm_bit(4) | ((s->reg & ZIRAN_ASM_IMMEDIATE) ? 0 : dst);
  }
  if (s->op == ZIRAN_ASM_POP) {
    return (out & ~dst) | asm_bit(4);
  }
  if (s->op >= ZIRAN_ASM_LOAD && s->op <= ZIRAN_ASM_LEA) {
    int base = ziran_asm_base(s->operand), index = ziran_asm_index(s->operand);
    out = s->op == ZIRAN_ASM_STORE || s->width < 32 ? out | dst : out & ~dst;
    if (base >= 0) {
      out |= asm_bit(base);
    }
    if (index >= 0) {
      out |= asm_bit(index);
    }
    return out;
  }
  if (s->op == ZIRAN_ASM_MOV) {
    out = s->width >= 32 ? out & ~dst : out | dst;
  } else {
    /* INC/DEC preserve CF. JBE and JA also need the new zero flag. */
    uint32_t carry = s->condition == ZIRAN_ASM_KEEP_CARRY
                         ? (out | (out >> 4)) & (asm_bit(18) | asm_bit(19))
                         : 0;
    out = (out & 65535) | dst | carry;
  }
  return (s->reg & ZIRAN_ASM_IMMEDIATE) || s->operand >= ZIRAN_ASM_TEMP
             ? out
             : out | asm_bit(s->operand & 15);
}

static inline IrEdge asm_edge(const AsmPoint *p, const uint32_t *state,
                              uint32_t *args) {
  uint32_t n = 0;
  for (unsigned i = 0; i < 32; ++i) {
    if (p->live & asm_bit(i)) {
      args[n++] = state[i];
    }
  }
  if (p->direction) {
    args[n++] = state[ASM_DIRECTION_SLOT];
  }
  return (IrEdge){p->block, n, args};
}

typedef struct {
  IrFunction *fn;
  IrWords *types;
  AsmStrings strings;
  AsmMemory data;
} AsmOutput;

static inline int asm_flow_graph(void *context, const ZiranAsmStep64 *s, size_t n,
                                 int calls) {
  AsmOutput *out = context;
  AsmPoint *p = calloc(n, sizeof *p);
  uint32_t *queue = malloc(n * sizeof *queue);
  if (!p || !queue) {
    zx_error("cannot allocate assembly control flow");
  }
  /* First discover reachable instructions and build the reverse branch lists.
   * A fallthrough predecessor is always the immediately preceding step. */
  uint32_t used = 1;
  unsigned bits = 32;
  int memory = 0, balance = 0, returns = 0;
  queue[0] = 0;
  p[0].leader = p[0].reached = 1;
  for (uint32_t k = 0; k < used; k++) {
    uint32_t i = queue[k];
    p[i].queued = 1;
    unsigned op = s[i].op;
    if (op == ASM_FALL_OFF) {
      goto invalid;
    }
    int access = (op >= ZIRAN_ASM_LOAD && op <= ZIRAN_ASM_POP) || asm_string_op(op);
    memory |= (access && op != ZIRAN_ASM_LEA) ||
              (op == ZIRAN_ASM_JUMP && s[i].condition == ASM_POP_TOKEN);
    returns |= op == ZIRAN_ASM_RETURN;
    balance |= op == ZIRAN_ASM_PUSH || op == ZIRAN_ASM_POP ||
               ((s[i].reg & 31) == 4 && op != ZIRAN_ASM_STORE && op != ZIRAN_ASM_CMP &&
                op != ZIRAN_ASM_TEST);
    if (s[i].width == 64 || access || (op == ZIRAN_ASM_DIV && s[i].width == 32)) {
      bits = 64;
    }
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
  balance = balance && returns && !calls;
  while (used) {
    uint32_t i = queue[--used];
    p[i].queued = 0;
    uint32_t live = asm_falls(s + i) ? p[i + 1].live : 0;
    int direction = asm_falls(s + i) && p[i + 1].direction;
    if (s[i].op == ZIRAN_ASM_DIRECTION) {
      direction = 0;
    }
    if (asm_string_op(s[i].op)) {
      direction = 1;
    }
    if (s[i].op == ZIRAN_ASM_JUMP) {
      live |= p[(uint32_t)s[i].operand].live;
      direction |= p[(uint32_t)s[i].operand].direction;
    }
    live = asm_live_in(s + i, live, balance);
    if (live == p[i].live && direction == p[i].direction) {
      continue;
    }
    p[i].live = live;
    p[i].direction = direction;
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
  int division = 0;
  uint32_t machine = UINT32_MAX;
  for (size_t i = 0; i < n; ++i) {
    if (p[i].reached && p[i].leader) {
      p[i].block = blocks++;
    }
    if (p[i].reached && asm_string_op(s[i].op) && s[i].condition) {
      blocks += 3;
    }
    if (p[i].reached && asm_cpu_query(s[i].op)) {
      if (machine == UINT32_MAX) {
        static const uint16_t name[] = {'h', 'o', 's', 't', '.', 'm',
                                        'a', 'c', 'h', 'i', 'n', 'e'};
        machine =
            out->strings.intern(out->strings.context, name, sizeof name / sizeof *name);
      }
      blocks += 2;
    }
    if (p[i].reached && s[i].op == ZIRAN_ASM_BT && ((p[i + 1].live >> 16) & ~12u)) {
      goto invalid;
    }
    if (p[i].reached && s[i].op == ZIRAN_ASM_IMUL && (p[i + 1].live >> 20)) {
      goto invalid; /* Only CF and OF are defined by IMUL. */
    }
    if (p[i].reached && s[i].op == ZIRAN_ASM_DIV) {
      if (p[i + 1].live >> 16) {
        goto invalid; /* DIV leaves flags undefined. */
      }
      division = 1;
      blocks += asm_div_blocks(s + i);
    }
  }
  uint32_t done = blocks;
  if (balance) {
    blocks += 2;
  }
  uint32_t trap = blocks;
  blocks += division;
  IrSignature *sig = calloc(blocks, sizeof *sig);
  if (!sig) {
    zx_error("cannot allocate assembly signatures");
  }
  uint32_t type = bits == 64 ? ZX01_I64 : ZX01_I32;
  uint32_t kinds[33];
  for (unsigned j = 0; j < 33; j++) {
    kinds[j] = j < 16 ? type : ZX01_BOOL;
  }
  uint32_t cursor = 1;
  for (size_t i = 0; i < n; ++i) {
    if (p[i].block) {
      cursor++;
      unsigned regs = 0, flags = 0;
      for (unsigned j = 0; j < 16; j++) {
        regs += !!(p[i].live & asm_bit(j));
        flags += !!(p[i].live & asm_bit(16 + j));
      }
      sig[p[i].block] = (IrSignature){kinds + 16 - regs, regs + flags + p[i].direction};
    }
    if (p[i].reached && asm_string_op(s[i].op) && s[i].condition) {
      sig[cursor] = (IrSignature){kinds, s[i].op == ZIRAN_ASM_STOS ? 2u : 3u};
      cursor += 3;
    }
    if (p[i].reached && asm_cpu_query(s[i].op)) {
      cursor += 2;
    }
    if (p[i].reached && s[i].op == ZIRAN_ASM_DIV) {
      if (s[i].width == 64) {
        sig[cursor + 2] = (IrSignature){kinds, 3};
        sig[cursor + 3] = (IrSignature){kinds, 2};
      }
      cursor += asm_div_blocks(s + i);
    }
  }
  uint32_t status_type = ZX01_I32;
  if (balance) {
    sig[done] = (IrSignature){&status_type, 1};
  }
  IrBuilder b = ir_begin(&out->fn->body, out->types, ZX01_I32, sig, blocks);
  AsmWord word = {&b, type, bits};
  ir_position(&b, 0);
  AsmLocked locked = {0};
  uint32_t state[35] = {0}, yes[33], no[33];
  uint32_t stack = UINT32_MAX, token = UINT32_MAX;
  if (memory) {
    stack = asm_allocate(&b, &out->data, out->strings);
  }
  uint32_t zero = asm_literal(&word, 0);
  for (unsigned j = 0; j < 16; j++) {
    state[j] = zero;
  }
  if (p[0].direction) {
    state[ASM_DIRECTION_SLOT] = ir_constant(&b, ZX01_BOOL, 0);
  }
  if (p[0].live & asm_bit(4)) {
    state[4] = asm_literal(&word, ASM_STACK_BYTES);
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
      if (p[i].direction) {
        state[ASM_DIRECTION_SLOT] = first;
      }
    }
    unsigned op = s[i].op;
    if (op == ASM_BAD_TOKEN) {
      ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
      uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
      ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
    } else if (op == ZIRAN_ASM_RETURN) {
      uint32_t value = state[0];
      if (bits == 64) {
        value = ir_append(&b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, value}, 2);
      }
      if (memory) {
        ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
      }
      if (balance) {
        uint32_t ok =
            asm_compare(&word, 0, state[4], asm_literal(&word, ASM_STACK_BYTES));
        ir_transfer(&b, ok, (IrEdge){done, 1, &value}, (IrEdge){done + 1, 0, NULL});
      } else {
        ir_return(&b, value);
      }
    } else if (op == ZIRAN_ASM_JUMP) {
      unsigned cc = s[i].condition;
      IrEdge taken = asm_edge(p + (uint32_t)s[i].operand, state, yes);
      if (cc == 16) {
        ir_transfer(&b, UINT32_MAX, taken, (IrEdge){0});
      } else {
        uint32_t test;
        if (cc == ASM_STACK_EMPTY) {
          test = asm_compare(&word, 0, state[4], asm_literal(&word, ASM_STACK_BYTES));
        } else if (cc == ASM_POP_TOKEN) {
          uint32_t addr = asm_stack_address(&word, stack, state[4], 64, 1);
          token = ir_memory(&b, ZX01_LOAD, ZX_LOAD_I64, &addr, 1);
          state[4] = asm_binary(&word, ZX01_ADD, state[4], asm_literal(&word, 8));
          /* One unsigned range check rejects both zero and oversized tokens. */
          uint32_t index = asm_binary(&word, ZX01_SUB, token, asm_literal(&word, 1));
          test = asm_compare(&word, 9, index, asm_literal(&word, s[i].operand >> 32));
        } else if (cc == ASM_TOKEN_ABOVE) {
          test = asm_compare(&word, 8, token, asm_literal(&word, s[i].operand >> 32));
        } else {
          test = state[16 + cc];
        }
        ir_transfer(&b, test, taken, asm_edge(p + i + 1, state, no));
      }
    } else {
      if (op == ZIRAN_ASM_CARRY) {
        state[18] = ir_constant(&b, ZX01_BOOL, s[i].operand);
        state[19] = ir_constant(&b, ZX01_BOOL, !s[i].operand);
        state[22] = s[i].operand ? state[18] : state[20];
        state[23] = s[i].operand ? state[19] : state[21];
      } else if (op == ZIRAN_ASM_DIRECTION) {
        state[ASM_DIRECTION_SLOT] = ir_constant(&b, ZX01_BOOL, s[i].operand);
      } else if (asm_string_op(op)) {
        asm_string(&word, &out->data, state, stack, s + i);
      } else if (asm_cpu_query(op)) {
        asm_cpu(&word, state, machine, op, stack);
      } else if (op == ZIRAN_ASM_DIV) {
        asm_divide(&word, s + i, state, trap);
      } else if (asm_is_shift(op)) {
        asm_shift(&word, s + i, state, p[i + 1].live >> 16);
      } else if (op >= ZIRAN_ASM_LOAD && op <= ZIRAN_ASM_POP) {
        asm_memory_step(&word, &out->data, state, stack, s + i, &locked);
      } else {
        unsigned width = s[i].width, dst = s[i].reg & 31, reg = asm_slot(dst);
        uint32_t old = state[reg];
        unsigned input =
            op == ZIRAN_ASM_MOV && s[i].condition ? s[i].condition & 127 : width;
        uint32_t y =
            op == ZIRAN_ASM_SET ? asm_literal(&word, 1)
            : op == ZIRAN_ASM_NEG || op == ZIRAN_ASM_NOT || op == ZIRAN_ASM_BSWAP
                ? asm_slice(&word, old, dst, width)
            : (s[i].reg & ZIRAN_ASM_IMMEDIATE)
                ? asm_literal(&word, s[i].operand & asm_mask(width))
                : asm_slice(&word, state[asm_slot(s[i].operand)], s[i].operand, input);
        if (s[i].condition & ZIRAN_ASM_SIGNED) {
          uint32_t sign = asm_literal(&word, UINT64_C(1) << (input - 1));
          y = asm_binary(&word, ZX01_SUB, asm_binary(&word, ZX01_XOR, y, sign), sign);
          y = asm_slice(&word, y, 0, width);
        }
        if (op == ZIRAN_ASM_MOV) {
          state[reg] = asm_merge(&word, old, y, dst, width);
        } else if (op == ZIRAN_ASM_WRITE_IF) {
          uint32_t value = asm_merge(&word, old, y, dst, width);
          state[reg] =
              ir_append(&b, ZX01_SELECT, type,
                        (uint32_t[]){state[16 + s[i].condition], value, old}, 3);
        } else if (op == ZIRAN_ASM_CMOV || op == ZIRAN_ASM_SET) {
          uint32_t no_value = op == ZIRAN_ASM_SET ? asm_literal(&word, 0)
                                                  : asm_slice(&word, old, dst, width);
          uint32_t selected =
              ir_append(&b, ZX01_SELECT, type,
                        (uint32_t[]){state[16 + s[i].condition], y, no_value}, 3);
          state[reg] = asm_merge(&word, old, selected, dst, width);
        } else if (op == ZIRAN_ASM_NOT) {
          uint32_t inverted =
              asm_binary(&word, ZX01_XOR, y, asm_literal(&word, asm_mask(width)));
          state[reg] = asm_merge(&word, old, inverted, dst, width);
        } else if (op == ZIRAN_ASM_BSWAP) {
          state[reg] = asm_swap_bytes(&word, y, width);
        } else if (op == ZIRAN_ASM_BT) {
          uint32_t index =
              asm_binary(&word, ZX01_BAND, y, asm_literal(&word, width - 1));
          uint32_t bit = asm_binary(&word, ZX01_SHL, asm_literal(&word, 1), index);
          uint32_t set = asm_binary(&word, ZX01_BAND, old, bit);
          uint32_t empty = asm_literal(&word, 0);
          state[18] = asm_compare(&word, 1, set, empty);
          state[19] = asm_compare(&word, 0, set, empty);
        } else if (op == ZIRAN_ASM_IMUL) {
          uint32_t x = asm_slice(&word, old, dst, width);
          uint32_t product = asm_binary(&word, ZX01_MUL, x, y);
          state[reg] =
              asm_merge(&word, old, asm_slice(&word, product, 0, width), dst, width);
          uint32_t live = p[i + 1].live >> 16;
          if (live) {
            asm_product_flags(&word, state, width, x, y, live);
          }
        } else {
          static const unsigned codes[] = {0,         ZX01_ADD, ZX01_SUB, ZX01_SUB,
                                           ZX01_BAND, ZX01_BOR, ZX01_XOR, ZX01_BAND};
          uint32_t x = op == ZIRAN_ASM_NEG ? asm_literal(&word, 0)
                                           : asm_slice(&word, old, dst, width);
          if (op == ZIRAN_ASM_NEG) {
            op = ZIRAN_ASM_SUB;
          }
          uint32_t r = asm_slice(&word, asm_binary(&word, codes[op], x, y), 0, width);
          if (op != ZIRAN_ASM_CMP && op != ZIRAN_ASM_TEST) {
            state[reg] = asm_merge(&word, old, r, dst, width);
          }
          /* Left alignment preserves the carry, signed order and overflow of
           * narrow arithmetic. Parity always observes the low byte instead. */
          uint32_t live = p[i + 1].live >> 16;
          for (unsigned cc = 0; live; cc++, live >>= 1) {
            if (!(live & 1)) {
              continue;
            }
            if (s[i].condition == ZIRAN_ASM_KEEP_CARRY) {
              if (cc == 2 || cc == 3) {
                continue;
              }
              if (cc == 6 || cc == 7) {
                uint32_t zero = asm_compare(&word, 0, r, asm_literal(&word, 0));
                uint32_t equal = ir_constant(&b, ZX01_BOOL, cc == 6);
                state[16 + cc] =
                    ir_append(&b, ZX01_SELECT, ZX01_BOOL,
                              (uint32_t[]){zero, equal, state[16 + cc - 4]}, 3);
                continue;
              }
            }
            uint32_t left = x, right = y, result = r;
            if (width < bits && cc != 10 && cc != 11) {
              uint32_t shift = asm_literal(&word, bits - width);
              left = asm_binary(&word, ZX01_SHL, x, shift);
              right = asm_binary(&word, ZX01_SHL, y, shift);
              result = asm_binary(&word, ZX01_SHL, r, shift);
            }
            state[16 + cc] = asm_condition(&word, cc, op, left, right, result);
          }
        }
      }
      if (p[i + 1].block) {
        ir_transfer(&b, UINT32_MAX, asm_edge(p + i + 1, state, yes), (IrEdge){0});
      }
    }
  }
  if (locked.load) {
    zx_error("unterminated locked update");
  }
  if (balance) {
    uint32_t result = ir_position(&b, done);
    ir_return(&b, result);
    ir_position(&b, done + 1);
    uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
    ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
  }
  if (division) {
    ir_position(&b, trap);
    if (memory) {
      ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
    }
    uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
    ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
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

static inline int asm_flow_emit(void *context, const ZiranAsmStep64 *s, size_t n) {
  uint32_t calls = 0;
  for (size_t i = 0; i < n; ++i) {
    calls += s[i].op == ZIRAN_ASM_CALL;
  }
  if (!calls) {
    return asm_flow_graph(context, s, n, 0);
  }
  size_t length;
  ZiranAsmStep64 *expanded = asm_expand_calls(s, n, calls, &length);
  int ok = asm_flow_graph(context, expanded, length, 1);
  free(expanded);
  return ok;
}

static inline int asm_unit_emit(void *context, const ZiranAsmStep64 *s, size_t n,
                                const ZiranAsmSection *sections, size_t count) {
  AsmOutput *out = context;
  out->data = (AsmMemory){sections, count, calloc(count, sizeof(uint32_t))};
  if (count && !out->data.bases) {
    zx_error("cannot allocate assembly section addresses");
  }
  int ok = asm_flow_emit(out, s, n);
  free(out->data.bases);
  out->data = (AsmMemory){0};
  return ok;
}

static inline int asm_ir_flow(const char *source, size_t length, int intel,
                              IrFunction *fn, IrWords *types, AsmStrings strings,
                              char *error, size_t capacity) {
  AsmOutput output = {.fn = fn, .types = types, .strings = strings};
  ZiranAsmUnit unit = {10, &output, asm_unit_emit};
  return strings.intern &&
         ziran_asm_unit_x86_64(source, length, intel, &unit, error, capacity);
}

static inline int asm_ir_nasm(const ZiranNasmSource *sources, size_t count,
                              IrFunction *fn, IrWords *types, AsmStrings strings,
                              char *error, size_t capacity) {
  AsmOutput output = {.fn = fn, .types = types, .strings = strings};
  ZiranAsmUnit unit = {10, &output, asm_unit_emit};
  return strings.intern && ziran_asm_unit_nasm(sources, count, &unit, error, capacity);
}
#endif
