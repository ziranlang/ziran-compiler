#ifndef ZIRAN_ASM_PROCESS_H
#define ZIRAN_ASM_PROCESS_H
#include "../../zx/builtin_ids.h"

/* Reuse the same stream, process and identity interfaces as the portable
 * C99 adapter. The guest ABI stays entirely in the compiler. */
static inline unsigned asm_number(const ZiranAsmStep64 *s) {
  return s->operand >> 32;
}

static inline int asm_terminates(const ZiranAsmStep64 *s) {
  return s->op == ZIRAN_ASM_ABORT || (s->op == ZIRAN_ASM_SYSCALL && s->condition &&
                                      (asm_number(s) == 60 || asm_number(s) == 231));
}

static inline int asm_console(const ZiranAsmStep64 *s) {
  return s->op == ZIRAN_ASM_SYSCALL && s->condition && asm_number(s) <= 1 &&
         s->reg <= 2;
}

/* Service routines are emitted inline in either graph. Keep their input
 * register masks and block layouts together, including path scan loops. */
typedef struct {
  unsigned blocks, inputs, scan, second;
} AsmServicePlan;

static inline AsmServicePlan asm_service_plan(unsigned nr) {
  uint32_t a = asm_bit(7), ab = a | asm_bit(6), abc = ab | asm_bit(2),
           abcd = abc | asm_bit(10);
  switch (nr) {
  case 0:
    return (AsmServicePlan){30, abc, 16, 27};
  case 1:
    return (AsmServicePlan){32, abc, 13, 26};
  case 10:
    return (AsmServicePlan){0, abc, 0, 0};
  case 9:
    return (AsmServicePlan){
        17, asm_bit(6) | asm_bit(2) | asm_bit(10) | asm_bit(8) | asm_bit(9), 7, 12};
  case 7:
    return (AsmServicePlan){12, abc, 3, 9};
  case 8:
    return (AsmServicePlan){11, abc, 0, 0};
  case 217:
    return (AsmServicePlan){10, abc, 7, 0};
  case 16:
    return (AsmServicePlan){23, abc, 11, 0};
  case 17:
    return (AsmServicePlan){12, abcd, 9, 0};
  case 18:
    return (AsmServicePlan){12, abcd, 6, 0};
  case 3:
  case 74:
    return (AsmServicePlan){5, a, 0, 0};
  case 4:
    return (AsmServicePlan){10, ab, 1, 0};
  case 5:
  case 77:
    return (AsmServicePlan){6, ab, 0, 0};
  case 41:
    return (AsmServicePlan){10, abc, 4, 0};
  case 42:
    return (AsmServicePlan){17, abc, 0, 0};
  case 43:
    return (AsmServicePlan){16, abc, 8, 0};
  case 48:
  case 50:
    return (AsmServicePlan){6, ab, 0, 0};
  case 49:
    return (AsmServicePlan){9, abc, 0, 0};
  case 51:
    return (AsmServicePlan){13, abc, 0, 0};
  case 44:
    return (AsmServicePlan){18, abcd | asm_bit(8) | asm_bit(9), 12, 0};
  case 45:
    return (AsmServicePlan){13, abcd | asm_bit(8) | asm_bit(9), 10, 0};
  case 46:
    return (AsmServicePlan){29, abc, 20, 23};
  case 47:
    return (AsmServicePlan){27, abc, 21, 24};
  case 53:
    return (AsmServicePlan){14, abcd, 5, 8};
  case 54:
    return (AsmServicePlan){9, abcd | asm_bit(8), 0, 0};
  case 56:
    return (AsmServicePlan){6, abcd, 0, 0};
  case 202:
    return (AsmServicePlan){8, abcd, 0, 0};
  case 57:
    return (AsmServicePlan){7, 0, 0, 0};
  case 61:
    return (AsmServicePlan){12, abcd, 0, 0};
  case 62:
    return (AsmServicePlan){5, ab, 0, 0};
  case 444:
    return (AsmServicePlan){10, abc, 1, 0};
  case 445:
    return (AsmServicePlan){10, abcd, 0, 0};
  case 446:
    return (AsmServicePlan){6, ab, 0, 0};
  case 319:
    return (AsmServicePlan){13, ab, 2, 7};
  case 72:
    return (AsmServicePlan){12, abc, 0, 0};
  case 157:
    return (AsmServicePlan){4, abcd | asm_bit(8), 0, 0};
  case 272:
    return (AsmServicePlan){4, a, 0, 0};
  case 317:
    return (AsmServicePlan){10, abc, 5, 0};
  case 318:
    return (AsmServicePlan){10, abc, 4, 8};
  case 257:
    return (AsmServicePlan){15, abcd, 2, 9};
  case 258:
    return (AsmServicePlan){10, abc, 2, 0};
  case 263:
    return (AsmServicePlan){11, abc, 2, 0};
  case 264:
    return (AsmServicePlan){17, abcd, 2, 9};
  default:
    return (AsmServicePlan){0};
  }
}

