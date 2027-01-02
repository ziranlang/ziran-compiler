#ifndef ZIRAN_ASM_FILE_MAP_H
#define ZIRAN_ASM_FILE_MAP_H

/* Materialize a private snapshot while the descriptor is open. The guest
 * cannot see the reservation until every read and final protection succeed.
 * A short final page retains the anonymous reservation's zero fill. */
static inline uint32_t asm_file_map(const AsmWord *w, AsmOutput *out,
                                    const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmMemory *m = &out->data;
  AsmStrings names = out->strings;
  uint32_t first = b->next, done = first + asm_service_plan(9).blocks - 1,
           fail = done - 1, finish = fail - 1;
  uint32_t n = state[6], prot = state[2], flags = state[10], off = state[9],
           zero = asm_literal(w, 0);
  ir_transfer(b, asm_compare(w, 0, flags, asm_literal(w, 2)),
              (IrEdge){first + 1, 0, NULL}, (IrEdge){first, 0, NULL});
  ir_position(b, first);
  uint32_t anon =
      ir_append(b, ZX01_CALL, ZX01_I64,
                (uint32_t[]){m->reserve, m->directory, n, prot, flags, off}, 6);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &anon}, (IrEdge){0});
  ir_position(b, first + 1);
  uint32_t slot = asm_file_slot(w, out, state[8], done);
  uint32_t mask = asm_literal(w, 4095), invalid = asm_literal(w, 0ULL - 22);
  uint32_t access = asm_binary(&u, ZX01_BAND, asm_region_word(b, slot, ASM_FD_FLAGS),
                               asm_ir_const(b, 3));
  uint32_t error =
      asm_choose(b, ZX01_I64, asm_compare(&u, 0, access, asm_ir_const(b, 1)),
                 asm_literal(w, 0ULL - 13), zero);
  error = asm_choose(b, ZX01_I64,
                     asm_compare(w, 1, asm_binary(w, ZX01_BAND, off, mask), zero),
                     invalid, error);
  error = asm_choose(b, ZX01_I64, asm_compare(w, 8, prot, asm_literal(w, 3)), invalid,
                     error);
  error = asm_choose(
      b, ZX01_I64, asm_compare(w, 8, off, asm_literal(w, (1ULL << 53) - (1ULL << 32))),
      asm_literal(w, 0ULL - 75), error);
  asm_file_check(b, asm_compare(w, 0, error, zero), done, error);
  uint32_t base = ir_append(b, ZX01_CALL, ZX01_I64,
                            (uint32_t[]){m->reserve, m->directory, n, asm_literal(w, 3),
                                         asm_literal(w, 34), zero},
                            6);
  asm_file_check(b, asm_compare(w, 5, base, zero), done, base);
  uint32_t rounded = asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_ADD, n, mask),
                                asm_literal(w, ~4095ULL));
  uint32_t fd = asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE));
  uint32_t loop = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 1, &zero}, (IrEdge){0});
  uint32_t i = ir_position(b, loop), left = asm_binary(w, ZX01_SUB, rounded, i),
           limit = asm_literal(w, 65536);
  uint32_t chunk = asm_choose(b, ZX01_I64, asm_compare(w, 6, left, limit), left, limit);
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:readBytes"),
                     asm_start_name(names, "fd"),
                     fd,
                     asm_start_name(names, "length"),
                     asm_box_unsigned(b, chunk),
                     asm_start_name(names, "position"),
                     asm_box_unsigned(b, asm_binary(w, ZX01_ADD, off, i))};
  uint32_t reply = asm_file_request(out, b, args, 9, fail);
  uint32_t len = asm_file_integer(
      b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
  asm_file_check(b, asm_compare(w, 7, len, chunk), fail, asm_literal(w, 0ULL - 5));
  asm_stream_bytes(w, m, asm_binary(w, ZX01_ADD, base, i), asm_ir_const(b, 0), len,
                   reply, fail, 0);
  uint32_t next = asm_binary(w, ZX01_ADD, i, len);
  uint32_t more =
      asm_choose(b, ZX01_BOOL, asm_compare(w, 1, len, zero),
                 asm_compare(w, 6, next, rounded), ir_constant(b, ZX01_BOOL, 0));
  ir_transfer(b, more, (IrEdge){loop, 1, &next}, (IrEdge){finish, 0, NULL});
  ir_position(b, finish);
  uint32_t status = ir_append(b, ZX01_CALL, ZX01_I64,
                              (uint32_t[]){m->protect, m->directory, base, n, prot}, 5);
  ir_transfer(b, asm_compare(w, 0, status, zero), (IrEdge){done, 1, &base},
              (IrEdge){fail, 1, &status});
  uint32_t reason = ir_position(b, fail);
  ir_append(b, ZX01_CALL, ZX01_I64, (uint32_t[]){m->unmap, m->directory, base, n}, 4);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &reason}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
