#ifndef ZIRAN_ASM_STEP_H
#define ZIRAN_ASM_STEP_H

#include "asm_carry.h"
#include "asm_product.h"

/* A process may pop argc or move RSP. Count calls independently so that
 * a guest stack word cannot serve as a top-level continuation. */
static inline uint32_t asm_call_depth(const AsmWord *w, uint32_t target, unsigned op) {
  IrBuilder *b = w->builder;
  uint32_t addr = ir_arithmetic(b, ZX01_ADD, target, asm_ir_const(b, 8));
  uint32_t old = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &addr, 1);
  uint32_t next = asm_binary(w, op, old, asm_literal(w, 1));
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){addr, next}, 2);
  return old;
}

/* The two graph layouts share instruction semantics. An immediate supplied
 * by a row has already been masked to the guest operand width. */
static inline void asm_step(AsmWord word, AsmOutput *out, uint32_t *state,
                            uint32_t stack, const ZiranAsmStep64 *s, AsmLocked *locked,
                            uint32_t machine, uint32_t trap, unsigned flags,
                            uint32_t immediate) {
  IrBuilder *builder = word.builder;
  unsigned bits = word.bits, type = word.type, op = s->op;
  if (op == ZIRAN_ASM_TARGET) {
    ir_memory(builder, ZX01_STORE, ZX_STORE_I64,
              (uint32_t[]){out->target, state[asm_slot(s->reg)]}, 2);
  } else if (op == ZIRAN_ASM_X87) {
    asm_x87(&word, out->fp, &out->data, state, stack, s);
  } else if (op == ZIRAN_ASM_YMM) {
    asm_ymm(&word, out->vectors, state, s, &out->data, stack);
  } else if (op == ZIRAN_ASM_XMM) {
    asm_xmm(&word, out->vectors, state, s, flags, &out->data, stack);
  } else if (op == ZIRAN_ASM_SCAN) {
    asm_scan(&word, s, state, flags);
  } else if (op == ZIRAN_ASM_SYSCALL) {
    if (flags) {
      state[11] = asm_saved_flags(&word, state);
    }
    state[1] =
        immediate == UINT32_MAX ? asm_literal(&word, (uint32_t)s->operand) : immediate;
    state[0] = asm_child_call(asm_number(s))
                   ? asm_child_step(&word, out, stack, state, asm_number(s))
               : !asm_console(s) && asm_service_plan(asm_number(s)).blocks
                   ? asm_file_step(&word, out, stack, state, s)
               : asm_number(s) == 11
                   ? ir_append(builder, ZX01_CALL, ZX01_I64,
                               (uint32_t[]){out->data.unmap, out->data.directory,
                                            state[7], state[6]},
                               4)
               : asm_number(s) == 228
                   ? asm_clock_read(&word, &out->data, stack, out->clock, state)
               : asm_number(s) == 39
                   ? asm_pid(&word, out->identity)
                   : asm_console_io(&word, &out->data, stack, s, state);
  } else if (op == ZIRAN_ASM_CARRY) {
    if (s->operand == 2) {
      if (flags & 0xcc) {
        uint32_t cf = ir_append(builder, ZX01_NOT, ZX01_BOOL, state + 18, 1);
        state[19] = state[18];
        state[18] = cf;
        if (flags & 0xc0) {
          state[22] = asm_choose(builder, ZX01_BOOL, cf, cf, state[20]);
          state[23] = ir_append(builder, ZX01_NOT, ZX01_BOOL, state + 22, 1);
        }
      }
      return;
    }
    state[18] = ir_constant(builder, ZX01_BOOL, s->operand);
    state[19] = ir_constant(builder, ZX01_BOOL, !s->operand);
    state[22] = s->operand ? state[18] : state[20];
    state[23] = s->operand ? state[19] : state[21];
  } else if (op == ZIRAN_ASM_DIRECTION) {
    state[ASM_DIRECTION_SLOT] = ir_constant(builder, ZX01_BOOL, s->operand);
  } else if (asm_string_op(op)) {
    asm_string(&word, &out->data, state, stack, s);
  } else if (asm_cpu_query(op)) {
    asm_cpu(&word, state, machine, op, stack);
  } else if (op == ZIRAN_ASM_SIGN_HIGH) {
    uint32_t mask =
        asm_div_sign(&word, asm_slice(&word, state[0], 0, s->width), s->width);
    state[2] =
        asm_merge(&word, state[2], asm_slice(&word, mask, 0, s->width), 2, s->width);
  } else if (op == ZIRAN_ASM_PRODUCT) {
    asm_product(&word, s, state, flags);
  } else if (op == ZIRAN_ASM_DIV) {
    asm_divide(&word, s, state, trap);
  } else if (asm_is_rotate(op)) {
    asm_rotate(&word, s, state, flags);
  } else if (asm_is_shift(op)) {
    asm_shift(&word, s, state, flags);
  } else if (op >= ZIRAN_ASM_LOAD && op <= ZIRAN_ASM_POP) {
    if (op == ZIRAN_ASM_PUSH && out->process && s->condition) {
      asm_call_depth(&word, out->target, ZX01_ADD);
    }
    asm_memory_step(&word, &out->data, state, stack, s, locked, immediate);
  } else {
    unsigned width = s->width, dst = s->reg & 31, reg = asm_slot(dst);
    uint32_t old = state[reg];
    unsigned input = op == ZIRAN_ASM_MOV && s->condition ? s->condition & 127 : width;
    uint32_t y = immediate != UINT32_MAX ? immediate
                 : op == ZIRAN_ASM_SET   ? asm_literal(&word, 1)
                 : op == ZIRAN_ASM_NEG || op == ZIRAN_ASM_NOT || op == ZIRAN_ASM_BSWAP
                     ? asm_slice(&word, old, dst, width)
                 : (s->reg & ZIRAN_ASM_IMMEDIATE)
                     ? asm_literal(&word, s->operand & asm_mask(width))
                     : asm_slice(&word, state[asm_slot(s->operand)], s->operand, input);
    if (s->condition & ZIRAN_ASM_SIGNED) {
      uint32_t sign = asm_literal(&word, UINT64_C(1) << (input - 1));
      y = asm_binary(&word, ZX01_SUB, asm_binary(&word, ZX01_XOR, y, sign), sign);
      y = asm_slice(&word, y, 0, width);
    }
    if (op == ZIRAN_ASM_MOV) {
      state[reg] = asm_merge(&word, old, y, dst, width);
    } else if (op == ZIRAN_ASM_WRITE_IF) {
      uint32_t value = asm_merge(&word, old, y, dst, width);
      state[reg] = ir_append(builder, ZX01_SELECT, type,
                             (uint32_t[]){state[16 + s->condition], value, old}, 3);
    } else if (op == ZIRAN_ASM_CMOV || op == ZIRAN_ASM_SET) {
      uint32_t no_value = op == ZIRAN_ASM_SET ? asm_literal(&word, 0)
                                              : asm_slice(&word, old, dst, width);
      uint32_t selected =
          ir_append(builder, ZX01_SELECT, type,
                    (uint32_t[]){state[16 + s->condition], y, no_value}, 3);
      state[reg] = asm_merge(&word, old, selected, dst, width);
    } else if (op == ZIRAN_ASM_NOT) {
      uint32_t inverted =
          asm_binary(&word, ZX01_XOR, y, asm_literal(&word, asm_mask(width)));
      state[reg] = asm_merge(&word, old, inverted, dst, width);
    } else if (op == ZIRAN_ASM_BSWAP) {
      state[reg] = asm_swap_bytes(&word, y, width);
    } else if (op == ZIRAN_ASM_BT) {
      uint32_t index = asm_binary(&word, ZX01_BAND, y, asm_literal(&word, width - 1));
      uint32_t bit = asm_binary(&word, ZX01_SHL, asm_literal(&word, 1), index);
      uint32_t set = asm_binary(&word, ZX01_BAND, old, bit);
      uint32_t empty = asm_literal(&word, 0);
      state[18] = asm_compare(&word, 1, set, empty);
      state[19] = asm_compare(&word, 0, set, empty);
      if (s->condition) {
        unsigned code = s->condition == ZIRAN_ASM_BIT_SET     ? ZX01_BOR
                        : s->condition == ZIRAN_ASM_BIT_RESET ? ZX01_BAND
                                                              : ZX01_XOR;
        if (code == ZX01_BAND) {
          bit = asm_binary(&word, ZX01_XOR, bit, asm_literal(&word, UINT64_MAX));
        }
        uint32_t value = asm_binary(&word, code, old, bit);
        state[reg] =
            asm_merge(&word, old, asm_slice(&word, value, 0, width), dst, width);
      }
    } else if ((op == ZIRAN_ASM_ADD || op == ZIRAN_ASM_SUB) &&
               s->condition == ZIRAN_ASM_USE_CARRY) {
      asm_with_carry(&word, s, state, y, flags);
    } else if (op == ZIRAN_ASM_IMUL) {
      uint32_t x = asm_slice(&word, old, dst, width);
      uint32_t product = asm_binary(&word, ZX01_MUL, x, y);
      state[reg] =
          asm_merge(&word, old, asm_slice(&word, product, 0, width), dst, width);
      uint32_t live = flags;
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
      uint32_t live = flags;
      for (unsigned cc = 0; live; cc++, live >>= 1) {
        if (!(live & 1)) {
          continue;
        }
        if (s->condition == ZIRAN_ASM_KEEP_CARRY) {
          if (cc == 2 || cc == 3) {
            continue;
          }
          if (cc == 6 || cc == 7) {
            uint32_t zero = asm_compare(&word, 0, r, asm_literal(&word, 0));
            uint32_t equal = ir_constant(builder, ZX01_BOOL, cc == 6);
            state[16 + cc] =
                ir_append(builder, ZX01_SELECT, ZX01_BOOL,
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
}

static inline uint32_t asm_branch_test(AsmWord word, const ZiranAsmStep64 *s,
                                       uint32_t *state, uint32_t stack, uint32_t *token,
                                       uint32_t target, uint32_t pivot) {
  unsigned cc = s->condition;
  uint32_t test;
  if (cc == ASM_STACK_EMPTY) {
    test = s->reg
               ? asm_compare(&word, 0, asm_call_depth(&word, target, ZX01_SUB),
                             asm_literal(&word, 0))
               : asm_compare(&word, 0, state[4], asm_literal(&word, ASM_STACK_BYTES));
  } else if (cc == ASM_POP_TOKEN) {
    uint32_t addr = asm_stack_address(&word, stack, state[4], 64, 1);
    *token = ir_memory(word.builder, ZX01_LOAD, ZX_LOAD_I64, &addr, 1);
    state[4] = asm_binary(&word, ZX01_ADD, state[4], asm_literal(&word, 8));
    /* One unsigned range check rejects both zero and oversized tokens. */
    uint32_t index = asm_binary(&word, ZX01_SUB, *token, asm_literal(&word, 1));
    test = asm_compare(&word, 9, index, asm_literal(&word, s->operand >> 32));
  } else if (cc == ZIRAN_ASM_TARGET_EQ || cc == ZIRAN_ASM_TARGET_ABOVE) {
    uint32_t saved = ir_memory(word.builder, ZX01_LOAD, ZX_LOAD_I64, &target, 1);
    if (pivot == UINT32_MAX) {
      pivot = asm_literal(&word, s->operand >> 32);
    }
    test = asm_compare(&word, cc == ZIRAN_ASM_TARGET_EQ ? 0 : 8, saved, pivot);
  } else if (cc == ASM_TOKEN_ABOVE) {
    test = asm_compare(&word, 8, *token, asm_literal(&word, s->operand >> 32));
  } else {
    test = state[16 + cc];
  }
  return test;
}
#endif
