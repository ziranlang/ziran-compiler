#ifndef ZIRAN_ASM_FILES_H
#define ZIRAN_ASM_FILES_H

/* Descriptors 3..66 are local to this invocation. Only the process
 * service sees its handles. Each row holds kind, handle, flags and cursor. */
enum {
  ASM_FILE = 1,
  ASM_PATH = 2,
  ASM_RULESET = 3,
  ASM_UNIX = 4,
  ASM_TCP = 5,
  ASM_UDP = 6,
  ASM_PAIR = 7,
  ASM_FD_COUNT = 64,
  ASM_PCM_SCRATCH = 616,
  ASM_PCM_BYTES = ASM_PCM_SCRATCH + ASM_FD_COUNT * 4,
  ASM_POLL_BYTES = ASM_FD_COUNT * 6,
  ASM_FD_SIZE = 24,
  ASM_FD_BYTES = ASM_FD_COUNT * ASM_FD_SIZE,
  ASM_FD_HANDLE = 4,
  ASM_FD_FLAGS = 8,
  ASM_FD_MEMORY = 12,
  ASM_FD_POS = 16
};

static inline uint32_t asm_fd_address(IrBuilder *b, uint32_t files, uint32_t index) {
  return ir_arithmetic(b, ZX01_ADD, files,
                       ir_arithmetic(b, ZX01_MUL, index, asm_ir_const(b, ASM_FD_SIZE)));
}

static inline uint32_t asm_fd_field(IrBuilder *b, uint32_t slot, unsigned off) {
  return ir_arithmetic(b, ZX01_ADD, slot, asm_ir_const(b, off));
}

static inline uint32_t asm_pcm_buffer(IrBuilder *b, const AsmOutput *out) {
  unsigned tail = (out->polling ? ASM_POLL_BYTES : 0) + (out->endpoints ? 16 : 0);
  return asm_fd_field(b, out->files, out->file_bytes - tail - ASM_PCM_BYTES);
}

static inline uint32_t asm_pcm_width(IrBuilder *b, const AsmOutput *out, uint32_t fd) {
  uint32_t index = ir_arithmetic(b, ZX01_SUB, asm_truncate(b, fd), asm_ir_const(b, 3));
  uint32_t widths = asm_fd_field(b, asm_pcm_buffer(b, out), ASM_PCM_SCRATCH);
  return ir_arithmetic(b, ZX01_ADD, widths,
                       ir_arithmetic(b, ZX01_MUL, index, asm_ir_const(b, 4)));
}

static inline uint32_t asm_file_integer(IrBuilder *b, uint32_t value) {
  uint32_t test = asm_start_call(b, asm_builtin(b, ZX_BUILTIN_IS_INTEGER), value);
  uint32_t ok = ir_append(b, ZX01_UNBOX, ZX01_BOOL, &test, 1);
  uint32_t fallback = ir_constant(b, ZX01_F64, UINT64_C(0xc014000000000000)); /* -EIO */
  uint32_t bad = ir_append(b, ZX01_BOX, ZX01_DYN, &fallback, 1);
  uint32_t valid = asm_choose(b, ZX01_DYN, ok, value, bad);
  uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &valid, 1);
  return ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, number}, 2);
}

/* The service returns {error:{errno:negative}} or {value:...}. Emit an
 * error edge before a successful reply is allowed to change guest state. */
static inline uint32_t asm_send_request(AsmOutput *out, IrBuilder *b, uint32_t request,
                                        uint32_t done) {
  AsmStrings names = out->strings;
  uint32_t fn = ir_host_bind(b, 2, out->service);
  uint32_t call = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t reply = asm_start_call(b, call, request);
  uint32_t error = asm_start_get(b, reply, asm_start_text(b, names, "error"));
  uint32_t truth = asm_start_call(b, asm_builtin(b, ZX_BUILTIN_BOOLEAN), error);
  uint32_t failed = ir_append(b, ZX01_UNBOX, ZX01_BOOL, &truth, 1);
  uint32_t at = b->next;
  ir_transfer(b, failed, (IrEdge){at, 0, NULL}, (IrEdge){at + 1, 0, NULL});
  ir_position(b, at);
  uint32_t status =
      asm_file_integer(b, asm_start_get(b, error, asm_start_text(b, names, "errno")));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &status}, (IrEdge){0});
  ir_position(b, at + 1);
  return asm_start_get(b, reply, asm_start_text(b, names, "value"));
}

