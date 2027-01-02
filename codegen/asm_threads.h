#ifndef ZIRAN_ASM_THREADS_H
#define ZIRAN_ASM_THREADS_H

/* Guest threads share the address space, descriptor table and immutable
 * code. Each row owns its continuation, integer, vector and x87 state.
 * The only scheduling boundaries are complete compact rows, including
 * the entire read/modify/write sequence of a locked operation. */
enum {
  ASM_THREADS = 8,
  ASM_QUANTUM = 256,
  ASM_CURRENT = 0,
  ASM_BUDGET = 4,
  ASM_SERIAL = 8,
  ASM_EXIT_CODE = 12,
  ASM_POOL_HEADER = 16,
  ASM_STATUS = 0,
  ASM_RESUME = 4,
  ASM_WAIT_KEY = 8,
  ASM_CLEAR_TID = 16,
  ASM_CONTEXT = 24,
  ASM_READY = 1,
  ASM_WAITING = 2,
  ASM_SCHEDULE_BLOCKS = 5
};

typedef struct {
  uint32_t pool, stride, current, regs;
} AsmThreads;

static inline void asm_thread_store(IrBuilder *b, uint32_t base, unsigned off,
                                    uint32_t value, int wide) {
  ir_memory(b, ZX01_STORE, wide ? ZX_STORE_I64 : ZX_STORE_I32,
            (uint32_t[]){asm_plus(b, base, off), value}, 2);
}

static inline uint32_t asm_thread_row(IrBuilder *b, const AsmThreads *t,
                                      uint32_t index) {
  uint32_t offset = ir_arithmetic(b, ZX01_MUL, index, asm_ir_const(b, t->stride));
  return ir_arithmetic(b, ZX01_ADD, asm_plus(b, t->pool, ASM_POOL_HEADER), offset);
}

static inline uint32_t asm_thread_schedule(const AsmWord *w, AsmOutput *out,
                                           AsmThreads *t, uint32_t stack,
                                           uint32_t tick) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t zero = asm_ir_const(b, 0), one = asm_ir_const(b, 1),
           ready = asm_ir_const(b, ASM_READY);
  uint32_t first = asm_thread_row(b, t, zero);
  asm_thread_store(b, first, ASM_STATUS, ready, 0);
  asm_thread_store(b, t->pool, ASM_SERIAL, one, 0);
  asm_thread_store(b, t->pool, ASM_BUDGET, asm_ir_const(b, ASM_QUANTUM), 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){tick, 1, &zero}, (IrEdge){0});
  uint32_t pc = ir_position(b, tick), dispatch = tick + ASM_SCHEDULE_BLOCKS;
  uint32_t budget = asm_field(b, t->pool, ASM_BUDGET, 4);
  asm_thread_store(b, t->pool, ASM_BUDGET, asm_binary(&u, ZX01_SUB, budget, one), 0);
  ir_transfer(b, asm_compare(&u, 1, budget, zero), (IrEdge){dispatch, 1, &pc},
              (IrEdge){tick + 1, 0, NULL});
  ir_position(b, tick + 1);
  uint32_t old = asm_field(b, t->pool, ASM_CURRENT, 4);
  asm_thread_store(b, asm_thread_row(b, t, old), ASM_RESUME, pc, 0);
  uint32_t none = asm_ir_const(b, ASM_THREADS), chosen = none, active = zero;
  /* Visit in reverse order so the next runnable slot wins. */
  for (unsigned i = ASM_THREADS; i; i--) {
    uint32_t index = asm_binary(&u, ZX01_BAND, asm_plus(b, old, i),
                                asm_ir_const(b, ASM_THREADS - 1));
    uint32_t status = asm_field(b, asm_thread_row(b, t, index), ASM_STATUS, 4);
    active = asm_binary(&u, ZX01_BOR, active, status);
    chosen = asm_choose(b, ZX01_I32, asm_compare(&u, 0, status, ready), index, chosen);
  }
  uint32_t found = asm_compare(&u, 1, chosen, none);
  uint32_t safe = asm_choose(b, ZX01_I32, found, chosen, zero);
  uint32_t resume = asm_field(b, asm_thread_row(b, t, safe), ASM_RESUME, 4);
  asm_thread_store(b, t->pool, ASM_CURRENT, safe, 0);
  asm_thread_store(b, t->pool, ASM_BUDGET, asm_ir_const(b, ASM_QUANTUM - 1), 0);
  ir_transfer(b, found, (IrEdge){dispatch, 1, &resume}, (IrEdge){tick + 2, 0, NULL});
  ir_position(b, tick + 2);
  /* No external agent can wake a private guest futex. Trap a deadlocked
   * group instead of silently reporting successful termination. */
  uint32_t code = asm_field(b, t->pool, ASM_EXIT_CODE, 4);
  uint32_t state[8] = {0};
  state[7] = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, code}, 2);
  asm_release_maps(b, &out->data);
  ir_transfer(b, asm_compare(&u, 0, active, zero), (IrEdge){tick + 3, 0, NULL},
              (IrEdge){tick + 4, 0, NULL});
  ir_position(b, tick + 3);
  asm_terminate(w, &(ZiranAsmStep64){.op = ZIRAN_ASM_SYSCALL}, state, stack);
  ir_position(b, tick + 4);
  asm_terminate(w, &(ZiranAsmStep64){.op = ZIRAN_ASM_ABORT}, NULL, stack);
  pc = ir_position(b, dispatch);
  t->current = asm_thread_row(b, t, asm_field(b, t->pool, ASM_CURRENT, 4));
  t->regs = asm_plus(b, t->current, ASM_CONTEXT);
  return pc;
}

