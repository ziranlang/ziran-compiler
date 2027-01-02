#ifndef ZIRAN_ASM_TRANSFER_H
#define ZIRAN_ASM_TRANSFER_H

#include "../../zx/numeric_views.h"
#include "asm_stream.h"

static inline uint32_t asm_byte_view(IrBuilder *b, uint32_t length) {
  uint32_t fn = asm_builtin(b, ZX_BUILTIN_NUMERIC_ARRAY);
  return ir_append(
      b, ZX01_INTRINSIC, ZX01_DYN,
      (uint32_t[]){ZX_OP_CALL, fn, asm_box_unsigned(b, asm_ir_const(b, ZX_TA_U8)),
                   asm_box_unsigned(b, asm_ir_const(b, ZX_TA_NEW)), length},
      5);
}

/* The process API exchanges byte views, not text. Preserve NULs and high
 * bytes, and validate the returned length before copying any input. */
static inline void asm_file_copy(const AsmWord *w, const AsmMemory *m, uint32_t pos,
                                 uint32_t addr, uint32_t data, uint32_t count,
                                 int writing) {
  IrBuilder *b = w->builder;
  uint32_t loop = b->next, zero = asm_literal(w, 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 1, &zero}, (IrEdge){0});
  uint32_t i = ir_position(b, loop);
  ir_transfer(b, asm_compare(w, 6, i, count), (IrEdge){loop + 1, 0, NULL},
              (IrEdge){loop + 2, 0, NULL});
  ir_position(b, loop + 1);
  uint32_t at = asm_io_byte(w, m, addr, pos, i, !writing), key = asm_box_unsigned(b, i);
  if (writing) {
    uint32_t byte = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1);
    ir_append(b, ZX01_INTRINSIC, ZX01_VOID,
              (uint32_t[]){ZX_OP_SET, data, key, asm_box_unsigned(b, byte)}, 4);
  } else {
    uint32_t value = asm_start_get(b, data, key);
    uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &value, 1);
    uint32_t byte = ir_append(b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){5, number}, 2);
    ir_memory(b, ZX01_STORE, ZX_STORE_I8, (uint32_t[]){at, byte}, 2);
  }
  uint32_t next = asm_binary(w, ZX01_ADD, i, asm_literal(w, 1));
  ir_transfer(b, UINT32_MAX, (IrEdge){loop, 1, &next}, (IrEdge){0});
  ir_position(b, loop + 2);
}

/* Append uses the provider's atomic write. A failed position query must not
 * turn a completed write into a failure. Mark the cursor out of range. */
static inline uint32_t asm_file_tell(const AsmWord *w, AsmOutput *out, uint32_t fd) {
  IrBuilder *b = w->builder;
  AsmStrings names = out->strings;
  uint32_t args[] = {ZX_OP_OBJECT, asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:tell"), asm_start_name(names, "fd"),
                     fd};
  uint32_t fn = ir_host_bind(b, 2, out->service);
  uint32_t call = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t request = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 5);
  uint32_t reply = asm_start_call(b, call, request);
  uint32_t pos =
      asm_file_integer(b, asm_start_get(b, reply, asm_start_text(b, names, "value")));
  return asm_choose(b, ZX01_I64, asm_compare(w, 2, pos, asm_literal(w, 0)),
                    asm_literal(w, 9007199254740992ULL), pos);
}