static inline unsigned asm_process_blocks(const ZiranAsmStep64 *s, IrSignature *sig,
                                          uint32_t at, const uint32_t *wide) {
  if (s->op != ZIRAN_ASM_SYSCALL || asm_terminates(s)) {
    return 0;
  }
  AsmServicePlan plan = asm_service_plan(asm_number(s));
  if (plan.blocks && !asm_console(s)) {
    if (sig) {
      if (asm_number(s) == 9) {
        sig[at + 15] = (IrSignature){wide, 1};
      }
      if (asm_number(s) <= 1) {
        sig[at + 1] = sig[at + 3] = sig[at + 4] = (IrSignature){wide, 1};
        if (asm_number(s) == 1) {
          sig[at + 19] = (IrSignature){wide, 1};
        }
      }
      unsigned parameters = asm_number(s) == 7 ? 2 : 1;
      if (plan.scan) {
        sig[at + plan.scan - 1] = (IrSignature){wide, parameters};
      }
      if (plan.second) {
        sig[at + plan.second - 1] = (IrSignature){wide, parameters};
      }
      sig[at + plan.blocks - 1] = (IrSignature){wide, 1};
    }
    return plan.blocks;
  }
  if (asm_number(s) == 35) {
    if (sig) {
      sig[at + 4] = (IrSignature){wide, 1};
    }
    return 5;
  }
  if (asm_number(s) == 228) {
    if (sig) {
      sig[at + 2] = (IrSignature){wide, 1};
    }
    return 3;
  }
  if (asm_number(s) == 39) {
    if (sig) {
      sig[at + 1] = (IrSignature){wide, 1};
    }
    return 2;
  }
  if (asm_console(s) && (!!s->reg == asm_number(s))) {
    if (sig) {
      sig[at] = sig[at + 2] = sig[at + 3] = (IrSignature){wide, 1};
    }
    return 4;
  }
  return 0;
}

static inline uint32_t asm_invoke2(IrBuilder *b, uint32_t fn, uint32_t x, uint32_t y) {
  return ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_CALL, fn, x, y}, 4);
}

static inline uint32_t asm_builtin(IrBuilder *b, unsigned id) {
  return ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_BUILTIN, id}, 2);
}

static inline void asm_terminate(const AsmWord *w, const ZiranAsmStep64 *s,
                                 const uint32_t *state, uint32_t stack) {
  IrBuilder *b = w->builder;
  int fault = s->op == ZIRAN_ASM_ABORT;
  uint32_t status =
      fault ? asm_ir_const(b, 1) : asm_truncate(b, asm_slice(w, state[7], 7, 8));
  if (stack != UINT32_MAX) {
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
  }
  uint32_t fn = asm_builtin(b, ZX_BUILTIN_C_TERMINATE);
  asm_invoke2(b, fn, asm_box_unsigned(b, status),
              asm_box_unsigned(b, asm_ir_const(b, fault ? 2 : 1)));
  /* A terminating provider cannot return to the guest. */
  uint32_t bad = ir_append(b, ZX01_UNDEFINED, ZX01_DYN, NULL, 0);
  ir_append(b, ZX01_THROW, ZX01_VOID, &bad, 1);
}

