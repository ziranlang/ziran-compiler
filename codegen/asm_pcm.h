#ifndef ZIRAN_ASM_PCM_H
#define ZIRAN_ASM_PCM_H

/* Decode the guest's ALSA calls into bounded records and sample bytes.
 * Never forward an ioctl number, transfer pointer or guest address. */
static inline uint32_t asm_pcm(const AsmWord *w, AsmOutput *out, uint32_t stack,
                               const uint32_t *state) {
  static const uint32_t codes[] = {0x80044100, 0xc2604110, 0xc2604111, 0xc0884113,
                                   0x4140,     0x4143,     0x4144,     0x40184150};
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(16).blocks - 1;
  uint32_t slot = asm_file_slot(w, out, state[7], done), op = asm_truncate(b, state[6]),
           pos = state[2];
  uint32_t nil = asm_ir_const(b, 0), zero = asm_literal(w, 0), cmd = nil;
  uint32_t bad = asm_ir_const(b, UINT32_MAX), fault = asm_literal(w, 0ULL - 14),
           io = asm_literal(w, 0ULL - 5);
  for (unsigned i = 0; i < sizeof codes / sizeof *codes; i++) {
    cmd = asm_choose(b, ZX01_I32, asm_compare(&u, 0, op, asm_ir_const(b, codes[i])),
                     asm_ir_const(b, i + 1), cmd);
  }
  asm_file_check(b, asm_compare(&u, 1, cmd, nil), done, asm_literal(w, 0ULL - 25));
  uint32_t width_at = asm_pcm_width(b, out, state[7]);
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:pcm"),
                     asm_start_name(names, "fd"),
                     asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE)),
                     asm_start_name(names, "command"),
                     asm_box_unsigned(b, cmd),
                     asm_start_name(names, "data"),
                     0};
  uint32_t write = b->next, config = write + 13;
  ir_transfer(b, asm_compare(&u, 0, cmd, asm_ir_const(b, 8)), (IrEdge){write, 0, NULL},
              (IrEdge){config, 0, NULL});
  ir_position(b, write);
  uint32_t at = asm_io_record(w, &out->data, stack, pos, 24, 0);
  asm_file_check(b, asm_compare(&u, 1, at, bad), done, fault);
  uint32_t samples = asm_message_word(b, at, 8), frames = asm_message_word(b, at, 16);
  uint32_t target = asm_io_record(w, &out->data, stack, pos, 8, 1);
  asm_file_check(b, asm_compare(&u, 1, target, bad), done, fault);
  uint32_t width = asm_region_word(b, width_at, 0);
  asm_file_check(b, asm_compare(&u, 1, width, nil), done, asm_literal(w, 0ULL - 77));
  uint32_t unit = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, width}, 2);
  uint32_t max = asm_binary(w, ZX01_UDIV, asm_literal(w, 1048576), unit);
  asm_file_check(b, asm_compare(w, 7, frames, max), done, asm_literal(w, 0ULL - 90));
  uint32_t count = asm_binary(w, ZX01_MUL, frames, unit);
  uint32_t addr = asm_io_address(w, &out->data, stack, samples, count, 0);
  uint32_t empty = asm_compare(w, 0, count, zero);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, empty, empty, asm_compare(&u, 1, addr, bad)),
                 done, fault);
  args[8] = asm_stream_bytes(w, &out->data, samples, addr, count, UINT32_MAX, done, 1);
  uint32_t written = asm_file_integer(b, asm_file_request(out, b, args, 9, done));
  asm_file_check(b, asm_compare(w, 7, written, count), done, io);
  target = asm_io_record(w, &out->data, stack, pos, 8, 1);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64,
            (uint32_t[]){target, asm_binary(w, ZX01_UDIV, written, unit)}, 2);
  asm_flush_store(b, &out->data, target);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});

  ir_position(b, config);
  /* Only the four recognized fixed-size requests have a size field.
   * Version is output-only and prepare/drop/drain take no argument. */
  uint32_t size =
      asm_binary(&u, ZX01_BAND, asm_binary(&u, ZX01_LSHR, op, asm_ir_const(b, 16)),
                 asm_ir_const(b, 0x3fff));
  uint32_t noarg = asm_compare(&u, 0, size, nil),
           version = asm_compare(&u, 0, cmd, asm_ir_const(b, 1));
  uint32_t skip = asm_choose(b, ZX01_BOOL, noarg, noarg, version);
  uint32_t span = asm_choose(b, ZX01_I32, noarg, asm_ir_const(b, 1), size);
  uint32_t bytes = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, span}, 2);
  uint32_t buf = asm_pcm_buffer(b, out);
  addr = asm_io_region(w, &out->data, stack, pos, bytes, 0);
  addr = asm_mapped_address(b, &out->data, addr, pos, span, 0);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 1, addr, bad)),
                 done, fault);
  args[8] = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_BYTES,
                      (uint32_t[]){asm_choose(b, ZX01_I32, skip, buf, addr),
                                   asm_choose(b, ZX01_I32, skip, nil, size)},
                      2);
  target = asm_io_region(w, &out->data, stack, pos, bytes, 1);
  target = asm_mapped_address(b, &out->data, target, pos, span, 1);
  asm_file_check(
      b, asm_choose(b, ZX01_BOOL, noarg, noarg, asm_compare(&u, 1, target, bad)), done,
      fault);
  uint32_t reply = asm_file_request(out, b, args, 9, done);
  uint32_t len = asm_file_integer(
      b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
  uint32_t expected = asm_choose(b, ZX01_I64, noarg, zero, bytes);
  asm_file_check(b, asm_compare(w, 0, len, expected), done, io);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_DATA, (uint32_t[]){buf, reply}, 2);
  target = asm_choose(b, ZX01_I32, noarg, slot, target);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY, (uint32_t[]){target, buf, size}, 3);
  asm_flush_store(b, &out->data, target);
  /* FRAME_BITS is the second 12-byte interval in snd_pcm_hw_params. */
  uint32_t bits = asm_region_word(b, buf, 272);
  uint32_t unit_bytes = asm_binary(&u, ZX01_LSHR, bits, asm_ir_const(b, 3));
  uint32_t whole =
      asm_compare(&u, 0, asm_binary(&u, ZX01_BAND, bits, asm_ir_const(b, 7)), nil);
  uint32_t negotiated = asm_choose(b, ZX01_I32, whole, unit_bytes, nil);
  width = asm_choose(b, ZX01_I32, asm_compare(&u, 0, cmd, asm_ir_const(b, 3)),
                     negotiated, asm_region_word(b, width_at, 0));
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){width_at, width}, 2);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