static inline uint32_t asm_file_transfer(const AsmWord *w, AsmOutput *out,
                                         uint32_t stack, const uint32_t *state,
                                         const ZiranAsmStep64 *s, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  unsigned nr = asm_number(s);
  int writing = nr == 1 || nr == 18, positioned = nr >= 17;
  uint32_t zero = asm_literal(w, 0), nil = asm_ir_const(b, 0);
  if (!positioned) {
    uint32_t fd = asm_truncate(b, state[7]);
    uint32_t console =
        writing ? asm_compare(&u, 6, ir_arithmetic(b, ZX01_SUB, fd, asm_ir_const(b, 1)),
                              asm_ir_const(b, 2))
                : asm_compare(&u, 0, fd, nil);
    uint32_t first = b->next;
    ir_transfer(b, console, (IrEdge){first, 0, NULL}, (IrEdge){first + 5, 0, NULL});
    ir_position(b, first);
    uint32_t result = asm_console_io(w, &out->data, stack, s, state);
    ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
    ir_position(b, first + 5);
  }
  uint32_t slot = asm_fd_slot(w, out, state[7], positioned ? ASM_FILE : 0, done);
  uint32_t stream = done - 11;
  if (!positioned) {
    uint32_t regular =
        asm_compare(&u, 0, asm_region_word(b, slot, 0), asm_ir_const(b, ASM_FILE));
    ir_transfer(b, regular, (IrEdge){b->next, 0, NULL}, (IrEdge){stream, 0, NULL});
    ir_position(b, b->next);
  }
  uint32_t flags_at = asm_fd_field(b, slot, ASM_FD_FLAGS),
           cursor = asm_fd_field(b, slot, ASM_FD_POS);
  uint32_t flags = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &flags_at, 1);
  uint32_t access = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 3));
  uint32_t pos =
      positioned ? state[10] : ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &cursor, 1);
  uint32_t error = asm_choose(
      b, ZX01_I64, asm_compare(w, 8, pos, asm_literal(w, 9007199254740991ULL)),
      asm_literal(w, 0ULL - 75), zero);
  error = asm_choose(b, ZX01_I64, asm_compare(w, 2, pos, zero),
                     asm_literal(w, 0ULL - 22), error);
  error = asm_choose(b, ZX01_I64,
                     asm_compare(&u, 0, access, asm_ir_const(b, writing ? 0 : 1)),
                     asm_literal(w, 0ULL - 9), error);
  asm_file_check(b, asm_compare(w, 0, error, zero), done, error);
  uint32_t n = state[2];
  asm_file_check(b, asm_compare(w, 1, n, zero), done, zero);
  /* Preflight the whole request before making a bounded short transfer. */
  uint32_t addr = asm_io_address(w, &out->data, stack, state[6], n, !writing);
  asm_file_check(b, asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t limit = asm_literal(w, 16384);
  uint32_t count = asm_choose(b, ZX01_I64, asm_compare(w, 6, n, limit), n, limit);
  uint32_t handle_at = asm_fd_field(b, slot, ASM_FD_HANDLE);
  uint32_t fd =
      asm_box_unsigned(b, ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &handle_at, 1));
  uint32_t position = asm_box_unsigned(b, pos), append = UINT32_MAX;
  if (writing) {
    append = asm_compare(&u, 1, asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 1024)),
                         nil);
    uint32_t minus = ir_constant(b, ZX01_F64, UINT64_C(0xbff0000000000000));
    position = asm_choose(b, ZX01_DYN, append,
                          ir_append(b, ZX01_BOX, ZX01_DYN, &minus, 1), position);
  }
  uint32_t args[11] = {ZX_OP_OBJECT,
                       asm_start_name(names, "file"),
                       asm_start_text(b, names, writing ? "fd:write" : "fd:read"),
                       asm_start_name(names, "fd"),
                       fd,
                       asm_start_name(names, "length"),
                       asm_box_unsigned(b, count),
                       asm_start_name(names, "position"),
                       position};
  if (writing) {
    args[9] = asm_start_name(names, "data");
    args[10] = asm_byte_view(b, args[6]);
    asm_file_copy(w, &out->data, state[6], addr, args[10], count, 1);
  }
  uint32_t reply = asm_file_request(out, b, args, writing ? 11 : 9, done);
  uint32_t len =
      writing ? asm_file_integer(b, reply)
              : asm_file_integer(
                    b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), reply));
  asm_file_check(b, asm_compare(w, 7, len, count), done, asm_literal(w, 0ULL - 5));
  if (!writing) {
    asm_file_copy(w, &out->data, state[6], addr, reply, len, 0);
  }
  if (!positioned) {
    uint32_t end = asm_binary(w, ZX01_ADD, pos, len);
    if (writing) {
      uint32_t tell = b->next;
      uint32_t nonempty = asm_choose(b, ZX01_BOOL, append, asm_compare(w, 1, len, zero),
                                     ir_constant(b, ZX01_BOOL, 0));
      ir_transfer(b, nonempty, (IrEdge){tell, 0, NULL}, (IrEdge){tell + 1, 1, &end});
      ir_position(b, tell);
      uint32_t actual = asm_file_tell(w, out, fd);
      ir_transfer(b, UINT32_MAX, (IrEdge){tell + 1, 1, &actual}, (IrEdge){0});
      end = ir_position(b, tell + 1);
    }
    ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){cursor, end}, 2);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &len}, (IrEdge){0});
  if (!positioned) {
    ir_position(b, stream);
    asm_stream_transfer(w, out, stack, slot, state, done, writing);
  }
  return ir_position(b, done);
}