static inline uint32_t asm_pid(const AsmWord *w, uint32_t identity) {
  IrBuilder *b = w->builder;
  uint32_t fn = ir_host_bind(b, 0, identity);
  uint32_t callable = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t zero = asm_box_unsigned(b, asm_ir_const(b, 0));
  uint32_t result = asm_invoke2(b, callable, zero, zero);
  uint32_t status = asm_cpu_field(b, result, 0);
  uint32_t code = ir_append(b, ZX01_UNBOX, ZX01_F64, &status, 1);
  uint32_t ok = ir_append(b, ZX01_COMPARE, ZX01_BOOL,
                          (uint32_t[]){0, code, ir_constant(b, ZX01_F64, 0)}, 3);
  uint32_t first = b->next, failed = asm_literal(w, UINT64_MAX);
  ir_transfer(b, ok, (IrEdge){first, 0, NULL}, (IrEdge){first + 1, 1, &failed});
  ir_position(b, first);
  uint32_t field = asm_cpu_field(b, result, 1);
  uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &field, 1);
  uint32_t pid = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, number}, 2);
  ir_transfer(b, UINT32_MAX, (IrEdge){first + 1, 1, &pid}, (IrEdge){0});
  return ir_position(b, first + 1);
}

static inline uint32_t asm_choose(IrBuilder *b, uint32_t type, uint32_t yes, uint32_t a,
                                  uint32_t c) {
  return ir_append(b, ZX01_SELECT, type, (uint32_t[]){yes, a, c}, 3);
}

/* Validate the complete span against one guest region before touching the
 * stream. Check offset and remaining length separately to avoid wrapping. */
static inline uint32_t asm_io_region(const AsmWord *w, const AsmMemory *m,
                                     uint32_t stack, uint32_t pos, uint32_t count,
                                     int read) {
  IrBuilder *b = w->builder;
  uint32_t invalid = asm_ir_const(b, UINT32_MAX), addr = invalid;
  for (size_t j = 0; j <= (m->slots ? 0 : m->count); j++) {
    const ZiranAsmSection *s = j ? m->sections + j - 1 : NULL;
    if (s && read && !s->writable) {
      continue;
    }
    uint32_t base =
        s ? m->bases[j - 1] : ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, 1));
    uint32_t length = asm_literal(w, s ? s->size : ASM_STACK_BYTES - 1);
    uint32_t delta = asm_binary(w, ZX01_SUB, pos, asm_literal(w, s ? s->base : 1));
    uint32_t inside = asm_compare(w, 7, delta, length);
    uint32_t fits = asm_compare(w, 7, count, asm_binary(w, ZX01_SUB, length, delta));
    uint32_t at = ir_arithmetic(b, ZX01_ADD, base, asm_truncate(b, delta));
    addr =
        asm_choose(b, ZX01_I32, inside, asm_choose(b, ZX01_I32, fits, at, addr), addr);
  }
  return m->slots ? asm_region_lookup(w, m, addr, pos, count, read, NULL) : addr;
}

/* Fixed ABI records fit in the shared split slot. Variable transfers may
 * cross arbitrary pages, so validate once and translate bytes as consumed. */
static inline uint32_t asm_io_record(const AsmWord *w, const AsmMemory *m,
                                     uint32_t stack, uint32_t pos, unsigned bytes,
                                     int store) {
  if (!bytes || bytes > 4096) {
    zx_error("invalid assembly I/O record size");
  }
  uint32_t addr = asm_io_region(w, m, stack, pos, asm_literal(w, bytes), store);
  if (!m->maps) {
    return addr;
  }
  return asm_mapped_address(w->builder, m, addr, pos, asm_ir_const(w->builder, bytes),
                            store);
}