static inline uint32_t asm_file_request(AsmOutput *out, IrBuilder *b, uint32_t *args,
                                        unsigned count, uint32_t done) {
  uint32_t request = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, count);
  return asm_send_request(out, b, request, done);
}

static inline void asm_file_check(IrBuilder *b, uint32_t ok, uint32_t done,
                                  uint32_t error) {
  ir_transfer(b, ok, (IrEdge){b->next, 0, NULL}, (IrEdge){done, 1, &error});
  ir_position(b, b->next);
}

/* Check the unsigned low word before computing a slot address. */
static inline uint32_t asm_fd_slot(const AsmWord *w, AsmOutput *out, uint32_t fd,
                                   unsigned expected, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t index = ir_arithmetic(b, ZX01_SUB, asm_truncate(b, fd), asm_ir_const(b, 3));
  uint32_t bad = asm_literal(w, 0ULL - 9);
  asm_file_check(b, asm_compare(&u, 6, index, asm_ir_const(b, ASM_FD_COUNT)), done,
                 bad);
  uint32_t slot = asm_fd_address(b, out->files, index);
  uint32_t kind = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &slot, 1);
  asm_file_check(b, asm_compare(&u, expected ? 0 : 1, kind, asm_ir_const(b, expected)),
                 done, bad);
  return slot;
}

static inline uint32_t asm_file_slot(const AsmWord *w, AsmOutput *out, uint32_t fd,
                                     uint32_t done) {
  return asm_fd_slot(w, out, fd, ASM_FILE, done);
}

/* Limit the scan to one region, even if another section immediately follows
 * it in the private allocation. Do not expose malformed UTF-8 to the host. */
static inline uint32_t asm_file_name(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                     uint32_t pos, uint32_t done, int memory) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t zero = asm_literal(w, 0), room = zero, addr = asm_ir_const(b, 0);
  for (size_t j = 0; j <= (out->data.slots ? 0 : out->data.count); j++) {
    const ZiranAsmSection *s = j ? out->data.sections + j - 1 : NULL;
    uint32_t base = s ? out->data.bases[j - 1]
                      : ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, 1));
    uint32_t delta = asm_binary(w, ZX01_SUB, pos, asm_literal(w, s ? s->base : 1));
    uint32_t size = asm_literal(w, s ? s->size : ASM_STACK_BYTES - 1);
    uint32_t inside = asm_compare(w, 6, delta, size);
    addr = asm_choose(b, ZX01_I32, inside,
                      ir_arithmetic(b, ZX01_ADD, base, asm_truncate(b, delta)), addr);
    room = asm_choose(b, ZX01_I64, inside, asm_binary(w, ZX01_SUB, size, delta), room);
  }
  if (out->data.slots) {
    addr = asm_region_lookup(w, &out->data, addr, pos, asm_literal(w, 1), 0, &room);
  }
  uint32_t scan = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){scan, 1, &zero}, (IrEdge){0});
  uint32_t i = ir_position(b, scan);
  uint32_t limit = asm_literal(w, memory ? 250 : 4096);
  uint32_t fits = asm_compare(w, 6, i, limit);
  uint32_t status = asm_choose(b, ZX01_I64, fits, asm_literal(w, 0ULL - 14),
                               asm_literal(w, 0ULL - (memory ? 22 : 36)));
  uint32_t length = asm_truncate(b, i), at = ir_arithmetic(b, ZX01_ADD, addr, length);
  uint32_t inside = asm_compare(w, 6, i, room);
  if (out->data.maps) {
    /* Scan one byte at a time. A terminator at a page boundary must not
     * require the following page to exist. Never walk into a mapping from
     * an invalid low address or wrap around the end of the arena. */
    uint32_t bad = asm_ir_const(b, UINT32_MAX);
    at = asm_choose(b, ZX01_I32, inside, at, bad);
    uint32_t size = asm_literal(w, 1ULL << 32);
    uint32_t mapped = asm_compare(w, 6, asm_binary(w, ZX01_SUB, pos, size), size);
    uint32_t guest =
        asm_choose(b, ZX01_I64, mapped, asm_binary(w, ZX01_ADD, pos, i), zero);
    at = asm_mapped_address(b, &out->data, at, guest, asm_ir_const(b, 1), 0);
    inside = asm_compare(&u, 1, at, bad);
  }
  asm_file_check(b, asm_choose(b, ZX01_BOOL, fits, inside, fits), done, status);
  uint32_t byte = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1);
  uint32_t next = asm_binary(w, ZX01_ADD, i, asm_literal(w, 1));
  ir_transfer(b, asm_compare(&u, 0, byte, asm_ir_const(b, 0)),
              (IrEdge){scan + 2, 0, NULL}, (IrEdge){scan, 1, &next});
  ir_position(b, scan + 2);
  if (!memory) {
    asm_file_check(b, asm_compare(w, 1, i, zero), done, asm_literal(w, 0ULL - 2));
  }
  /* Include the checked terminator so even an empty name has an address. */
  if (out->data.maps) {
    addr = asm_mapped_address(b, &out->data, addr, pos, asm_fd_field(b, length, 1), 0);
  }
  uint32_t path =
      ir_memory(b, ZX01_MEMORY, ZX_MEMORY_TEXT_BYTES, (uint32_t[]){addr, length}, 2);
  uint32_t copy = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_UTF8, &path, 1);
  uint32_t nil = asm_ir_const(b, 0);
  asm_file_check(b, asm_compare(&u, 1, copy, nil), done, asm_literal(w, 0ULL - 12));
  uint32_t bytes = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_LENGTH, &copy, 1);
  uint32_t common =
      asm_choose(b, ZX01_I32, asm_compare(&u, 6, bytes, length), bytes, length);
  uint32_t diff =
      ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COMPARE, (uint32_t[]){addr, copy, common}, 3);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &copy, 1);
  diff = asm_choose(b, ZX01_I32, asm_compare(&u, 0, bytes, length), diff,
                    asm_ir_const(b, 1));
  asm_file_check(b, asm_compare(&u, 0, diff, nil), done, asm_literal(w, 0ULL - 84));
  return path;
}

