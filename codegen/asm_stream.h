#ifndef ZIRAN_ASM_STREAM_H
#define ZIRAN_ASM_STREAM_H

static inline void asm_stream_copy(const AsmWord *w, const AsmMemory *m, uint32_t pos,
                                   uint32_t addr, uint32_t count, uint32_t tmp,
                                   int sending) {
  IrBuilder *b = w->builder;
  uint32_t loop = b->next, zero = asm_literal(w, 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 1, &zero}, (IrEdge){0});
  uint32_t i = ir_position(b, loop);
  ir_transfer(b, asm_compare(w, 6, i, count), (IrEdge){loop + 1, 0, NULL},
              (IrEdge){loop + 2, 0, NULL});
  ir_position(b, loop + 1);
  uint32_t guest = asm_io_byte(w, m, addr, pos, i, !sending);
  uint32_t local = ir_arithmetic(b, ZX01_ADD, tmp, asm_truncate(b, i));
  uint32_t src = sending ? guest : local, dst = sending ? local : guest;
  /* A checked linear address stays contiguous to the page boundary. */
  uint32_t left = asm_binary(w, ZX01_SUB, count, i), chunk = left;
  if (m->maps) {
    uint32_t low =
        asm_binary(w, ZX01_BAND, asm_binary(w, ZX01_ADD, pos, i), asm_literal(w, 4095));
    uint32_t room = asm_binary(w, ZX01_SUB, asm_literal(w, 4096), low);
    chunk = asm_choose(b, ZX01_I64, asm_compare(w, 6, room, left), room, left);
  }
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY,
            (uint32_t[]){dst, src, asm_truncate(b, chunk)}, 3);
  uint32_t next = asm_binary(w, ZX01_ADD, i, chunk);
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 1, &next}, (IrEdge){0});
  ir_position(b, loop + 2);
}

/* Streams carry binary strings. Stage only the bounded transfer, after
 * checking the full guest span. Free the scratch before provider errors
 * can leave the current block. */
static inline uint32_t asm_stream_bytes(const AsmWord *w, const AsmMemory *m,
                                        uint32_t pos, uint32_t addr, uint32_t count,
                                        uint32_t reply, uint32_t done, int sending) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t bytes = asm_truncate(b, count), one = asm_ir_const(b, 1);
  uint32_t tmp =
      ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED,
                (uint32_t[]){one, ir_arithmetic(b, ZX01_ADD, bytes, one)}, 2);
  asm_file_check(b, asm_compare(&u, 1, tmp, asm_ir_const(b, 0)), done,
                 asm_literal(w, 0ULL - 12));
  if (!sending) {
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_DATA, (uint32_t[]){tmp, reply}, 2);
  }
  asm_stream_copy(w, m, pos, addr, count, tmp, sending);
  uint32_t result =
      sending ? ir_memory(b, ZX01_MEMORY, ZX_MEMORY_BYTES, (uint32_t[]){tmp, bytes}, 2)
              : reply;
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &tmp, 1);
  return result;
}

static inline uint32_t asm_stream_request(const AsmWord *w, AsmOutput *out,
                                          uint32_t slot, uint32_t pos, uint32_t addr,
                                          uint32_t count, uint32_t done, int sending) {
  IrBuilder *b = w->builder;
  AsmStrings names = out->strings;
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, sending ? "stream:write" : "stream:read"),
                     asm_start_name(names, "handle"),
                     asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE)),
                     asm_start_name(names, sending ? "data" : "length"),
                     0};
  args[6] = sending
                ? asm_stream_bytes(w, &out->data, pos, addr, count, UINT32_MAX, done, 1)
                : asm_box_unsigned(b, count);
  uint32_t reply = asm_file_request(out, b, args, 7, done);
  uint32_t len = asm_file_integer(
      b,
      sending ? reply : asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
  asm_file_check(b, asm_compare(w, 7, len, count), done, asm_literal(w, 0ULL - 5));
  if (!sending) {
    asm_stream_bytes(w, &out->data, pos, addr, len, reply, done, 0);
  }
  return len;
}

static inline void asm_stream_transfer(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                       uint32_t slot, const uint32_t *state,
                                       uint32_t done, int sending) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t kind = asm_region_word(b, slot, 0), n = state[2], zero = asm_literal(w, 0);
  uint32_t udp = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UDP));
  uint32_t invalid =
      asm_choose(b, ZX01_I64, udp, asm_literal(w, 0ULL - 38), asm_literal(w, 0ULL - 9));
  uint32_t stream = asm_compare(&u, 9, kind, asm_ir_const(b, ASM_UNIX));
  asm_file_check(b, asm_choose(b, ZX01_BOOL, udp, ir_constant(b, ZX01_BOOL, 0), stream),
                 done, invalid);
  asm_file_check(b, asm_compare(w, 1, n, zero), done, zero);
  uint32_t addr = asm_io_address(w, &out->data, stack, state[6], n, !sending);
  asm_file_check(b, asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t limit = asm_literal(w, 16384);
  uint32_t count = asm_choose(b, ZX01_I64, asm_compare(w, 6, n, limit), n, limit);
  uint32_t len = asm_stream_request(w, out, slot, state[6], addr, count, done, sending);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &len}, (IrEdge){0});
}
#endif