static inline uint32_t asm_io_address(const AsmWord *w, const AsmMemory *m,
                                      uint32_t stack, uint32_t pos, uint32_t count,
                                      int store) {
  uint32_t addr = asm_io_region(w, m, stack, pos, count, store);
  if (!m->maps) {
    return addr;
  }
  IrBuilder *b = w->builder;
  return ir_append(b, ZX01_CALL, ZX01_I32,
                   (uint32_t[]){m->span, m->directory, addr, pos, count,
                                asm_ir_const(b, store ? 2 : 1)},
                   6);
}

static inline uint32_t asm_io_byte(const AsmWord *w, const AsmMemory *m, uint32_t addr,
                                   uint32_t pos, uint32_t i, int store) {
  IrBuilder *b = w->builder;
  uint32_t at = ir_arithmetic(b, ZX01_ADD, addr, asm_truncate(b, i));
  if (!m->maps) {
    return at;
  }
  uint32_t guest = asm_binary(w, ZX01_ADD, pos, i);
  AsmWord u = {b, ZX01_I32, 32};
  at = asm_choose(b, ZX01_I32, asm_compare(&u, 0, addr, asm_ir_const(b, 0)),
                  asm_ir_const(b, UINT32_MAX), at);
  return asm_mapped_address(b, m, at, guest, asm_ir_const(b, 1), store);
}

static inline uint32_t asm_numeric_field(IrBuilder *b, uint32_t result,
                                         unsigned index) {
  uint32_t field = asm_cpu_field(b, result, index);
  uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &field, 1);
  return ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, number}, 2);
}

/* time.clock returns errno, whole seconds and nanoseconds separately.
 * Validate the entire timespec and the low clockid_t word before calling. */
static inline uint32_t asm_clock_read(const AsmWord *w, const AsmMemory *m,
                                      uint32_t stack, uint32_t clock,
                                      const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord small = {b, ZX01_I32, 32};
  uint32_t id = asm_truncate(b, state[7]);
  uint32_t addr = asm_io_record(w, m, stack, state[6], 16, 1);
  uint32_t valid = asm_compare(&small, 1, addr, asm_ir_const(b, UINT32_MAX));
  uint32_t zero = asm_literal(w, 0);
  uint32_t error = asm_choose(b, ZX01_I64, valid, zero, asm_literal(w, 0ULL - 14));
  error = asm_choose(b, ZX01_I64, asm_compare(&small, 8, id, asm_ir_const(b, 1)),
                     asm_literal(w, 0ULL - 22), error);
  uint32_t call = b->next, done = call + 2;
  ir_transfer(b, asm_compare(w, 0, error, zero), (IrEdge){call, 0, NULL},
              (IrEdge){done, 1, &error});
  ir_position(b, call);
  uint32_t fn = ir_host_bind(b, 0, clock);
  uint32_t callable = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t result = asm_invoke2(b, callable, asm_box_unsigned(b, asm_ir_const(b, 0)),
                                asm_box_unsigned(b, id));
  uint32_t failure = asm_binary(w, ZX01_SUB, zero, asm_numeric_field(b, result, 0));
  ir_transfer(b, asm_compare(w, 0, failure, zero), (IrEdge){call + 1, 0, NULL},
              (IrEdge){done, 1, &failure});
  ir_position(b, call + 1);
  uint32_t seconds = asm_numeric_field(b, result, 1),
           nanos = asm_numeric_field(b, result, 2);
  uint32_t second = ir_arithmetic(b, ZX01_ADD, addr, asm_ir_const(b, 8));
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){addr, seconds}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){second, nanos}, 2);
  asm_flush_store(b, m, addr);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_stream(IrBuilder *b, uint32_t fn, uint32_t channel,
                                  uint32_t byte) {
  uint32_t value = asm_invoke2(b, fn, channel, byte);
  uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &value, 1);
  return ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, number}, 2);
}

