#ifndef ZIRAN_ASM_FLOW_H
#define ZIRAN_ASM_FLOW_H
#include "asm_ir.h"
#include "encode.h"
#include <stdio.h>

/* The standalone image writer has no CLI profiler. Keep graph construction
 * nested inside lowering so its cost is excluded from the assembler's own. */
#ifdef ZIRAN_NATIVE
#include "../core/profile.h"
#define ASM_GRAPH_BEGIN(n)                                                             \
  CompilerProfile graph_phase;                                                         \
  compiler_profile_enter(&graph_phase, "assembly.graph", NULL);                        \
  compiler_profile_count("assembly.steps", (n))
#define ASM_GRAPH_END() compiler_profile_leave(&graph_phase)
#define ASM_STAGE_BEGIN(name)                                                          \
  CompilerProfile stage;                                                               \
  compiler_profile_enter(&stage, "assembly.graph." name, NULL)
#define ASM_STAGE_END() compiler_profile_leave(&stage)
#define ASM_STAGE_NEXT(name)                                                           \
  do {                                                                                 \
    ASM_STAGE_END();                                                                   \
    compiler_profile_enter(&stage, "assembly.graph." name, NULL);                      \
  } while (0)
#else
#define ASM_STAGE_BEGIN(name) ((void)0)
#define ASM_STAGE_NEXT(name) ((void)0)
#define ASM_STAGE_END() ((void)0)
#define ASM_GRAPH_BEGIN(n) ((void)0)
#define ASM_GRAPH_END() ((void)0)
#endif

/* Bits 0..15 are integer registers. Bits 16..31 are bool condition results.
 * Define only predicates observed before the next flag-setting instruction. */