static inline uint32_t asm_file_path(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                     uint32_t pos, uint32_t done) {
  return asm_file_name(w, out, stack, pos, done, 0);
}

static inline uint32_t asm_free_from(const AsmWord *w, AsmOutput *out, uint32_t done,
                                     uint32_t *address, uint32_t start) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t nil = asm_ir_const(b, 0);
  uint32_t scan = b->next;
  ir_transfer(b, UINT32_MAX, (IrEdge){scan, 1, &start}, (IrEdge){0});
  uint32_t index = ir_position(b, scan);
  asm_file_check(b, asm_compare(w, 6, index, asm_literal(w, ASM_FD_COUNT)), done,
                 asm_literal(w, 0ULL - 24));
  uint32_t slot = asm_fd_address(b, out->files, asm_truncate(b, index));
  uint32_t kind = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &slot, 1);
  uint32_t next = asm_binary(w, ZX01_ADD, index, asm_literal(w, 1));
  ir_transfer(b, asm_compare(&u, 0, kind, nil), (IrEdge){scan + 2, 0, NULL},
              (IrEdge){scan, 1, &next});
  ir_position(b, scan + 2);
  *address = slot;
  return index;
}

static inline uint32_t asm_free_slot(const AsmWord *w, AsmOutput *out, uint32_t done,
                                     uint32_t *address) {
  return asm_free_from(w, out, done, address, asm_literal(w, 0));
}

static inline void asm_set_descriptor(const AsmWord *w, uint32_t slot, uint32_t handle,
                                      uint32_t kind, uint32_t flags, int memory) {
  IrBuilder *b = w->builder;
  uint32_t zero = asm_literal(w, 0);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){slot, kind}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32,
            (uint32_t[]){asm_fd_field(b, slot, ASM_FD_HANDLE), asm_truncate(b, handle)},
            2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32,
            (uint32_t[]){asm_fd_field(b, slot, ASM_FD_FLAGS), flags}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64,
            (uint32_t[]){asm_fd_field(b, slot, ASM_FD_POS), zero}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32,
            (uint32_t[]){asm_fd_field(b, slot, ASM_FD_MEMORY), asm_ir_const(b, memory)},
            2);
}