static inline uint32_t asm_console_io(const AsmWord *w, const AsmMemory *m,
                                      uint32_t stack, const ZiranAsmStep64 *s,
                                      const uint32_t *state) {
  IrBuilder *b = w->builder;
  int read = asm_number(s) == 0;
  if (s->reg <= 2 && !!s->reg != asm_number(s)) {
    return asm_literal(w, 0ULL - 9);
  }
  uint32_t pos = state[6], count = state[2], zero = asm_literal(w, 0),
           one = asm_literal(w, 1);
  uint32_t addr = asm_io_address(w, m, stack, pos, count, read);
  AsmWord small = {b, ZX01_I32, 32};
  uint32_t fault = asm_literal(w, 0ULL - 14);
  uint32_t valid = asm_compare(&small, 1, addr, asm_ir_const(b, UINT32_MAX));
  uint32_t check = asm_choose(b, ZX01_I64, valid, one, fault);
  check = asm_choose(b, ZX01_I64, asm_compare(w, 8, count, asm_literal(w, 65536)),
                     asm_literal(w, 0ULL - 22), check);
  uint32_t empty = asm_choose(
      b, ZX01_I64, asm_compare(w, 8, pos, asm_literal(w, UINT32_MAX)), fault, zero);
  check = asm_choose(b, ZX01_I64, asm_compare(w, 0, count, zero), empty, check);
  uint32_t fn = asm_builtin(b, ZX_BUILTIN_C_STREAM),
           channel = asm_box_unsigned(b, s->reg <= 2 ? asm_ir_const(b, s->reg)
                                                     : asm_truncate(b, state[7]));
  uint32_t loop = b->next, finish = loop + 2, done = loop + 3;
  ir_transfer(b, asm_compare(w, 0, check, one), (IrEdge){loop, 1, &zero},
              (IrEdge){done, 1, &check});
  uint32_t i = ir_position(b, loop);
  uint32_t at = asm_io_byte(w, m, addr, pos, i, read);
  uint32_t byte =
      read ? asm_ir_const(b, 0) : ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1);
  uint32_t result = asm_stream(b, fn, channel, asm_box_unsigned(b, byte));
  ir_transfer(b, asm_compare(w, 2, result, zero), (IrEdge){finish, 1, &i},
              (IrEdge){loop + 1, 0, NULL});
  ir_position(b, loop + 1);
  if (read) {
    ir_memory(b, ZX01_STORE, ZX_STORE_I8, (uint32_t[]){at, asm_truncate(b, result)}, 2);
  }
  uint32_t next = asm_binary(w, ZX01_ADD, i, one);
  ir_transfer(b, asm_compare(w, 0, next, count), (IrEdge){finish, 1, &next},
              (IrEdge){loop, 1, &next});
  uint32_t used = ir_position(b, finish);
  if (!read) {
    uint32_t minus = ir_constant(b, ZX01_F64, UINT64_C(0xbff0000000000000));
    uint32_t flushed =
        asm_stream(b, fn, channel, ir_append(b, ZX01_BOX, ZX01_DYN, &minus, 1));
    uint32_t error = asm_literal(w, 0ULL - 5);
    used = asm_choose(
        b, ZX01_I64, asm_compare(w, 0, flushed, zero),
        asm_choose(b, ZX01_I64, asm_compare(w, 0, used, zero), error, used), error);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &used}, (IrEdge){0});
  return ir_position(b, done);
}

/* Only materialize RFLAGS when the guest observes the syscall's R11. */
static inline uint32_t asm_saved_flags(const AsmWord *w, const uint32_t *state) {
  static const unsigned slots[] = {18, 26, 20, 24, ASM_DIRECTION_SLOT, 16};
  static const unsigned shifts[] = {0, 2, 6, 7, 10, 11};
  uint32_t bits = asm_literal(w, 514), zero = asm_literal(w, 0);
  for (unsigned i = 0; i < 6; i++) {
    uint32_t bit = asm_choose(w->builder, ZX01_I64, state[slots[i]],
                              asm_literal(w, 1u << shifts[i]), zero);
    bits = asm_binary(w, ZX01_BOR, bits, bit);
  }
  return bits;
}
#endif