typedef struct {
  uint32_t live, incoming;

  /* The reverse branch list dies before either layout assigns destinations. */
  union {
    uint32_t next, block;
  } site;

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
#include "asm_process.h"
#include "asm_start.h"
#include "asm_rotate.h"
#include "asm_x87.h"
#include "asm_xmm.h"
#include "asm_ymm.h"

static inline int asm_falls(const ZiranAsmStep64 *s) {
  return !asm_terminates(s) && s->op != ASM_BAD_TOKEN && s->op != ZIRAN_ASM_RETURN &&
         !(s->op == ZIRAN_ASM_JUMP && s->condition == 16);
}

static inline uint32_t asm_scalar_live(const ZiranAsmStep64 *s, uint32_t out,
                                       uint32_t dst) {
  if (s->op == ZIRAN_ASM_MOV) {
    out = s->width >= 32 ? out & ~dst : out | dst;
  } else {
    /* INC/DEC preserve CF. JBE and JA also need the new zero flag. */
    uint32_t carry = (s->op == ZIRAN_ASM_ADD || s->op == ZIRAN_ASM_SUB) &&
                             s->condition == ZIRAN_ASM_KEEP_CARRY
                         ? (out | (out >> 4)) & (asm_bit(18) | asm_bit(19))
                         : 0;
    if ((s->op == ZIRAN_ASM_ADD || s->op == ZIRAN_ASM_SUB) &&
        s->condition == ZIRAN_ASM_USE_CARRY) {
      carry = asm_bit(18);
    }
    out = (out & 65535) | dst | carry;
  }
  return (s->reg & ZIRAN_ASM_IMMEDIATE) || s->operand >= ZIRAN_ASM_TEMP
             ? out
             : out | asm_bit(s->operand & 15);
}

static inline uint32_t asm_live_in(const ZiranAsmStep64 *s, uint32_t out, int balance) {
  if (s->op == ZIRAN_ASM_JUMP) {
    if (s->condition == ASM_STACK_EMPTY || s->condition == ASM_POP_TOKEN) {
      return out | asm_bit(4);
    }
    return s->condition >= 16 ? out : out | asm_bit(16 + s->condition);
  }
  uint32_t dst = (s->reg & 31) >= ZIRAN_ASM_TEMP ? 0 : asm_bit(s->reg & 15);
  if (s->op <= ZIRAN_ASM_TEST) {
    return asm_scalar_live(s, out, dst);
  }
  if (s->op == ZIRAN_ASM_PUSH) {
    return out | asm_bit(4) | ((s->reg & ZIRAN_ASM_IMMEDIATE) ? 0 : dst);
  }
  if (s->op == ZIRAN_ASM_POP) {
    return (out & ~dst) | asm_bit(4);
  }
  if (s->op >= ZIRAN_ASM_LOAD && s->op <= ZIRAN_ASM_LEA) {
    int base = ziran_asm_base(s->operand), index = ziran_asm_index(s->operand);
    if (s->condition & ZIRAN_ASM_BIT_STRING) {
      out |= asm_bit(s->condition & 15);
    }
    out = s->op == ZIRAN_ASM_STORE || s->width < 32 ? out | dst : out & ~dst;
    if (base >= 0) {
      out |= asm_bit(base);
    }
    if (index >= 0) {
      out |= asm_bit(index);
    }
    return out;
  }
  if (s->op == ZIRAN_ASM_TARGET) {
    return s->reg < 16 ? out | asm_bit(s->reg) : out;
  }
  if (s->op == ZIRAN_ASM_X87) {
    return asm_fp_live(s, out);
  }
  if (s->op == ZIRAN_ASM_YMM) {
    return s->condition == ZIRAN_XMM_LOAD || s->condition == ZIRAN_XMM_STORE
               ? asm_xmm_live(s, out)
               : out;
  }
  if (s->op == ZIRAN_ASM_XMM) {
    return asm_xmm_live(s, out);
  }
  if (asm_terminates(s)) {
    return s->op == ZIRAN_ASM_ABORT ? 0 : asm_bit(7);
  }
  if (s->op == ZIRAN_ASM_SYSCALL) {
    uint32_t flags = out & asm_bit(11) ? 0x05150000u : 0;
    return (out & ~(3u | asm_bit(11))) | flags |
           (asm_console(s) ? asm_bit(2) | asm_bit(6)
            : asm_number(s) == 228 || asm_number(s) == 11 || asm_number(s) == 35
                ? asm_bit(7) | asm_bit(6)
                : asm_service_plan(asm_number(s)).inputs);
  }
  if (s->op == ASM_BAD_TOKEN) {
    return 0;
  }
  if (s->op == ZIRAN_ASM_RETURN) {
    return 1 | (balance ? asm_bit(4) : 0);
  }
  if (s->op == ZIRAN_ASM_CARRY) {
    /* JBE/JA reduce to ZF/!ZF after CLC and to constants after STC. */
    uint32_t combined = out & (asm_bit(22) | asm_bit(23));
    if (s->operand == 2) {
      uint32_t changed = out & (asm_bit(18) | asm_bit(19) | combined);
      return (out & ~changed) | (changed ? asm_bit(18) : 0) |
             (combined ? asm_bit(20) : 0);
    }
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
  if (s->op == ZIRAN_ASM_SCAN) {
    uint32_t src = s->operand < 16 ? asm_bit(s->operand) : 0;
    return (out & 65535) | dst | src;
  }
  if (s->op == ZIRAN_ASM_SIGN_HIGH) {
    return (s->width == 16 ? out | asm_bit(2) : out & ~asm_bit(2)) | 1;
  }
  if (s->op == ZIRAN_ASM_PRODUCT) {
    return (out & 65535u & (s->width >= 32 ? ~asm_bit(2) : UINT32_MAX)) | dst | 1 |
           (s->width == 16 ? asm_bit(2) : 0);
  }
  if (s->op == ZIRAN_ASM_DIV) {
    return (out & 65535) | dst | 1 | (s->width == 8 ? 0 : asm_bit(2));
  }
  if (asm_is_rotate(s->op)) {
    return asm_rotate_live(s, out) | dst;
  }
  if (asm_is_shift(s->op)) {
    if (s->condition & ZIRAN_ASM_DOUBLE_SHIFT) {
      dst |= asm_bit(s->condition & 15);
    }
    if (!(s->reg & ZIRAN_ASM_IMMEDIATE)) {
      return out | dst | asm_bit(1);
    }
    return (s->operand ? out & 65535 : out) | dst;
  }
  return asm_scalar_live(s, out, dst);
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
  return (IrEdge){p->site.block, n, args};
}

typedef struct {
  IrFunction *fn;
  IrWords *types;
  AsmStrings strings;
  AsmFunctions functions;
  AsmMemory data;
  ZiranAsmPair pair;
  ZiranNasmRead read_unit;
  ZiranAsmTask finish_pairs, release_sources;
  void *pair_host;
  int compact, process;
  char diagnostic[512];
  uint32_t files, file_bytes, service, child_lookup;
  int children, polling, endpoints, threaded, pcm, check_flags;
  uint32_t scheduler, identity, clock, vectors, vector_bytes, fp, fp_bytes, target,
      target_bytes;
} AsmOutput;

#include "asm_mapping.h"
#include "asm_files.h"
#include "asm_children.h"
#include "asm_step.h"

static inline unsigned asm_undefined_flags(unsigned op) {
  if (op == ZIRAN_ASM_BT) {
    return 0xfff3;
  }
  if (op == ZIRAN_ASM_IMUL || op == ZIRAN_ASM_PRODUCT) {
    return 0xfff0;
  }
  return op == ZIRAN_ASM_DIV ? 0xffff : 0;
}

#include "asm_compact.h"

static inline int asm_flow_graph(void *context, const ZiranAsmStep64 *s, size_t n,
                                 int calls, const uint32_t *continuations) {
  AsmOutput *out = context;
  ASM_STAGE_BEGIN("reach");
  AsmPoint *p = calloc(n, sizeof *p);
  uint32_t *queue = malloc(n * sizeof *queue);
  if (!p || !queue) {
    zx_error("cannot allocate assembly control flow");
  }
  /* First discover reachable instructions and build the reverse branch lists.
   * A fallthrough predecessor is always the immediately preceding step. */
  uint32_t missing[32], missing_count = 0;
  unsigned dynamic_line = 0;
  uint32_t used = 1;
  unsigned bits = out->process ? 64 : 32;
  out->file_bytes = out->vector_bytes = out->fp_bytes = out->target_bytes = 0;
  int memory = out->process, balance = 0, returns = 0;
  queue[0] = 0;

  enum { REACHED = 1, FALLTHROUGH = 2 };

  enum { LEADER = 1, CONTINUATION = 2 };

  uint32_t pop = UINT32_MAX, return_live = 0;

  p[0].leader = LEADER;
  p[0].reached = REACHED;
  /* Push the branch first and fallthrough last. Popping the next step
   * then follows contiguous instructions through each basic block. */
  while (used) {
    uint32_t i = queue[--used];
    p[i].queued = 1;
    unsigned op = s[i].op;
    if (op == ZIRAN_ASM_SYSCALL && !asm_terminates(s + i)) {
      unsigned nr = asm_number(s + i);
      bits = 64;
      out->data.streams |= nr <= 1 || nr == 16 || nr == 17 || nr == 18 ||
                           (nr >= 44 && nr <= 47) || nr == 217 || nr == 317 ||
                           nr == 318;
      if (!s[i].condition) {
        if (!dynamic_line) {
          dynamic_line = s[i].line ? s[i].line : 1;
        }
      } else if (nr >= 9 && nr <= 11) {
        out->data.maps |= nr == 9;
        out->data.protections |= nr == 10 || nr == 9;
        if (nr == 9 && !out->file_bytes) {
          out->file_bytes = ASM_FD_BYTES;
        }
        out->data.needs_unmap |= nr == 11;
        out->data.directory_bytes = out->data.maps ? ASM_MAP_BYTES : ASM_MAP_DIRECTORY;
        memory = 1;
      } else if (asm_console(s + i) || nr == 35 || nr == 228 || nr == 318) {
        memory = 1;
      } else if (nr == 56 || nr == 202) {
        out->threaded = 1;
        memory = 1;
      } else if (asm_service_plan(nr).blocks) {
        out->children |= asm_child_call(nr);
        out->polling |= nr == 7;
        out->pcm |= nr == 16;
        out->endpoints |= nr == 43 || nr == 51;
        out->file_bytes = ASM_FD_BYTES + (out->children ? ASM_CHILD_BYTES : 0) +
                          (out->polling ? ASM_POLL_BYTES : 0) +
                          (out->endpoints ? 16 : 0) + (out->pcm ? ASM_PCM_BYTES : 0);
        memory = 1;
      } else if (nr != 39 && nr != 24) {
        /* Continue the reachability walk so one diagnostic covers the
         * missing operations without counting dead code or repeated sites. */
        unsigned j = 0;
        while (j < missing_count && missing[j] != nr) {
          ++j;
        }
        if (j == missing_count && j < 32) {
          size_t len = strlen(out->diagnostic);
          if (!j) {
            snprintf(out->diagnostic, sizeof out->diagnostic,
                     "expanded line %u: unsupported syscall %u", s[i].line, nr);
          } else {
            snprintf(out->diagnostic + len, sizeof out->diagnostic - len, ", %u", nr);
          }
          missing[missing_count++] = nr;
        }
      }
    }
    if (op == ASM_FALL_OFF) {
      snprintf(out->diagnostic, sizeof out->diagnostic,
               "expanded line %u (step %u): reachable fall off", s[i].line, i);
      goto invalid;
    }
    if (op == ZIRAN_ASM_TARGET) {
      out->target_bytes = 8;
      memory = 1;
    }
    if (op == ZIRAN_ASM_X87) {
      out->fp_bytes = ASM_FP_BYTES;
      memory = 1;
      bits = 64;
    }
    if (op == ZIRAN_ASM_XMM || op == ZIRAN_ASM_YMM) {
      if (!out->vector_bytes || op == ZIRAN_ASM_YMM) {
        out->vector_bytes = (op == ZIRAN_ASM_YMM ? 2 : 1) * ASM_VECTOR_BANK * 16;
      }
      memory = 1;
      bits = 64;
    }
    int access = (op >= ZIRAN_ASM_LOAD && op <= ZIRAN_ASM_POP) || asm_string_op(op);
    memory |= (access && op != ZIRAN_ASM_LEA) ||
              (op == ZIRAN_ASM_JUMP && s[i].condition == ASM_POP_TOKEN);
    returns |= op == ZIRAN_ASM_RETURN;
    balance |= op == ZIRAN_ASM_PUSH || op == ZIRAN_ASM_POP ||
               ((s[i].reg & 31) == 4 && op != ZIRAN_ASM_X87 && op != ZIRAN_ASM_TARGET &&
                op != ZIRAN_ASM_YMM && (op != ZIRAN_ASM_XMM || asm_xmm_gpr(s + i)) &&
                op != ZIRAN_ASM_STORE && op != ZIRAN_ASM_CMP && op != ZIRAN_ASM_TEST);
    if (s[i].width == 64 || access ||
        ((op == ZIRAN_ASM_DIV || op == ZIRAN_ASM_PRODUCT) && s[i].width == 32)) {
      bits = 64;
    }
    if (s[i].op == ZIRAN_ASM_JUMP) {
      uint32_t t = s[i].operand;
      p[t].leader |= LEADER;
      p[i].site.next = p[t].incoming;
      p[t].incoming = i + 1;
      if (!p[t].reached) {
        p[t].reached = REACHED;
        queue[used++] = t;
      }
      if (i + 1 < n) {
        p[i + 1].leader |= LEADER;
      }
      if (continuations && s[i].condition == ASM_POP_TOKEN) {
        /* The compact return table is one multi-way edge. The regular
         * branch above still reaches the invalid-token trap. */
        pop = i;
        for (uint32_t j = s[i].operand >> 32; j; --j) {
          uint32_t target = continuations[j];
          p[target].leader |= CONTINUATION;
          if (!p[target].reached) {
            p[target].reached = REACHED;
            queue[used++] = target;
          }
        }
        continue;
      }
    }
    if (asm_falls(s + i)) {
      p[i].reached = FALLTHROUGH;
      if (i + 1 >= n) {
        snprintf(out->diagnostic, sizeof out->diagnostic,
                 "expanded line %u (step %u): end of unit reached", s[i].line, i);
        goto invalid;
      }
      if (!p[i + 1].reached) {
        p[i + 1].reached = REACHED;
        queue[used++] = i + 1;
      }
    }
  }
  if (dynamic_line) {
    size_t len = strlen(out->diagnostic);
    snprintf(out->diagnostic + len, sizeof out->diagnostic - len,
             "%sexpanded line %u: dynamic syscall number requires a provider",
             len ? "; " : "", dynamic_line);
  }
  if (missing_count || dynamic_line) {
    goto invalid;
  }
  if (out->process && calls) {
    out->target_bytes = 16;
  }
  balance = balance && returns && !calls && !out->process;
  ASM_STAGE_NEXT("live");
  /* Compact rows keep all registers and DF in the machine state. Only
   * arithmetic predicates and R11 (the syscall flags result) influence
   * row selection. Other register bits cannot feed these in asm_live_in.
   * Keep full liveness until compact emission is certain. */
  int compact = out->compact || out->threaded;
  uint32_t tracked = compact ? UINT32_C(0xffff0000) | asm_bit(11) : UINT32_MAX;
  /* Reached steps are already marked queued. Represent the initial stack
   * by a reverse cursor and store only revisits in the worklist. A changed
   * edge takes priority over the next unseen step, as on a single stack. */
  size_t remaining = n;
  while (used || remaining) {
    uint32_t i = used ? queue[--used] : (uint32_t)--remaining;
    if (!p[i].reached) {
      continue;
    }
    p[i].queued = 0;
    int falls = p[i].reached == FALLTHROUGH;
    uint32_t live = falls ? p[i + 1].live : 0;
    int direction = 0;
    if (!compact) {
      direction = falls && p[i + 1].direction && s[i].op != ZIRAN_ASM_DIRECTION;
      if (asm_string_op(s[i].op) ||
          (s[i].op == ZIRAN_ASM_SYSCALL && (live & asm_bit(11)))) {
        direction = 1;
      }
    }
    if (s[i].op == ZIRAN_ASM_JUMP) {
      live |= p[(uint32_t)s[i].operand].live;
      if (i == pop) {
        live |= return_live;
      }
      direction |= p[(uint32_t)s[i].operand].direction;
    }
    live = asm_live_in(s + i, live, balance) & tracked;
    if (live == p[i].live && direction == p[i].direction) {
      continue;
    }
    p[i].live = live;
    p[i].direction = direction;
    /* Liveness grows monotonically. Only a new bit at a continuation
     * changes the union read by the shared pop. Compact state owns DF. */
    if ((p[i].leader & CONTINUATION) && (live & ~return_live)) {
      return_live |= live;
      if (!p[pop].queued) {
        p[pop].queued = 1;
        queue[used++] = pop;
      }
    }
    if (i && p[i - 1].reached == FALLTHROUGH && !p[i - 1].queued) {
      p[i - 1].queued = 1;
      queue[used++] = i - 1;
    }
    for (uint32_t at = p[i].incoming; at; at = p[at - 1].site.next) {
      if (!p[at - 1].queued) {
        p[at - 1].queued = 1;
        queue[used++] = at - 1;
      }
    }
  }
  ASM_STAGE_NEXT("layout");
  /* Incoming arithmetic flags have no defined value at function entry. */
  if (p[0].live >> 16) {
    snprintf(out->diagnostic, sizeof out->diagnostic, "undefined entry flags %#x",
             p[0].live >> 16);
    goto invalid;
  }
  if (out->process || out->file_bytes) {
    out->service = asm_start_name(out->strings, "process");
  }
  uint32_t first_block = 1 + (out->process ? ASM_START_BLOCKS : 0);
  uint32_t blocks = first_block;
  int division = 0;
  uint32_t machine = UINT32_MAX;
  out->scheduler = out->identity = out->clock = UINT32_MAX;
  for (size_t i = 0; i < n; ++i) {
    if (!p[i].reached) {
      continue;
    }
    /* Compact emission assigns blocks per distinct shape in asm_compact. */
    if (!compact) {
      /* A non-leader jump may still hold a predecessor link. */
      p[i].site.block = p[i].leader ? blocks++ : 0;
      blocks += asm_fp_blocks(s + i);
      if (s[i].op == ZIRAN_ASM_SYSCALL) {
        blocks += asm_process_blocks(s + i, NULL, 0, NULL);
      }
      if (asm_string_op(s[i].op) && s[i].condition) {
        blocks += 3;
      }
      if (asm_cpu_query(s[i].op)) {
        blocks += 2;
      }
      if (s[i].op == ZIRAN_ASM_DIV) {
        blocks += asm_div_blocks(s + i);
      }
    }
    if (s[i].op == ZIRAN_ASM_SYSCALL) {
      unsigned nr = asm_number(s + i);
      if ((nr == 228 || nr == 35) && out->clock == UINT32_MAX) {
        out->clock = asm_start_name(out->strings, "time.clock");
      }
      if (nr == 24 && out->scheduler == UINT32_MAX) {
        out->scheduler = asm_start_name(out->strings, "host.scheduler");
      }
      if (nr == 39 && out->identity == UINT32_MAX) {
        out->identity = asm_start_name(out->strings, "host.identity");
      }
    }
    if (machine == UINT32_MAX && asm_cpu_query(s[i].op)) {
      static const uint16_t name[] = {'h', 'o', 's', 't', '.', 'm',
                                      'a', 'c', 'h', 'i', 'n', 'e'};
      machine =
          out->strings.intern(out->strings.context, name, sizeof name / sizeof *name);
    }
    unsigned undefined = asm_undefined_flags(s[i].op);
    if (undefined && ((p[i + 1].live >> 16) & undefined)) {
      /* The shared return dispatch joins unrelated callers. Check the
       * actual continuation in compact code instead of rejecting every
       * callee that cannot satisfy the union of all callers' flag reads. */
      if (!calls) {
        snprintf(out->diagnostic, sizeof out->diagnostic,
                 "expanded line %u (step %u): undefined arithmetic flags", s[i].line,
                 (unsigned)i);
        goto invalid;
      }
      out->check_flags = 1;
    }
    division |= s[i].op == ZIRAN_ASM_DIV;
  }
  if (out->children) {
    asm_child_function(out);
  }
  if (out->data.directory_bytes) {
    if (out->data.protections) {
      asm_protect_function(&out->data);
    }
    if (out->data.maps || out->data.needs_unmap) {
      asm_unmap_function(&out->data);
    }
    if (out->data.maps) {
      asm_reserve_function(&out->data);
      asm_page_function(&out->data);
      asm_access_function(&out->data);
      asm_flush_function(&out->data);
      if (out->data.streams) {
        asm_span_function(&out->data);
      }
    }
  }
  if (compact || out->check_flags) {
    free(queue);
    ASM_STAGE_END();
    asm_compact(out, s, n, p, balance, machine, division, continuations);
    free(p);
    return 1;
  }
  ASM_STAGE_NEXT("emit");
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
  if (out->process) {
    asm_start_signatures(sig);
  }
  uint32_t cursor = first_block;
  for (size_t i = 0; i < n; ++i) {
    if (p[i].site.block) {
      cursor++;
      unsigned regs = 0, flags = 0;
      for (unsigned j = 0; j < 16; j++) {
        regs += !!(p[i].live & asm_bit(j));
        flags += !!(p[i].live & asm_bit(16 + j));
      }
      sig[p[i].site.block] =
          (IrSignature){kinds + 16 - regs, regs + flags + p[i].direction};
    }
    if (p[i].reached && asm_string_op(s[i].op) && s[i].condition) {
      sig[cursor] = (IrSignature){kinds, s[i].op == ZIRAN_ASM_STOS ? 2u : 3u};
      cursor += 3;
    }
    if (p[i].reached) {
      cursor += asm_process_blocks(s + i, sig, cursor, kinds);
      cursor += asm_fp_blocks(s + i);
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
    uint32_t tail;
    stack = asm_allocate(
        &b, &out->data, out->strings,
        out->vector_bytes + out->fp_bytes + out->target_bytes + out->file_bytes, &tail);
    if (out->file_bytes) {
      out->files = asm_plus(
          &b, stack, tail + out->vector_bytes + out->fp_bytes + out->target_bytes);
    }
    if (out->target_bytes) {
      out->target = asm_plus(&b, stack, tail + out->vector_bytes + out->fp_bytes);
    }
    if (out->fp_bytes) {
      out->fp = asm_plus(&b, stack, tail + out->vector_bytes);
    }
    if (out->vector_bytes) {
      out->vectors = asm_plus(&b, stack, tail);
    }
  }
  uint32_t zero = asm_literal(&word, 0);
  for (unsigned j = 0; j < 16; j++) {
    state[j] = zero;
  }
  if (p[0].direction) {
    state[ASM_DIRECTION_SLOT] = ir_constant(&b, ZX01_BOOL, 0);
  }
  if (out->process) {
    state[4] = asm_start_stack(&word, out->strings, stack, out->service);
  } else if (p[0].live & asm_bit(4)) {
    state[4] = asm_literal(&word, ASM_STACK_BYTES);
  }
  ir_transfer(&b, UINT32_MAX, asm_edge(p, state, yes), (IrEdge){0});
  for (size_t i = 0; i < n; i++) {
    if (!p[i].reached) {
      continue;
    }
    if (p[i].site.block) {
      uint32_t first = ir_position(&b, p[i].site.block);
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
    if (asm_terminates(s + i)) {
      asm_release_maps(&b, &out->data);
      asm_terminate(&word, s + i, state, stack);
    } else if (op == ASM_BAD_TOKEN) {
      asm_release_stack(&b, &out->data, stack);
      uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
      ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
    } else if (op == ZIRAN_ASM_RETURN && out->process) {
      asm_release_maps(&b, &out->data);
      asm_terminate(&word, &(ZiranAsmStep64){.op = ZIRAN_ASM_ABORT}, NULL, stack);
    } else if (op == ZIRAN_ASM_RETURN) {
      uint32_t value = state[0];
      if (bits == 64) {
        value = ir_append(&b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, value}, 2);
      }
      if (memory) {
        asm_release_stack(&b, &out->data, stack);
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
        uint32_t test = asm_branch_test(word, s + i, state, stack, &out->data, &token,
                                        out->target, UINT32_MAX);
        ir_transfer(&b, test, taken, asm_edge(p + i + 1, state, no));
      }
    } else {
      asm_step(word, out, state, stack, s + i, &locked, machine, trap,
               op == ZIRAN_ASM_SYSCALL ? p[i + 1].live & asm_bit(11)
                                       : p[i + 1].live >> 16,
               UINT32_MAX);
      if (p[i + 1].site.block) {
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
      asm_release_stack(&b, &out->data, stack);
    }
    uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
    ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
  }
  out->fn->values = ir_finish(&b);
  ASM_STAGE_END();
  free(sig);
  free(queue);
  free(p);
  return 1;
invalid:
  ASM_STAGE_END();
  free(queue);
  free(p);
  return 0;
}

static inline int asm_flow_emit(void *context, const ZiranAsmStep64 *s, size_t n,
                                ZiranAsmStep64 *buffer, size_t capacity) {
  ASM_STAGE_BEGIN("calls");
  uint32_t calls = 0;
  for (size_t i = 0; i < n; ++i) {
    calls += s[i].op == ZIRAN_ASM_CALL;
  }
  if (!calls) {
    ASM_STAGE_END();
    return asm_flow_graph(context, s, n, 0, NULL);
  }
  size_t length;
  uint32_t *continuations = NULL;
  AsmOutput *out = context;
  ZiranAsmStep64 *expanded = asm_expand_calls(s, n, calls, &length, buffer, capacity,
                                              out->compact ? &continuations : NULL);
  ASM_STAGE_END();
  int ok = asm_flow_graph(context, expanded, length, 1, continuations);
  free(continuations);
  if (expanded != buffer) {
    free(expanded);
  }
  return ok;
}

static inline int asm_unit_graph(void *context, const ZiranAsmStep64 *s, size_t n,
                                 ZiranAsmStep64 *buffer, size_t capacity,
                                 const ZiranAsmSection *sections, size_t count) {
  AsmOutput *out = context;
  out->process = n && s[0].op == ZIRAN_ASM_JUMP && s[0].condition == 16 &&
                 s[0].reg == ZIRAN_ASM_PROCESS_ENTRY;
  out->data = (AsmMemory){
      .sections = sections, .count = count, .bases = calloc(count, sizeof(uint32_t))};
  out->data.functions = out->functions;
  if (count && !out->data.bases) {
    zx_error("cannot allocate assembly section addresses");
  }
  ASM_GRAPH_BEGIN(n);
  int ok = asm_flow_emit(out, s, n, buffer, capacity);
  ASM_GRAPH_END();
  free(out->data.bases);
  out->data = (AsmMemory){0};
  return ok;
}

static inline int asm_unit_emit(void *context, const ZiranAsmStep64 *s, size_t n,
                                const ZiranAsmSection *sections, size_t count) {
  return asm_unit_graph(context, s, n, NULL, 0, sections, count);
}

/* Release the preprocessing worker before building the graph, or on a
 * failed link that never reached the emitter. */
static inline void asm_finish_pairs(AsmOutput *out) {
  if (out->finish_pairs) {
    out->finish_pairs(out->pair_host);
    out->finish_pairs = NULL;
    out->pair = NULL;
    out->pair_host = NULL;
  }
}

static inline int asm_unit_edit(void *context, ZiranAsmStep64 *s, size_t n,
                                size_t capacity, const ZiranAsmSection *sections,
                                size_t count) {
  AsmOutput *out = context;
  asm_finish_pairs(out);
  /* The ordered NASM linker has resolved all symbols and transfers only
   * the step buffer and section bytes. Drop the source arena before the
   * graph worklist and per-instruction records are allocated. */
  if (out->release_sources) {
    out->release_sources(out->functions.context);
  }
  return asm_unit_graph(context, s, n, s, capacity, sections, count);
}

#include "asm_arm.h"
#undef ASM_GRAPH_BEGIN
#undef ASM_GRAPH_END
#undef ASM_STAGE_BEGIN
#undef ASM_STAGE_NEXT
#undef ASM_STAGE_END

typedef enum { ASM_GNU, ASM_INTEL, ASM_LINK_NASM } AsmInputMode;

/* Both paths use the same borrowed emitter. Keep the detected entry convention
 * on the output so the driver can distinguish a returning main from _start. */
static inline int asm_ir_sources(AsmOutput *out, const ZiranNasmSource *sources,
                                 size_t count, AsmInputMode mode, char *error,
                                 size_t capacity) {
  if (!out->functions.declare || !out->strings.intern || !sources || !count ||
      (mode != ASM_LINK_NASM && count != 1)) {
    asm_finish_pairs(out);
    return 0;
  }
  ZiranAsmUnit unit = {38, out, asm_unit_emit};
  int ok = mode == ASM_LINK_NASM
               ? ziran_asm_stream_nasm(sources, count, unit.version, out, asm_unit_edit,
                                       out->pair, out->pair_host, out->read_unit, error,
                                       capacity)
               : ziran_asm_direct_file(sources->source, sources->length,
                                       mode == ASM_INTEL, sources->includes, &unit,
                                       asm_arm_emit, error, capacity);
  asm_finish_pairs(out);
  if (!ok && error && capacity && out->diagnostic[0]) {
    snprintf(error, capacity, "%s", out->diagnostic);
  }
  return ok;
}
#endif