static inline uint32_t asm_directory_read(const AsmWord *w, AsmOutput *out,
                                          uint32_t stack, uint32_t fd,
                                          const uint32_t *state, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t n = state[2], limit = asm_literal(w, 16384);
  uint32_t addr = asm_io_address(w, &out->data, stack, state[6], n, 1);
  uint32_t valid = asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, asm_compare(w, 0, n, asm_literal(w, 0)),
                            ir_constant(b, ZX01_BOOL, 1), valid),
                 done, asm_literal(w, 0ULL - 14));
  uint32_t count = asm_choose(b, ZX01_I64, asm_compare(w, 6, n, limit), n, limit);
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:getdents64"),
                     asm_start_name(names, "fd"),
                     fd,
                     asm_start_name(names, "length"),
                     asm_box_unsigned(b, count)};
  uint32_t data = asm_file_request(out, b, args, 7, done);
  uint32_t len = asm_file_integer(
      b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), data));
  asm_file_check(b, asm_compare(w, 7, len, count), done, asm_literal(w, 0ULL - 5));
  asm_file_copy(w, &out->data, state[6], addr, data, len, 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &len}, (IrEdge){0});
  return ir_position(b, done);
}

/* Directory cookies are opaque 64-bit values, even when opened without
 * O_DIRECTORY. Keep both halves exact across the numeric service ABI. */
static inline uint32_t asm_file_seek(const AsmWord *w, AsmOutput *out, uint32_t slot,
                                     uint32_t fd, const uint32_t *state,
                                     uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t off = state[6], whence = asm_truncate(b, state[2]);
  uint32_t args[] = {ZX_OP_OBJECT, asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:fstat"), asm_start_name(names, "fd"),
                     fd};
  uint32_t info = asm_file_request(out, b, args, 5, done);
  uint32_t mode =
      asm_file_integer(b, asm_start_get(b, info, asm_start_text(b, names, "mode")));
  uint32_t kind = asm_binary(w, ZX01_BAND, mode, asm_literal(w, 0170000));
  uint32_t dir = b->next;
  ir_transfer(b, asm_compare(w, 0, kind, asm_literal(w, 0040000)),
              (IrEdge){dir, 0, NULL}, (IrEdge){dir + 4, 0, NULL});
  ir_position(b, dir);
  uint32_t shift = asm_literal(w, 32);
  uint32_t seek[] = {ZX_OP_OBJECT,
                     args[1],
                     asm_start_text(b, names, "fd:dirseek"),
                     args[3],
                     fd,
                     asm_start_name(names, "lo"),
                     asm_box_unsigned(b, asm_truncate(b, off)),
                     asm_start_name(names, "hi"),
                     asm_box_unsigned(b, asm_binary(w, ZX01_LSHR, off, shift)),
                     asm_start_name(names, "whence"),
                     asm_box_unsigned(b, whence)};
  uint32_t words = asm_file_request(out, b, seek, 11, done);
  uint32_t len = asm_file_integer(
      b, asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), words));
  asm_file_check(b, asm_compare(w, 0, len, asm_literal(w, 2)), done,
                 asm_literal(w, 0ULL - 5));
  uint32_t cookie =
      asm_binary(w, ZX01_BOR, asm_numeric_field(b, words, 0),
                 asm_binary(w, ZX01_SHL, asm_numeric_field(b, words, 1), shift));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &cookie}, (IrEdge){0});
  ir_position(b, dir + 4);
  uint32_t cursor = asm_fd_field(b, slot, ASM_FD_POS), zero = asm_literal(w, 0);
  uint32_t current = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &cursor, 1);
  uint32_t size =
      asm_file_integer(b, asm_start_get(b, info, asm_start_text(b, names, "size")));
  uint32_t base = asm_choose(
      b, ZX01_I64, asm_compare(&u, 0, whence, asm_ir_const(b, 1)), current, zero);
  base = asm_choose(b, ZX01_I64, asm_compare(&u, 0, whence, asm_ir_const(b, 2)), size,
                    base);
  uint32_t pos = asm_binary(w, ZX01_ADD, base, off);
  uint32_t invalid = asm_literal(w, 0ULL - 22);
  uint32_t error = asm_choose(
      b, ZX01_I64, asm_compare(w, 8, pos, asm_literal(w, 9007199254740991ULL)),
      asm_literal(w, 0ULL - 75), zero);
  uint32_t underflow =
      asm_choose(b, ZX01_BOOL, asm_compare(w, 2, off, zero),
                 asm_compare(w, 8, asm_binary(w, ZX01_SUB, zero, off), base),
                 ir_constant(b, ZX01_BOOL, 0));
  error = asm_choose(b, ZX01_I64, underflow, invalid, error);
  error = asm_choose(b, ZX01_I64, asm_compare(&u, 8, whence, asm_ir_const(b, 2)),
                     invalid, error);
  asm_file_check(b, asm_compare(w, 0, error, zero), done, error);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){cursor, pos}, 2);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &pos}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
