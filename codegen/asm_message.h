#ifndef ZIRAN_ASM_MESSAGE_H
#define ZIRAN_ASM_MESSAGE_H

static inline uint32_t asm_message_word(IrBuilder *b, uint32_t at, unsigned off) {
  uint32_t field = asm_fd_field(b, at, off);
  return ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &field, 1);
}

/* Validate the single supported SCM_RIGHTS record. Resolve a guest memory
 * file through its private row. Only the provider can attach an OS fd. */
static inline uint32_t asm_message_attachment(const AsmWord *w, AsmOutput *out,
                                              uint32_t stack, uint32_t header,
                                              uint32_t control, uint32_t cap,
                                              uint32_t empty, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t invalid = asm_literal(w, 0ULL - 22), nil = asm_ir_const(b, 0);
  uint32_t size = asm_binary(w, ZX01_SUB, cap, asm_literal(w, 20));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, empty, empty,
                            asm_compare(w, 7, size, asm_literal(w, 4))),
                 done, invalid);
  /* An absent record can safely read the already checked header instead. */
  uint32_t at = asm_io_record(w, &out->data, stack,
                              asm_choose(b, ZX01_I64, empty, header, control), 20, 0);
  uint32_t diff =
      asm_binary(w, ZX01_XOR, asm_message_word(b, at, 0), asm_literal(w, 20));
  diff = asm_binary(w, ZX01_BOR, diff,
                    asm_binary(w, ZX01_XOR, asm_message_word(b, at, 8),
                               asm_literal(w, 0x100000001ULL)));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, empty, empty,
                            asm_compare(w, 0, diff, asm_literal(w, 0))),
                 done, invalid);
  uint32_t index =
      asm_binary(&u, ZX01_SUB, asm_region_word(b, at, 16), asm_ir_const(b, 3));
  uint32_t valid = asm_compare(&u, 6, index, asm_ir_const(b, ASM_FD_COUNT));
  uint32_t row =
      asm_fd_address(b, out->files, asm_choose(b, ZX01_I32, valid, index, nil));
  uint32_t file =
      asm_compare(&u, 0, asm_region_word(b, row, 0), asm_ir_const(b, ASM_FILE));
  uint32_t memory = asm_compare(&u, 1, asm_region_word(b, row, ASM_FD_MEMORY), nil);
  valid = asm_choose(b, ZX01_BOOL, valid, asm_choose(b, ZX01_BOOL, file, memory, file),
                     valid);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, empty, empty, valid), done,
                 asm_literal(w, 0ULL - 9));
  return asm_box_unsigned(b, asm_region_word(b, row, ASM_FD_HANDLE));
}

/* Snapshot the header and both iovecs before doing I/O. Staging a split
 * record reuses the same private slot, and a receive can alias its iovecs. */
