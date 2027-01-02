#ifndef ZIRAN_ASM_ENTROPY_H
#define ZIRAN_ASM_ENTROPY_H

/* Match the C99 entropy interface. A provider random ID contains 16 bytes
 * encoded as lowercase hexadecimal. Decode only the requested final tail. */
static inline uint32_t asm_hex_digit(const AsmWord *u, uint32_t at) {
  IrBuilder *b = u->builder;
  uint32_t c = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1);
  uint32_t bias = asm_choose(b, ZX01_I32, asm_compare(u, 7, c, asm_literal(u, '9')),
                             asm_literal(u, '0'), asm_literal(u, 'a' - 10));
  return asm_binary(u, ZX01_SUB, c, bias);
}

static inline uint32_t asm_entropy(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                   const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t done = b->next + asm_service_plan(318).blocks - 1;
  uint32_t flags = asm_truncate(b, state[2]), zero = asm_literal(w, 0);
  uint32_t kind = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 6));
  uint32_t valid = asm_choose(
      b, ZX01_BOOL, asm_compare(&u, 7, flags, asm_ir_const(b, 7)),
      asm_compare(&u, 1, kind, asm_ir_const(b, 6)), ir_constant(b, ZX01_BOOL, 0));
  asm_file_check(b, valid, done, asm_literal(w, 0ULL - 22));
  uint32_t limit = asm_literal(w, 0x7ffff000);
  uint32_t count =
      asm_choose(b, ZX01_I64, asm_compare(w, 6, state[6], limit), state[6], limit);
  asm_file_check(b, asm_compare(w, 1, count, zero), done, zero);
  uint32_t dest = asm_io_address(w, &out->data, stack, state[7], count, 1);
  asm_file_check(b, asm_compare(&u, 1, dest, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t fn = asm_builtin(b, ZX_BUILTIN_RANDOM_ID), outer = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){outer, 1, &zero}, (IrEdge){0});
  uint32_t offset = ir_position(b, outer);
  uint32_t id = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_CALL, fn}, 2);
  uint32_t text = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_UTF8, &id, 1);
  uint32_t failure = asm_choose(b, ZX01_I64, asm_compare(w, 1, offset, zero), offset,
                                asm_literal(w, 0ULL - 12));
  asm_file_check(b, asm_compare(&u, 1, text, asm_ir_const(b, 0)), done, failure);
  uint32_t bytes = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_LENGTH, &text, 1);
  ir_transfer(b, asm_compare(&u, 0, bytes, asm_ir_const(b, 32)),
              (IrEdge){outer + 3, 0, NULL}, (IrEdge){outer + 2, 0, NULL});
  ir_position(b, outer + 2);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &text, 1);
  uint32_t error = asm_choose(b, ZX01_I64, asm_compare(w, 1, offset, zero), offset,
                              asm_literal(w, 0ULL - 5));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &error}, (IrEdge){0});
  ir_position(b, outer + 3);
  uint32_t bound = asm_binary(w, ZX01_ADD, offset, asm_literal(w, 16));
  uint32_t end = asm_choose(b, ZX01_I64, asm_compare(w, 6, bound, count), bound, count);
  ir_transfer(b, UINT32_MAX, (IrEdge){outer + 4, 1, &offset}, (IrEdge){0});
  uint32_t i = ir_position(b, outer + 4);
  uint32_t index = asm_truncate(b, asm_binary(w, ZX01_SUB, i, offset));
  uint32_t at = asm_binary(&u, ZX01_ADD, text, asm_binary(&u, ZX01_ADD, index, index));
  uint32_t high = asm_binary(&u, ZX01_SHL, asm_hex_digit(&u, at), asm_ir_const(b, 4));
  uint32_t byte =
      asm_binary(&u, ZX01_BOR, high, asm_hex_digit(&u, asm_fd_field(b, at, 1)));
  uint32_t addr = asm_binary(&u, ZX01_ADD, dest, asm_truncate(b, i));
  ir_memory(b, ZX01_STORE, ZX_STORE_I8, (uint32_t[]){addr, byte}, 2);
  uint32_t next = asm_binary(w, ZX01_ADD, i, asm_literal(w, 1));
  ir_transfer(b, asm_compare(w, 6, next, end), (IrEdge){outer + 4, 1, &next},
              (IrEdge){outer + 5, 0, NULL});
  ir_position(b, outer + 5);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &text, 1);
  ir_transfer(b, asm_compare(w, 6, end, count), (IrEdge){outer, 1, &end},
              (IrEdge){done, 1, &count});
  return ir_position(b, done);
}
#endif