static inline uint32_t asm_thread_clone(const AsmWord *w, AsmOutput *out,
                                        const AsmThreads *t, uint32_t stack,
                                        const uint32_t *state, uint32_t next) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t done = b->next + asm_service_plan(56).blocks - 1;
  uint32_t zero = asm_literal(w, 0), nil = asm_ir_const(b, 0),
           bad = asm_ir_const(b, UINT32_MAX);
  uint32_t fault = asm_literal(w, 0ULL - 14), invalid = asm_literal(w, 0ULL - 22);
  /* CLONE_VM|FS|FILES|SIGHAND|THREAD|SYSVSEM, optional PARENT_SETTID and
   * CHILD_CLEARTID. No host thread, TLS pointer or native stack is exposed. */
  uint32_t flags = state[7],
           base = asm_binary(w, ZX01_BAND, flags, asm_literal(w, ~0x300000ULL));
  asm_file_check(b, asm_compare(w, 0, base, asm_literal(w, 0x50f00)), done, invalid);
  uint32_t parent = asm_compare(
      w, 1, asm_binary(w, ZX01_BAND, flags, asm_literal(w, 0x100000)), zero);
  uint32_t clear = asm_compare(
      w, 1, asm_binary(w, ZX01_BAND, flags, asm_literal(w, 0x200000)), zero);
  uint32_t sp = state[6];
  asm_file_check(b, asm_compare(w, 1, sp, zero), done, invalid);
  uint32_t byte = asm_io_record(w, &out->data, stack,
                                asm_binary(w, ZX01_SUB, sp, asm_literal(w, 1)), 1, 1);
  asm_file_check(b, asm_compare(&u, 1, byte, bad), done, fault);
  uint32_t ptr = asm_io_record(w, &out->data, stack, state[2], 4, 1);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, parent, asm_compare(&u, 1, ptr, bad),
                            ir_constant(b, ZX01_BOOL, 1)),
                 done, fault);
  uint32_t child = nil;
  for (unsigned i = ASM_THREADS; i; i--) {
    uint32_t row = asm_plus(b, t->pool, ASM_POOL_HEADER + (i - 1) * t->stride);
    uint32_t free_slot = asm_compare(&u, 0, asm_field(b, row, ASM_STATUS, 4), nil);
    child = asm_choose(b, ZX01_I32, free_slot, row, child);
  }
  asm_file_check(b, asm_compare(&u, 1, child, nil), done, asm_literal(w, 0ULL - 11));
  uint32_t id = asm_plus(b, asm_field(b, t->pool, ASM_SERIAL, 4), 1);
  asm_thread_store(b, t->pool, ASM_SERIAL, id, 0);
  uint32_t dst = asm_choose(b, ZX01_I32, parent, ptr, child);
  asm_thread_store(b, dst, 0, id, 0);
  asm_flush_store(b, &out->data, dst);
  asm_thread_store(b, child, ASM_STATUS, asm_ir_const(b, ASM_READY), 0);
  asm_thread_store(b, child, ASM_RESUME, next, 0);
  asm_thread_store(b, child, ASM_CLEAR_TID,
                   asm_choose(b, ZX01_I64, clear, state[10], zero), 1);
  uint32_t regs = asm_plus(b, child, ASM_CONTEXT);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY,
            (uint32_t[]){regs, t->regs, asm_ir_const(b, t->stride - ASM_CONTEXT)}, 3);
  asm_thread_store(b, regs, 0, zero, 1);
  asm_thread_store(b, regs, 32, sp, 1);
  asm_thread_store(b, regs, 8, state[1], 1);
  if (state[11] != UINT32_MAX) {
    asm_thread_store(b, regs, 88, state[11], 1);
  }
  uint32_t tid = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, id}, 2);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &tid}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_thread_wake(const AsmWord *w, const AsmThreads *t,
                                       uint32_t key, uint32_t limit) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t count = asm_literal(w, 0), one = asm_literal(w, 1);
  for (unsigned i = 0; i < ASM_THREADS; i++) {
    uint32_t row = asm_plus(b, t->pool, ASM_POOL_HEADER + i * t->stride);
    uint32_t status = asm_field(b, row, ASM_STATUS, 4);
    uint32_t match = asm_compare(&u, 0, status, asm_ir_const(b, ASM_WAITING));
    match =
        asm_choose(b, ZX01_BOOL, match,
                   asm_compare(w, 0, asm_field(b, row, ASM_WAIT_KEY, 8), key), match);
    match = asm_choose(b, ZX01_BOOL, match, asm_compare(w, 6, count, limit), match);
    asm_thread_store(b, row, ASM_STATUS,
                     asm_choose(b, ZX01_I32, match, asm_ir_const(b, ASM_READY), status),
                     0);
    count = asm_choose(b, ZX01_I64, match, asm_binary(w, ZX01_ADD, count, one), count);
  }
  return count;
}

