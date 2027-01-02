#ifndef ZIRAN_ASM_POLL_H
#define ZIRAN_ASM_POLL_H

/* Each provider row is (private handle + 1, events), both u16. A zero
 * handle is ignored. Preserve local readiness separately until a complete
 * response arrives so a failed poll never changes the guest array. */
static inline uint32_t asm_poll(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(7).blocks - 1;
  uint32_t pos = state[7], count = state[6], zero = asm_literal(w, 0),
           one = asm_literal(w, 1);
  uint32_t nil = asm_ir_const(b, 0), bad = asm_ir_const(b, UINT32_MAX);
  asm_file_check(b, asm_compare(w, 7, count, asm_literal(w, ASM_FD_COUNT)), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t bytes = asm_binary(w, ZX01_SHL, count, asm_literal(w, 3));
  uint32_t guest = asm_io_region(w, &out->data, stack, pos, bytes, 1);
  if (out->data.maps) {
    guest = ir_append(b, ZX01_CALL, ZX01_I32,
                      (uint32_t[]){out->data.access, out->data.directory, guest, pos,
                                   asm_truncate(b, bytes), asm_ir_const(b, 3)},
                      6);
  }
  uint32_t empty = asm_compare(w, 0, count, zero);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, empty, empty, asm_compare(&u, 1, guest, bad)),
                 done, asm_literal(w, 0ULL - 14));
  uint32_t buf = asm_fd_field(b, out->files, out->file_bytes - ASM_POLL_BYTES);
  uint32_t local = asm_fd_field(b, buf, 4 * ASM_FD_COUNT);
  uint32_t loop = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 2, (uint32_t[]){zero, state[2]}},
              (IrEdge){0});
  uint32_t i = ir_position(b, loop), timeout = i + 1;
  ir_transfer(b, asm_compare(w, 6, i, count), (IrEdge){loop + 1, 0, NULL},
              (IrEdge){loop + 2, 0, NULL});
  ir_position(b, loop + 1);
  uint32_t off = asm_truncate(b, i), twice = asm_binary(&u, ZX01_ADD, off, off);
  uint32_t four = asm_binary(&u, ZX01_ADD, twice, twice),
           eight = asm_binary(&u, ZX01_ADD, four, four);
  uint32_t row = asm_binary(&u, ZX01_ADD, guest, eight),
           fd = asm_region_word(b, row, 0);
  uint32_t field = asm_fd_field(b, row, 4),
           events = ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &field, 1);
  uint32_t index = asm_binary(&u, ZX01_SUB, fd, asm_ir_const(b, 3));
  uint32_t in_range = asm_compare(&u, 6, index, asm_ir_const(b, ASM_FD_COUNT));
  uint32_t slot =
      asm_fd_address(b, out->files, asm_choose(b, ZX01_I32, in_range, index, nil));
  uint32_t kind = asm_choose(b, ZX01_I32, in_range, asm_region_word(b, slot, 0), nil);
  uint32_t stream = asm_compare(&u, 9, kind, asm_ir_const(b, ASM_UNIX));
  uint32_t file = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_FILE));
  uint32_t mask = asm_binary(&u, ZX01_BAND, events, asm_ir_const(b, 0x145));
  uint32_t ready = asm_choose(b, ZX01_I32, file, mask, asm_ir_const(b, 32));
  ready = asm_choose(b, ZX01_I32, stream, nil, ready);
  ready = asm_choose(b, ZX01_I32, asm_compare(&u, 2, fd, nil), nil, ready);
  uint32_t id = asm_fd_field(b, asm_region_word(b, slot, ASM_FD_HANDLE), 1);
  uint32_t packed = asm_binary(&u, ZX01_BOR, asm_choose(b, ZX01_I32, stream, id, nil),
                               asm_binary(&u, ZX01_SHL, events, asm_ir_const(b, 16)));
  ir_memory(b, ZX01_STORE, ZX_STORE_I32,
            (uint32_t[]){asm_binary(&u, ZX01_ADD, buf, four), packed}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I16,
            (uint32_t[]){asm_binary(&u, ZX01_ADD, local, twice), ready}, 2);
  uint32_t wait =
      asm_choose(b, ZX01_I64, asm_compare(&u, 1, ready, nil), zero, timeout);
  ir_transfer(b, UINT32_MAX,
              (IrEdge){loop, 2, (uint32_t[]){asm_binary(w, ZX01_ADD, i, one), wait}},
              (IrEdge){0});
  ir_position(b, loop + 2);
  uint32_t size = asm_binary(w, ZX01_ADD, count, count);
  uint32_t length = asm_truncate(b, asm_binary(w, ZX01_ADD, size, size));
  uint32_t signed_timeout = ir_append(b, ZX01_CONVERT, ZX01_F64,
                                      (uint32_t[]){3, asm_truncate(b, timeout)}, 2);
  uint32_t args[] = {
      ZX_OP_OBJECT,
      asm_start_name(names, "file"),
      asm_start_text(b, names, "stream:poll"),
      asm_start_name(names, "data"),
      ir_memory(b, ZX01_MEMORY, ZX_MEMORY_BYTES, (uint32_t[]){buf, length}, 2),
      asm_start_name(names, "timeout"),
      ir_append(b, ZX01_BOX, ZX01_DYN, &signed_timeout, 1)};
  uint32_t reply = asm_file_request(out, b, args, 7, done);
  uint32_t len = asm_file_integer(
      b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
  asm_file_check(b, asm_compare(w, 0, len, size), done, asm_literal(w, 0ULL - 5));
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_DATA, (uint32_t[]){buf, reply}, 2);
  loop = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 2, (uint32_t[]){zero, zero}}, (IrEdge){0});
  uint32_t j = ir_position(b, loop), total = j + 1;
  ir_transfer(b, asm_compare(w, 6, j, count), (IrEdge){loop + 1, 0, NULL},
              (IrEdge){loop + 2, 0, NULL});
  ir_position(b, loop + 1);
  uint32_t offset = asm_truncate(b, asm_binary(w, ZX01_ADD, j, j));
  uint32_t host = asm_binary(&u, ZX01_ADD, buf, offset),
           here = asm_binary(&u, ZX01_ADD, local, offset);
  uint32_t result =
      asm_binary(&u, ZX01_BOR, ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &host, 1),
                 ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &here, 1));
  uint32_t dest = asm_binary(&u, ZX01_ADD, asm_fd_field(b, guest, 6),
                             asm_binary(&u, ZX01_SHL, offset, asm_ir_const(b, 2)));
  ir_memory(b, ZX01_STORE, ZX_STORE_I16, (uint32_t[]){dest, result}, 2);
  uint32_t inc = asm_choose(b, ZX01_I64, asm_compare(&u, 1, result, nil), one, zero);
  ir_transfer(b, UINT32_MAX,
              (IrEdge){loop, 2,
                       (uint32_t[]){asm_binary(w, ZX01_ADD, j, one),
                                    asm_binary(w, ZX01_ADD, total, inc)}},
              (IrEdge){0});
  ir_position(b, loop + 2);
  asm_flush_store(b, &out->data, guest);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &total}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