static inline uint32_t asm_publish_file(const AsmWord *w, uint32_t slot, uint32_t index,
                                        uint32_t handle, uint32_t kind, uint32_t flags,
                                        int memory, uint32_t done) {
  IrBuilder *b = w->builder;
  asm_set_descriptor(w, slot, handle, kind, flags, memory);
  uint32_t fd = asm_binary(w, ZX01_ADD, index, asm_literal(w, 3));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &fd}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_memfd(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                 const uint32_t *state, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t flags = asm_truncate(b, state[6]);
  asm_file_check(b, asm_compare(&u, 7, flags, asm_ir_const(b, 3)), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t name = asm_file_name(w, out, stack, state[7], done, 1);
  uint32_t slot, index = asm_free_slot(w, out, done, &slot);
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "stream:memory"),
                     asm_start_name(names, "name"),
                     name,
                     asm_start_name(names, "flags"),
                     asm_box_unsigned(b, flags)};
  uint32_t handle = asm_file_integer(b, asm_file_request(out, b, args, 7, done));
  asm_file_check(b, asm_compare(w, 5, handle, asm_literal(w, 0)), done, handle);
  return asm_publish_file(w, slot, index, handle, asm_ir_const(b, ASM_FILE),
                          asm_ir_const(b, 2), 1, done);
}

#include "asm_sockets.h"

static inline uint32_t asm_file_control(const AsmWord *w, AsmOutput *out,
                                        const uint32_t *state, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done);
  uint32_t op = state[6], add = asm_compare(w, 0, op, asm_literal(w, 1033));
  uint32_t get = asm_compare(w, 0, op, asm_literal(w, 1034));
  uint32_t first = b->next;
  ir_transfer(b, asm_choose(b, ZX01_BOOL, add, add, get), (IrEdge){first + 5, 0, NULL},
              (IrEdge){first, 0, NULL});
  ir_position(b, first);
  asm_tcp_flags(w, out, slot, state, done);
  ir_position(b, first + 5);
  uint32_t memory =
      asm_compare(&u, 1, asm_region_word(b, slot, ASM_FD_MEMORY), asm_ir_const(b, 0));
  uint32_t file =
      asm_compare(&u, 0, asm_region_word(b, slot, 0), asm_ir_const(b, ASM_FILE));
  uint32_t valid = asm_choose(b, ZX01_BOOL, file, memory, file);
  valid = asm_choose(b, ZX01_BOOL, valid,
                     asm_choose(b, ZX01_BOOL, get, get,
                                asm_compare(w, 7, state[2], asm_literal(w, 7))),
                     valid);
  asm_file_check(b, valid, done, asm_literal(w, 0ULL - 22));
  uint32_t minus = ir_constant(b, ZX01_F64, UINT64_C(0xbff0000000000000));
  uint32_t value =
      asm_choose(b, ZX01_DYN, get, ir_append(b, ZX01_BOX, ZX01_DYN, &minus, 1),
                 asm_box_unsigned(b, state[2]));
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "fd:seals"),
                     asm_start_name(names, "fd"),
                     asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE)),
                     asm_start_name(names, "add"),
                     value};
  uint32_t result = asm_file_integer(b, asm_file_request(out, b, args, 7, done));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_file_open(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                     const uint32_t *state, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};

  uint32_t dir = asm_truncate(b, state[7]);
  asm_file_check(b, asm_compare(&u, 0, dir, asm_ir_const(b, 0u - 100)), done,
                 asm_literal(w, 0ULL - 9));
  uint32_t path = asm_file_path(w, out, stack, state[6], done);
  uint32_t flags = asm_truncate(b, state[2]), nil = asm_ir_const(b, 0);
  uint32_t access = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 3));
  uint32_t extra = asm_binary(&u, ZX01_BAND, flags,
                              asm_ir_const(b, ~(3u | 64u | 128u | 512u | 1024u | 2048u |
                                                65536u | 131072u | 524288u)));
  uint32_t tr = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 512));
  uint32_t zero = asm_literal(w, 0), invalid = asm_literal(w, 0ULL - 22);
  uint32_t error = asm_choose(b, ZX01_I64, asm_compare(&u, 0, access, nil),
                              asm_choose(b, ZX01_I64, asm_compare(&u, 0, tr, nil), zero,
                                         asm_literal(w, 0ULL - 13)),
                              zero);
  error = asm_choose(b, ZX01_I64, asm_compare(&u, 0, access, asm_ir_const(b, 3)),
                     invalid, error);
  error = asm_choose(b, ZX01_I64, asm_compare(&u, 1, extra, nil), invalid, error);
  uint32_t is_path = asm_compare(
      &u, 1, asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 0x200000)), nil);
  uint32_t other =
      asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, ~(0x200000u | 524288u)));
  uint32_t path_error =
      asm_choose(b, ZX01_I64, asm_compare(&u, 0, other, nil), zero, invalid);
  error = asm_choose(b, ZX01_I64, is_path, path_error, error);
  asm_file_check(b, asm_compare(w, 0, error, zero), done, error);
  uint32_t slot, index = asm_free_slot(w, out, done, &slot);
  AsmStrings names = out->strings;
  uint32_t mode =
      asm_binary(&u, ZX01_BAND, asm_truncate(b, state[10]), asm_ir_const(b, 511));
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     asm_start_text(b, names, "open"),
                     asm_start_name(names, "path"),
                     path,
                     asm_start_name(names, "flags"),
                     asm_box_unsigned(b, flags),
                     asm_start_name(names, "mode"),
                     asm_box_unsigned(b, mode)};
  uint32_t file = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 9);
  args[2] = asm_start_text(b, names, "sandbox:path");
  uint32_t reference = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 5);
  uint32_t result =
      asm_send_request(out, b, asm_choose(b, ZX01_DYN, is_path, reference, file), done);
  uint32_t handle = asm_file_integer(b, result);
  asm_file_check(b, asm_compare(w, 5, handle, zero), done, handle);
  uint32_t kind = asm_choose(b, ZX01_I32, is_path, asm_ir_const(b, ASM_PATH),
                             asm_ir_const(b, ASM_FILE));
  return asm_publish_file(w, slot, index, handle, kind, flags, 0, done);
}