static inline uint32_t asm_thread_futex(const AsmWord *w, AsmOutput *out,
                                        const AsmThreads *t, uint32_t stack,
                                        const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t done = b->next + asm_service_plan(202).blocks - 1;
  uint32_t zero = asm_literal(w, 0), pos = state[7], flags = state[6];
  uint32_t op = asm_binary(w, ZX01_BAND, flags, asm_literal(w, ~128ULL));
  asm_file_check(b, asm_compare(w, 7, op, asm_literal(w, 1)), done,
                 asm_literal(w, 0ULL - 38));
  asm_file_check(
      b, asm_compare(w, 0, asm_binary(w, ZX01_BAND, pos, asm_literal(w, 3)), zero),
      done, asm_literal(w, 0ULL - 22));
  uint32_t ptr = asm_io_record(w, &out->data, stack, pos, 4, 0);
  asm_file_check(b, asm_compare(&u, 1, ptr, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  /* The low bit of an aligned address distinguishes private waiters. */
  uint32_t key =
      asm_binary(w, ZX01_BOR, pos, asm_binary(w, ZX01_LSHR, flags, asm_literal(w, 7)));
  uint32_t at = b->next;
  ir_transfer(b, asm_compare(w, 0, op, zero), (IrEdge){at + 1, 0, NULL},
              (IrEdge){at, 0, NULL});
  ir_position(b, at);
  uint32_t limit = asm_slice(w, state[2], 0, 32);
  uint32_t count = asm_thread_wake(w, t, key, limit);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &count}, (IrEdge){0});
  ir_position(b, at + 1);
  asm_file_check(b,
                 asm_compare(&u, 0, asm_field(b, ptr, 0, 4), asm_truncate(b, state[2])),
                 done, asm_literal(w, 0ULL - 11));
  asm_file_check(b, asm_compare(w, 0, state[10], zero), done,
                 asm_literal(w, 0ULL - 95));
  asm_thread_store(b, t->current, ASM_WAIT_KEY, key, 1);
  asm_thread_store(b, t->current, ASM_STATUS, asm_ir_const(b, ASM_WAITING), 0);
  asm_thread_store(b, t->pool, ASM_BUDGET, asm_ir_const(b, 0), 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}

static inline void asm_thread_exit(const AsmWord *w, AsmOutput *out,
                                   const AsmThreads *t, uint32_t stack, uint32_t status,
                                   uint32_t tick) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t key = asm_field(b, t->current, ASM_CLEAR_TID, 8), nil = asm_ir_const(b, 0);
  uint32_t at = asm_io_record(w, &out->data, stack, key, 4, 1);
  uint32_t valid = asm_compare(&u, 1, at, asm_ir_const(b, UINT32_MAX));
  uint32_t ptr = asm_choose(b, ZX01_I32, valid, at, t->current);
  asm_thread_store(b, ptr, 0, nil, 0);
  asm_flush_store(b, &out->data, ptr);
  asm_thread_wake(w, t, key,
                  asm_choose(b, ZX01_I64, valid, asm_literal(w, 1), asm_literal(w, 0)));
  asm_thread_store(b, t->current, ASM_STATUS, nil, 0);
  asm_thread_store(b, t->pool, ASM_EXIT_CODE, asm_truncate(b, status), 0);
  asm_thread_store(b, t->pool, ASM_BUDGET, nil, 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){tick, 1, &nil}, (IrEdge){0});
}
#endif
