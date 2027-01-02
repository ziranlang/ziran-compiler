#ifndef ZIRAN_ASM_COMPACT_H
#define ZIRAN_ASM_COMPACT_H
#include "asm_rows.h"

enum {
  ASM_STATE_SLOTS = ASM_DIRECTION_SLOT + 1,
  ASM_STATE_BYTES = ASM_STATE_SLOTS * 8
};

static inline uint32_t asm_plus(IrBuilder *b, uint32_t base, unsigned offset) {
  return offset ? ir_arithmetic(b, ZX01_ADD, base, asm_ir_const(b, offset)) : base;
}

static inline uint32_t asm_field(IrBuilder *b, uint32_t row, unsigned offset,
                                 unsigned bytes) {
  uint32_t addr = asm_plus(b, row, offset);
  if (bytes == 3) {
    AsmWord w = {b, ZX01_I32, 32};
    uint32_t lo = asm_field(b, addr, 0, 2), hi = asm_field(b, addr, 2, 1);
    return asm_binary(&w, ZX01_BOR, lo,
                      asm_binary(&w, ZX01_SHL, hi, asm_ir_const(b, 16)));
  }
  unsigned kind = bytes == 8   ? ZX_LOAD_I64
                  : bytes == 4 ? ZX_LOAD_I32
                  : bytes == 2 ? ZX_LOAD_U16
                               : ZX_LOAD_U8;
  return ir_memory(b, ZX01_LOAD, kind, &addr, 1);
}

/* Emit internal nodes in preorder. A subtree with k leaves occupies k-1
 * internal blocks. All leaves share the dominating PC and row address. */
static inline void asm_select_shape(const AsmWord *w, const AsmShape *a, uint32_t tag,
                                    uint32_t lo, uint32_t hi) {
  if (hi - lo < 2) {
    return;
  }
  IrBuilder *b = w->builder;
  uint32_t at = b->next, mid = lo + (hi - lo) / 2;
  ir_position(b, at);
  uint32_t left = mid - lo == 1 ? a[lo].block : at + 1,
           right = hi - mid == 1 ? a[mid].block : at + mid - lo;
  uint32_t test = asm_compare(w, 7, tag, asm_literal(w, mid - 1));
  ir_transfer(b, test, (IrEdge){left, 0, NULL}, (IrEdge){right, 0, NULL});
  asm_select_shape(w, a, tag, lo, mid);
  asm_select_shape(w, a, tag, mid, hi);
}

static inline int asm_bool_slot(unsigned j) {
  return (j >= 16 && j < 32) || j == ASM_DIRECTION_SLOT;
}

static inline uint32_t asm_slot_address(const AsmWord *w, uint32_t base, unsigned j,
                                        uint32_t pair) {
  if (pair == UINT32_MAX || j > 2) {
    return asm_plus(w->builder, base, j * 8);
  }
  uint32_t field = j ? asm_binary(w, ZX01_LSHR, pair, asm_literal(w, j * 4)) : pair;
  uint32_t index = asm_binary(w, ZX01_BAND, field, asm_literal(w, 15));
  return asm_binary(w, ZX01_ADD, base,
                    asm_binary(w, ZX01_SHL, index, asm_literal(w, 3)));
}

#include "asm_threads.h"

static inline unsigned asm_flag_inputs(AsmKey k) {
  return asm_live_in(&k.step, k.step.op == ZIRAN_ASM_SYSCALL ? k.flags : k.flags << 16,
                     0) >>
         16;
}