/* Linux guest layout, independent of the host's struct stat. Read all
 * provider values before publishing any bytes and clear both padding areas. */
static inline void asm_file_stat(IrBuilder *b, AsmStrings names, uint32_t addr,
                                 uint32_t info) {
  static const char *const fields[] = {"dev",      "ino",     "nlink",    "mode",
                                       "uid",      "gid",     "rdev",     "size",
                                       "blksize",  "blocks",  "atimeSec", "atimeNs",
                                       "mtimeSec", "mtimeNs", "ctimeSec", "ctimeNs"};
  static const unsigned offsets[] = {0,  8,  16, 24, 28, 32, 40,  48,
                                     56, 64, 72, 80, 88, 96, 104, 112};
  uint32_t words[16];
  for (unsigned i = 0; i < 16; i++) {
    uint32_t value = asm_start_get(b, info, asm_start_text(b, names, fields[i]));
    uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &value, 1);
    int seconds = i >= 10 && !(i & 1);
    words[i] = ir_append(b, ZX01_CONVERT, ZX01_I64,
                         (uint32_t[]){seconds ? 5u : 6u, number}, 2);
  }
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FILL,
            (uint32_t[]){addr, asm_ir_const(b, 0), asm_ir_const(b, 144)}, 3);
  for (unsigned i = 0; i < 16; i++) {
    int small = i >= 3 && i <= 5;
    uint32_t at = asm_fd_field(b, addr, offsets[i]);
    uint32_t value = small ? asm_truncate(b, words[i]) : words[i];
    ir_memory(b, ZX01_STORE, small ? ZX_STORE_I32 : ZX_STORE_I64,
              (uint32_t[]){at, value}, 2);
  }
}

#include "asm_transfer.h"