static inline uint32_t asm_message(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                   const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  const AsmMemory *m = &out->data;
  AsmStrings names = out->strings;
  int sending = nr == 46;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done),
           kind = asm_region_word(b, slot, 0);
  uint32_t pair = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_PAIR));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, pair, pair,
                            asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UNIX))),
                 done, asm_literal(w, 0ULL - 88));
  uint32_t zero = asm_literal(w, 0), bad = asm_ir_const(b, UINT32_MAX),
           fault = asm_literal(w, 0ULL - 14), limit = asm_literal(w, 131072),
           large = asm_literal(w, 0ULL - 90);
  uint32_t flags = state[2],
           unsupported = asm_binary(w, ZX01_BAND, flags,
                                    asm_literal(w, ~(sending ? 16448ULL : 64ULL)));
  asm_file_check(b, asm_compare(w, 0, unsupported, zero), done,
                 asm_literal(w, 0ULL - 95));
  uint32_t header = state[6], at = asm_io_record(w, m, stack, header, 56, 0);
  asm_file_check(b, asm_compare(&u, 1, at, bad), done, fault);
  uint32_t name = asm_message_word(b, at, 0), namelen = asm_region_word(b, at, 8);
  uint32_t vec = asm_message_word(b, at, 16), count = asm_message_word(b, at, 24),
           control = asm_message_word(b, at, 32), cap = asm_message_word(b, at, 40);
  if (!sending) {
    uint32_t dest = asm_io_record(w, m, stack, header, 56, 1);
    asm_file_check(b, asm_compare(&u, 1, dest, bad), done, fault);
  }
  uint32_t unnamed = asm_compare(w, 0, name, zero);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, unnamed,
                            asm_compare(&u, 0, namelen, asm_ir_const(b, 0)), unnamed),
                 done, asm_literal(w, 0ULL - 22));
  asm_file_check(b, asm_compare(w, 7, count, asm_literal(w, 2)), done, large);
  uint32_t pos[2], addr[2], len[2], total = zero;
  for (unsigned i = 0; i < 2; ++i) {
    uint32_t present = asm_compare(w, 8, count, asm_literal(w, i));
    uint32_t record = asm_binary(w, ZX01_ADD, vec, asm_literal(w, 16 * i));
    uint32_t v = asm_io_record(w, m, stack,
                               asm_choose(b, ZX01_I64, present, record, header), 16, 0);
    uint32_t valid = asm_compare(&u, 1, v, bad);
    if (i) {
      uint32_t wraps = asm_compare(w, 6, record, vec);
      valid = asm_choose(
          b, ZX01_BOOL, present,
          asm_choose(b, ZX01_BOOL, wraps, ir_constant(b, ZX01_BOOL, 0), valid), valid);
    }
    asm_file_check(b, valid, done, fault);
    pos[i] = asm_message_word(b, v, 0);
    len[i] = asm_choose(b, ZX01_I64, present, asm_message_word(b, v, 8), zero);
    asm_file_check(b, asm_compare(w, 7, len[i], asm_binary(w, ZX01_SUB, limit, total)),
                   done, large);
    total = asm_binary(w, ZX01_ADD, total, len[i]);
    addr[i] = asm_io_address(w, m, stack, pos[i], len[i], !sending);
    uint32_t skip = asm_compare(w, 0, len[i], zero);
    asm_file_check(
        b, asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 1, addr[i], bad)), done,
        fault);
  }
  uint32_t empty = asm_compare(w, 0, cap, zero);
  asm_file_check(b, asm_compare(w, 7, cap, limit), done, fault);
  uint32_t c = asm_io_address(w, m, stack, control, cap, !sending);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, empty, empty, asm_compare(&u, 1, c, bad)),
                 done, fault);
  uint32_t args[] = {
      ZX_OP_OBJECT,
      asm_start_name(names, "file"),
      asm_start_text(b, names, sending ? "stream:sendmsg" : "stream:recvmsg"),
      asm_start_name(names, "handle"),
      asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE)),
      asm_start_name(names, "flags"),
      asm_box_unsigned(b, asm_binary(w, ZX01_BAND, flags, asm_literal(w, 64))),
      asm_start_name(names, "length"),
      asm_box_unsigned(b, total),
      asm_start_name(names, "data"),
      0,
      asm_start_name(names, "memory"),
      0};
  uint32_t result = 0, reply = 0, io = asm_literal(w, 0ULL - 5);
  if (sending) {
    args[12] = asm_message_attachment(w, out, stack, header, control, cap, empty, done);
  } else {
    reply = asm_file_request(out, b, args, 9, done);
    uint32_t size = asm_file_integer(
        b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
    result = asm_binary(w, ZX01_SUB, size, asm_literal(w, 1));
    asm_file_check(b, asm_compare(w, 7, result, total), done, io);
    len[0] = asm_choose(b, ZX01_I64, asm_compare(w, 6, result, len[0]), result, len[0]);
    len[1] = asm_binary(w, ZX01_SUB, result, len[0]);
  }
  uint32_t bytes = asm_truncate(b, total), one = asm_ir_const(b, 1);
  uint32_t tmp = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED,
                           (uint32_t[]){one, asm_binary(&u, ZX01_ADD, bytes, one)}, 2);
  asm_file_check(b, asm_compare(&u, 1, tmp, asm_ir_const(b, 0)), done,
                 asm_literal(w, 0ULL - 12));
  if (!sending) {
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_DATA, (uint32_t[]){tmp, reply}, 2);
  }
  uint32_t data = sending ? tmp : asm_fd_field(b, tmp, 1);
  asm_stream_copy(w, m, pos[0], addr[0], len[0], data, sending);
  asm_stream_copy(w, m, pos[1], addr[1], len[1],
                  asm_binary(&u, ZX01_ADD, data, asm_truncate(b, len[0])), sending);
  if (sending) {
    args[10] = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_BYTES, (uint32_t[]){tmp, bytes}, 2);
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &tmp, 1);
    uint32_t plain = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 11);
    uint32_t attached = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 13);
    result = asm_file_integer(
        b, asm_send_request(out, b, asm_choose(b, ZX01_DYN, empty, plain, attached),
                            done));
    asm_file_check(b, asm_compare(w, 7, result, total), done, io);
  } else {
    uint32_t status = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &tmp, 1);
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &tmp, 1);
    at = asm_io_record(w, m, stack, header, 56, 1);
    ir_memory(b, ZX01_STORE, ZX_STORE_I32,
              (uint32_t[]){asm_fd_field(b, at, 8), asm_ir_const(b, 0)}, 2);
    ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){asm_fd_field(b, at, 40), zero},
              2);
    ir_memory(b, ZX01_STORE, ZX_STORE_I32,
              (uint32_t[]){asm_fd_field(b, at, 48), status}, 2);
    asm_flush_store(b, m, at);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