static inline void asm_compact(AsmOutput *out, const ZiranAsmStep64 *s, size_t n,
                               AsmPoint *p, int balance, uint32_t machine, int division,
                               const uint32_t *continuations) {
  ASM_STAGE_BEGIN("rows");
  AsmRows r = asm_rows(s, n, p, &out->data, continuations);
  ASM_STAGE_NEXT("setup");
  uint32_t tick = 1 + (out->process ? ASM_START_BLOCKS : 0);
  uint32_t dispatch = tick + (out->threaded ? ASM_SCHEDULE_BLOCKS : 0);
  uint32_t blocks = dispatch + r.count;
  for (uint32_t i = 0; i < r.count; i++) {
    AsmShape *a = r.shape + i;
    a->block = blocks++;
    const ZiranAsmStep64 *t = s + a->first;
    if (out->check_flags && !asm_fused(s, *a)) {
      for (uint32_t j = 0; j < a->count; j++) {
        blocks += !!asm_flag_inputs(j ? asm_key(t + j, p + a->first + j, 1) : a->key);
      }
    }
    blocks += asm_process_blocks(t, NULL, 0, NULL) + asm_fp_blocks(t);
    if (t->op == ZIRAN_ASM_DIV) {
      blocks += asm_div_blocks(t);
    }
    if (asm_cpu_query(t->op)) {
      blocks += 2;
    }
    if (asm_string_op(t->op) && t->condition) {
      blocks += 3;
    }
  }
  uint32_t done = blocks;
  blocks += balance;
  uint32_t trap = blocks;
  blocks += division || balance || out->check_flags;
  IrSignature *sig = calloc(blocks, sizeof *sig);
  if (!sig) {
    zx_error("cannot allocate compact signatures");
  }
  uint32_t i32 = ZX01_I32, wide[] = {ZX01_I64, ZX01_I64, ZX01_I64};
  if (out->process) {
    asm_start_signatures(sig);
  }
  sig[tick] = sig[dispatch] = (IrSignature){&i32, 1};
  if (balance) {
    sig[done] = (IrSignature){&i32, 1};
  }
  for (uint32_t i = 0; i < r.count; i++) {
    AsmShape a = r.shape[i];
    const ZiranAsmStep64 *t = s + a.first;
    asm_process_blocks(
        t, sig, a.block + 1 + (out->check_flags && asm_flag_inputs(a.key)), wide);
    if (t->op == ZIRAN_ASM_DIV && t->width == 64) {
      sig[a.block + 3] = (IrSignature){wide, 3};
      sig[a.block + 4] = (IrSignature){wide, 2};
    }
    if (asm_string_op(t->op) && t->condition) {
      sig[a.block + 1] = (IrSignature){wide, t->op == ZIRAN_ASM_STOS ? 2u : 3u};
    }
  }
  IrBuilder b = ir_begin(&out->fn->body, out->types, ZX01_I32, sig, blocks);
  AsmWord w = {&b, ZX01_I64, 64}, small = {&b, ZX01_I32, 32};
  ir_position(&b, 0);
  uint32_t tail, units = (r.size + 1) / 2;
  uint32_t private_bytes =
      ASM_STATE_BYTES + out->vector_bytes + out->fp_bytes + out->target_bytes;
  AsmThreads threads = {.stride = ASM_CONTEXT + private_bytes};
  uint32_t context_bytes =
      out->threaded ? ASM_POOL_HEADER + ASM_THREADS * threads.stride : private_bytes;
  uint32_t stack = asm_allocate(&b, &out->data, out->strings,
                                context_bytes + out->file_bytes + 2ULL * units, &tail);
  if (out->file_bytes) {
    out->files = asm_plus(&b, stack, tail);
  }
  threads.pool = asm_plus(&b, stack, tail + out->file_bytes);
  uint32_t regs = out->threaded
                      ? asm_plus(&b, threads.pool, ASM_POOL_HEADER + ASM_CONTEXT)
                      : threads.pool;
  uint32_t table = asm_plus(&b, threads.pool, context_bytes);
  uint32_t sp = asm_plus(&b, regs, 32),
           top = out->process ? asm_start_stack(&w, out->strings, stack, out->service)
                              : asm_literal(&w, ASM_STACK_BYTES);
  ir_memory(&b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){sp, top}, 2);
  uint32_t id = out->strings.intern(out->strings.context, r.units, units);
  free(r.units);
  uint32_t text = ir_append(&b, ZX01_STRING, ZX01_TEXT, &id, 1);
  uint32_t data = ir_append(&b, ZX01_BOX, ZX01_DYN, &text, 1);
  ir_memory(&b, ZX01_MEMORY, ZX_MEMORY_UNIT_DATA,
            (uint32_t[]){table, data, asm_ir_const(&b, units)}, 3);
  uint32_t pc;
  if (out->threaded) {
    pc = asm_thread_schedule(&w, out, &threads, stack, tick);
    regs = threads.regs;
  } else {
    uint32_t start = asm_ir_const(&b, 0);
    ir_transfer(&b, UINT32_MAX, (IrEdge){dispatch, 1, &start}, (IrEdge){0});
    pc = ir_position(&b, dispatch);
  }
  if (out->vector_bytes) {
    out->vectors = asm_plus(&b, regs, ASM_STATE_BYTES);
  }
  if (out->fp_bytes) {
    out->fp = asm_plus(&b, regs, ASM_STATE_BYTES + out->vector_bytes);
  }
  if (out->target_bytes) {
    out->target =
        asm_plus(&b, regs, ASM_STATE_BYTES + out->vector_bytes + out->fp_bytes);
  }
  ASM_STAGE_NEXT("emit");
  uint32_t row = ir_arithmetic(&b, ZX01_ADD, table, pc);
  uint32_t tag = asm_field(&b, row, 0, 1);
  if (r.count > 255) {
    /* The first byte already partitions the tags. Keep the extended load
     * and its subtree off the path for all 255 short forms. */
    uint32_t extended = asm_compare(&small, 0, tag, asm_ir_const(&b, 255));
    ir_transfer(&b, extended, (IrEdge){dispatch + 255, 0, NULL},
                (IrEdge){dispatch + 1, 0, NULL});
    asm_select_shape(&small, r.shape, tag, 0, 255);
    ir_position(&b, dispatch + 255);
    uint32_t full = asm_field(&b, row, 1, 2);
    ir_transfer(&b, UINT32_MAX,
                (IrEdge){r.count == 256 ? r.shape[255].block : b.next, 0, NULL},
                (IrEdge){0});
    asm_select_shape(&small, r.shape, full, 255, r.count);
  } else {
    ir_transfer(&b, UINT32_MAX, (IrEdge){dispatch + 1, 0, NULL}, (IrEdge){0});
    asm_select_shape(&small, r.shape, tag, 0, r.count);
  }
  for (uint32_t i = 0; i < r.count; i++) {
    AsmShape a = r.shape[i];
    ir_position(&b, a.block);
    AsmLocked lock = {0};
    int fused = asm_fused(s, a);
    uint32_t steps = fused ? 1 : a.count;
    for (uint32_t j = 0; j < steps; j++) {
      uint32_t index = a.first + j;
      AsmKey k = j ? asm_key(s + index, p + index, 1) : a.key;
      const ZiranAsmStep64 *t = steps > 1 ? s + index : &k.step;
      unsigned op = t->op, off = asm_tag_size(i);
      uint32_t pair = k.registers ? asm_field(&b, row, off, k.registers) : UINT32_MAX;
      off += k.registers;
      uint32_t imm = UINT32_MAX;
      if (k.bytes) {
        int displacement = asm_has_displacement(t);
        if (displacement && k.bytes == 2) {
          uint32_t addr = asm_plus(&b, row, off);
          imm = ir_memory(&b, ZX01_LOAD, ZX_LOAD_S16, &addr, 1);
        } else {
          imm = asm_field(&b, row, off, k.bytes);
        }
        if (k.bytes < 8) {
          imm = ir_append(&b, ZX01_CONVERT, ZX01_I64,
                          (uint32_t[]){displacement ? 1u : 2u, imm}, 2);
        }
      }
      uint32_t state[ASM_STATE_SLOTS], before[ASM_STATE_SLOTS],
          live = asm_live_in(t, op == ZIRAN_ASM_SYSCALL ? k.flags : k.flags << 16,
                             balance);
      uint32_t checked = UINT32_MAX;
      for (unsigned z = 0; z < ASM_STATE_SLOTS; z++) {
        int load = z < 32   ? (live & asm_bit(z)) != 0
                   : z < 34 ? ((t->reg & 31) == z - 32 + ZIRAN_ASM_TEMP ||
                               t->operand == z - 32 + ZIRAN_ASM_TEMP)
                            : asm_string_op(op) || (op == ZIRAN_ASM_SYSCALL && k.flags);
        uint32_t v = UINT32_MAX;
        if (load) {
          uint32_t addr = asm_slot_address(&small, regs, z, pair);
          v = asm_field(&b, addr, 0, 8);
          if (out->check_flags && z >= 16 && z < 32) {
            checked = checked == UINT32_MAX ? v : asm_binary(&w, ZX01_BOR, checked, v);
          }
          if (asm_bool_slot(z)) {
            v = asm_compare(&w, 1, v, asm_literal(&w, 0));
          }
        }
        state[z] = before[z] = v;
      }
      if (checked != UINT32_MAX) {
        uint32_t valid = asm_compare(&w, 7, checked, asm_literal(&w, 1));
        if (asm_is_shift(op) && !(t->reg & ZIRAN_ASM_IMMEDIATE)) {
          uint32_t count = asm_binary(&w, ZX01_BAND, state[1],
                                      asm_literal(&w, t->width == 64 ? 63 : 31));
          uint32_t moving = asm_compare(&w, 1, count, asm_literal(&w, 0));
          valid = asm_choose(&b, ZX01_BOOL, moving, moving, valid);
        }
        ir_transfer(&b, valid, (IrEdge){b.next, 0, NULL}, (IrEdge){trap, 0, NULL});
        ir_position(&b, b.next);
        /* The successful guard preserves the locked address and cannot yield. */
        if (lock.load) {
          lock.block = b.next;
        }
      }
      if (out->threaded && op == ZIRAN_ASM_SYSCALL && asm_number(t) == 60) {
        asm_thread_exit(&w, out, &threads, stack, state[7], tick);
        continue;
      }
      if (asm_terminates(t)) {
        asm_release_maps(&b, &out->data);
        asm_terminate(&w, t, state, stack);
        continue;
      }
      if (op == ASM_BAD_TOKEN) {
        asm_release_stack(&b, &out->data, stack);
        uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
        ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
        continue;
      }
      if (op == ZIRAN_ASM_RETURN && out->process) {
        asm_release_maps(&b, &out->data);
        asm_terminate(&w, &(ZiranAsmStep64){.op = ZIRAN_ASM_ABORT}, NULL, stack);
        continue;
      }
      if (op == ZIRAN_ASM_RETURN) {
        uint32_t value = asm_truncate(&b, state[0]);
        if (balance) {
          uint32_t ok = asm_compare(&w, 0, state[4], top);
          ir_transfer(&b, ok, (IrEdge){done, 1, &value}, (IrEdge){trap, 0, NULL});
        } else {
          asm_release_stack(&b, &out->data, stack);
          ir_return(&b, value);
        }
        continue;
      }
      uint32_t next = asm_plus(&b, pc, a.length);
      if (op == ZIRAN_ASM_JUMP) {
        /* The two synthetic return rows are unique. Their operands and
         * successors are fixed even when reached without a table lookup. */
        int returning =
            t->condition == ASM_STACK_EMPTY || t->condition == ASM_POP_TOKEN;
        uint32_t target =
            returning ? asm_ir_const(&b, p[(uint32_t)s[index].operand].site.block)
                      : asm_field(&b, row, off + k.bytes, r.branch);
        if (t->condition == 16) {
          next = target;
        } else {
          uint32_t token = UINT32_MAX;
          uint32_t test =
              asm_branch_test(w, t, state, stack, &out->data, &token, out->target, imm);
          if (t->condition == ASM_STACK_EMPTY) {
            uint32_t pop = r.shape[p[index + 1].incoming].block;
            ir_transfer(&b, test, (IrEdge){tick, 1, &target}, (IrEdge){pop, 0, NULL});
            continue;
          }
          if (t->condition == ASM_POP_TOKEN) {
            /* Both SELECT arms execute. Clamp invalid tokens before computing
             * the address, then let the original edge deliver the trap. */
            uint32_t index = asm_binary(&small, ZX01_SUB, asm_truncate(&b, token),
                                        asm_ir_const(&b, 1));
            uint32_t safe =
                ir_append(&b, ZX01_SELECT, ZX01_I32,
                          (uint32_t[]){test, asm_ir_const(&b, 0), index}, 3);
            uint32_t offset =
                asm_binary(&small, ZX01_MUL, safe, asm_ir_const(&b, r.branch));
            uint32_t entry = asm_binary(&small, ZX01_ADD, table, offset);
            next = asm_field(&b, entry, r.returns, r.branch);
          }
          next =
              ir_append(&b, ZX01_SELECT, ZX01_I32, (uint32_t[]){test, target, next}, 3);
        }
      } else if (k.registers && op == ZIRAN_ASM_XMM && !asm_vector_access(t)) {
        uint32_t dst = out->vectors, src = out->vectors;
        if (!asm_xmm_gpr(t)) {
          uint32_t reg = asm_binary(&small, ZX01_BAND, pair, asm_ir_const(&b, 15));
          dst = asm_binary(&small, ZX01_ADD, dst,
                           asm_binary(&small, ZX01_SHL, reg, asm_ir_const(&b, 4)));
        }
        if (!(t->condition & ZIRAN_XMM_GPR)) {
          uint32_t offset = asm_binary(&small, ZX01_BAND, pair, asm_ir_const(&b, 240));
          src = asm_binary(&small, ZX01_ADD, src, offset);
        }
        asm_xmm(&w, dst, src, state, t, k.flags, &out->data, stack);
      } else if (k.registers && asm_vector_access(t)) {
        /* Register 16 is the assembler's private vector temporary and
         * keeps its fixed slot. A real register uses the row's low nibble. */
        uint32_t vectors = out->vectors;
        if (t->reg < 16) {
          uint32_t index = asm_binary(&small, ZX01_BAND, pair, asm_ir_const(&b, 15));
          vectors =
              asm_binary(&small, ZX01_ADD, vectors,
                         asm_binary(&small, ZX01_SHL, index, asm_ir_const(&b, 4)));
        }
        asm_packed_memory(&w, vectors, state, t, &out->data, stack, imm);
      } else if (op == ZIRAN_ASM_SYSCALL &&
                 (asm_number(t) == 56 || asm_number(t) == 202)) {
        if (k.flags) {
          state[11] = asm_saved_flags(&w, state);
        }
        state[1] = imm;
        state[0] = asm_number(t) == 56
                       ? asm_thread_clone(&w, out, &threads, stack, state, next)
                       : asm_thread_futex(&w, out, &threads, stack, state);
      } else {
        if (out->threaded && op == ZIRAN_ASM_SYSCALL && asm_number(t) == 24) {
          asm_thread_store(&b, threads.pool, ASM_BUDGET, asm_ir_const(&b, 0), 0);
        }
        asm_step(w, out, state, stack, t, &lock, machine, trap, k.flags, imm);
      }
      if (fused) {
        uint32_t target = asm_field(&b, row, off + k.bytes, r.branch);
        if (op == ZIRAN_ASM_PUSH) {
          next = target;
        } else {
          uint32_t test = state[16 + s[index + 1].condition];
          next = asm_choose(&b, ZX01_I32, test, target, next);
          ir_transfer(&b, UINT32_MAX, (IrEdge){tick, 1, &next}, (IrEdge){0});
          continue;
        }
      }
      for (unsigned z = 0; z < ASM_STATE_SLOTS; z++) {
        /* Flag cells are normally zero or one. Poison any undefined
         * predicate that could reach a consumer via the return table. */
        if (z >= 16 && z < 32 &&
            (asm_undefined_flags(op) & k.flags & asm_bit(z - 16))) {
          uint32_t at = asm_plus(&b, regs, z * 8);
          ir_memory(&b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){at, asm_literal(&w, 2)},
                    2);
          continue;
        }
        if ((z == 32 && asm_string_op(op)) || state[z] == before[z] ||
            state[z] == UINT32_MAX ||
            (z >= 16 && z < 32 && !(k.flags & asm_bit(z - 16)))) {
          continue;
        }
        uint32_t addr = asm_slot_address(&small, regs, z, pair), v = state[z];
        if (asm_bool_slot(z)) {
          v = ir_append(&b, ZX01_SELECT, ZX01_I64,
                        (uint32_t[]){v, asm_literal(&w, 1), asm_literal(&w, 0)}, 3);
        }
        ir_memory(&b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){addr, v}, 2);
      }
      if (j + 1 == steps) {
        ir_transfer(&b, UINT32_MAX, (IrEdge){tick, 1, &next}, (IrEdge){0});
      }
    }
    if (lock.load) {
      zx_error("unterminated compact locked update");
    }
  }
  if (balance) {
    uint32_t value = ir_position(&b, done);
    asm_release_stack(&b, &out->data, stack);
    ir_return(&b, value);
  }
  if (division || balance || out->check_flags) {
    ir_position(&b, trap);
    asm_release_stack(&b, &out->data, stack);
    uint32_t invalid = ir_append(&b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
    ir_append(&b, ZX01_THROW, ZX01_VOID, &invalid, 1);
  }
  out->fn->values = ir_finish(&b);
  free(sig);
  free(r.shape);
  ASM_STAGE_END();
}
#endif