static inline uint32_t asm_file_step(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                     const uint32_t *state, const ZiranAsmStep64 *s) {
  unsigned nr = asm_number(s);
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  if (nr <= 1 || nr == 17 || nr == 18) {
    return asm_file_transfer(w, out, stack, state, s, done);
  }
  if (nr == 319) {
    return asm_memfd(w, out, stack, state, done);
  }
  if (nr == 72) {
    return asm_file_control(w, out, state, done);
  }
  if (nr == 257) {
    return asm_file_open(w, out, stack, state, done);
  }
  uint32_t zero = asm_literal(w, 0), nil = asm_ir_const(b, 0), addr = UINT32_MAX;
  uint32_t args[7] = {ZX_OP_OBJECT, asm_start_name(names, "file")};
  unsigned count = 5;
  if (nr == 4 || nr >= 258) {
    if (nr != 4) {
      asm_file_check(
          b, asm_compare(&u, 0, asm_truncate(b, state[7]), asm_ir_const(b, 0u - 100)),
          done, asm_literal(w, 0ULL - 9));
    }
    args[3] = asm_start_name(names, "path");
    args[4] = asm_file_path(w, out, stack, state[nr == 4 ? 7 : 6], done);
    if (nr == 4) {
      args[2] = asm_start_text(b, names, "stat");
    } else if (nr == 258) {
      args[2] = asm_start_text(b, names, "mkdir");
      args[5] = asm_start_name(names, "mode");
      args[6] = asm_box_unsigned(b, asm_binary(&u, ZX01_BAND, asm_truncate(b, state[2]),
                                               asm_ir_const(b, 511)));
      count = 7;
    } else if (nr == 263) {
      uint32_t flags = asm_truncate(b, state[2]);
      uint32_t other = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, ~512u));
      asm_file_check(b, asm_compare(&u, 0, other, nil), done,
                     asm_literal(w, 0ULL - 22));
      args[2] = asm_choose(b, ZX01_DYN, asm_compare(&u, 0, flags, nil),
                           asm_start_text(b, names, "unlink"),
                           asm_start_text(b, names, "rmdir"));
    } else {
      asm_file_check(
          b, asm_compare(&u, 0, asm_truncate(b, state[2]), asm_ir_const(b, 0u - 100)),
          done, asm_literal(w, 0ULL - 9));
      args[2] = asm_start_text(b, names, "rename");
      args[5] = asm_start_name(names, "to");
      args[6] = asm_file_path(w, out, stack, state[10], done);
      count = 7;
    }
  } else {
    uint32_t slot = asm_fd_slot(w, out, state[7], nr == 3 ? 0 : ASM_FILE, done);
    uint32_t field = asm_fd_field(b, slot, ASM_FD_HANDLE);
    uint32_t handle = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &field, 1);
    args[3] = asm_start_name(names, "fd");
    args[4] = asm_box_unsigned(b, handle);
    if (nr == 8) {
      return asm_file_seek(w, out, slot, args[4], state, done);
    } else if (nr == 217) {
      return asm_directory_read(w, out, stack, args[4], state, done);
    } else if (nr == 3) {
      uint32_t file =
          asm_compare(&u, 0, asm_region_word(b, slot, 0), asm_ir_const(b, ASM_FILE));
      uint32_t socket_kind =
          asm_compare(&u, 9, asm_region_word(b, slot, 0), asm_ir_const(b, ASM_UNIX));
      uint32_t op =
          asm_choose(b, ZX01_DYN, socket_kind, asm_start_text(b, names, "stream:close"),
                     asm_start_text(b, names, "sandbox:close"));
      args[2] = asm_choose(b, ZX01_DYN, file, asm_start_text(b, names, "fd:close"), op);
      uint32_t normal = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 5);
      args[3] = asm_start_name(names, "handle");
      uint32_t special = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 5);
      ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){slot, nil}, 2);
      if (out->pcm) {
        ir_memory(b, ZX01_STORE, ZX_STORE_I32,
                  (uint32_t[]){asm_pcm_width(b, out, state[7]), nil}, 2);
      }
      uint32_t request = asm_choose(b, ZX01_DYN, file, normal, special);
      asm_send_request(out, b, request, done);
      ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
      return ir_position(b, done);
    } else if (nr == 5) {
      args[2] = asm_start_text(b, names, "fd:fstat");
    } else if (nr == 74) {
      args[2] = asm_start_text(b, names, "fd:fsync");
    } else if (nr == 77) {
      field = asm_fd_field(b, slot, ASM_FD_FLAGS);
      uint32_t flags = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &field, 1);
      uint32_t access = asm_binary(&u, ZX01_BAND, flags, asm_ir_const(b, 3));
      uint32_t invalid = asm_literal(w, 0ULL - 22);
      uint32_t error = asm_choose(
          b, ZX01_I64, asm_compare(w, 8, state[6], asm_literal(w, 9007199254740991ULL)),
          asm_literal(w, 0ULL - 75), zero);
      error =
          asm_choose(b, ZX01_I64, asm_compare(w, 2, state[6], zero), invalid, error);
      error = asm_choose(b, ZX01_I64, asm_compare(&u, 0, access, nil), invalid, error);
      asm_file_check(b, asm_compare(w, 0, error, zero), done, error);
      args[2] = asm_start_text(b, names, "fd:ftruncate");
      args[5] = asm_start_name(names, "length");
      args[6] = asm_box_unsigned(b, state[6]);
      count = 7;
    } else {
      zx_error("invalid file operation");
    }
  }
  if (nr == 4 || nr == 5) {
    addr = asm_io_record(w, &out->data, stack, state[6], 144, 1);
    asm_file_check(b, asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX)), done,
                   asm_literal(w, 0ULL - 14));
  }
  uint32_t reply = asm_file_request(out, b, args, count, done);
  if (nr == 4 || nr == 5) {
    asm_file_stat(b, names, addr, reply);
    asm_flush_store(b, &out->data, addr);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
