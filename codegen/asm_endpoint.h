#ifndef ZIRAN_ASM_ENDPOINT_H
#define ZIRAN_ASM_ENDPOINT_H

/* sockaddr_in has a little-endian family followed by a network-order
 * port and address. Only the decoded numbers reach the process service. */
static inline uint32_t asm_network_number(const AsmWord *u, uint32_t addr,
                                          unsigned start, unsigned n) {
  IrBuilder *b = u->builder;
  uint32_t result = asm_ir_const(b, 0);
  for (unsigned i = 0; i < n; i++) {
    uint32_t at = asm_fd_field(b, addr, start + i);
    uint32_t byte = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &at, 1);
    result = asm_binary(u, ZX01_BOR,
                        asm_binary(u, ZX01_SHL, result, asm_ir_const(b, 8)), byte);
  }
  return result;
}

static inline void asm_ipv4_request(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                    uint32_t pos, uint32_t size, uint32_t *args,
                                    uint32_t done, int binding) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  asm_file_check(b, asm_compare(w, 0, size, asm_literal(w, 16)), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t at = asm_io_record(w, &out->data, stack, pos, 16, 0);
  asm_file_check(b, asm_compare(&u, 1, at, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t family = ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &at, 1);
  asm_file_check(b, asm_compare(&u, 0, family, asm_ir_const(b, 2)), done,
                 asm_literal(w, 0ULL - 97));
  uint32_t port = asm_network_number(&u, at, 2, 2);
  if (!binding) {
    asm_file_check(b, asm_compare(&u, 1, port, asm_ir_const(b, 0)), done,
                   asm_literal(w, 0ULL - 22));
  }
  args[0] = asm_start_name(out->strings, "address");
  args[1] = asm_box_unsigned(b, asm_network_number(&u, at, 4, 4));
  args[2] = asm_start_name(out->strings, "port");
  args[3] = asm_box_unsigned(b, port);
}

static inline uint32_t asm_connect(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                   const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(42).blocks - 1;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done),
           kind = asm_region_word(b, slot, 0);
  uint32_t local = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UNIX));
  uint32_t tcp = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_TCP));
  asm_file_check(b, asm_choose(b, ZX01_BOOL, local, local, tcp), done,
                 asm_literal(w, 0ULL - 88));
  uint32_t args[9] = {ZX_OP_OBJECT, asm_start_name(names, "file"), 0,
                      asm_start_name(names, "handle"),
                      asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE))};
  uint32_t path = b->next, pos = state[6], n = state[2];
  ir_transfer(b, local, (IrEdge){path, 0, NULL}, (IrEdge){path + 6, 0, NULL});
  ir_position(b, path);
  uint32_t size = asm_binary(w, ZX01_SUB, n, asm_literal(w, 3));
  asm_file_check(b, asm_compare(w, 7, size, asm_literal(w, 107)), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t addr = asm_io_region(w, &out->data, stack, pos, n, 0);
  addr = asm_mapped_address(b, &out->data, addr, pos, asm_truncate(b, n), 0);
  asm_file_check(b, asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t family = ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &addr, 1);
  asm_file_check(b, asm_compare(&u, 0, family, asm_ir_const(b, 1)), done,
                 asm_literal(w, 0ULL - 97));
  args[2] = asm_start_text(b, names, "stream:connect");
  args[5] = asm_start_name(names, "data");
  args[6] = ir_memory(
      b, ZX01_MEMORY, ZX_MEMORY_BYTES,
      (uint32_t[]){asm_fd_field(b, addr, 2), asm_fd_field(b, asm_truncate(b, size), 1)},
      2);
  uint32_t result = asm_file_integer(b, asm_file_request(out, b, args, 7, done));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  ir_position(b, path + 6);
  args[2] = asm_start_text(b, names, "stream:tcp:connect");
  asm_ipv4_request(w, out, stack, pos, n, args + 5, done, 0);
  result = asm_file_integer(b, asm_file_request(out, b, args, 9, done));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_datagram(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                    const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  int sending = nr == 44;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done),
           kind = asm_region_word(b, slot, 0);
  asm_file_check(b, asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UDP)), done,
                 asm_literal(w, 0ULL - 88));
  uint32_t flags = state[10], n = state[2], pos = state[6], zero = asm_literal(w, 0),
           limit = asm_literal(w, 65507);
  if (!sending) {
    flags = asm_binary(w, ZX01_BOR, flags, asm_binary(w, ZX01_BOR, state[8], state[9]));
  }
  asm_file_check(b, asm_compare(w, 0, flags, zero), done, asm_literal(w, 0ULL - 38));
  uint32_t args[11] = {ZX_OP_OBJECT, asm_start_name(names, "file"),
                       asm_start_text(b, names, "stream:udp:sendto"),
                       asm_start_name(names, "handle"),
                       asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE))};
  if (sending) {
    asm_ipv4_request(w, out, stack, state[8], state[9], args + 5, done, 0);
    asm_file_check(b, asm_compare(w, 7, n, limit), done, asm_literal(w, 0ULL - 90));
  }
  uint32_t addr = asm_io_address(w, &out->data, stack, pos, n, !sending);
  uint32_t empty = asm_compare(w, 0, n, zero);
  uint32_t valid = asm_compare(&u, 1, addr, asm_ir_const(b, UINT32_MAX));
  valid = asm_choose(b, ZX01_BOOL, valid,
                     asm_compare(w, 7, n, asm_literal(w, UINT32_MAX)), valid);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, empty, empty, valid), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t result;
  if (sending) {
    args[9] = asm_start_name(names, "data");
    args[10] = asm_stream_bytes(w, &out->data, pos, addr, n, UINT32_MAX, done, 1);
    result = asm_file_integer(b, asm_file_request(out, b, args, 11, done));
    asm_file_check(b, asm_compare(w, 0, result, n), done, asm_literal(w, 0ULL - 5));
  } else {
    uint32_t count = asm_choose(b, ZX01_I64, asm_compare(w, 6, n, limit), n, limit);
    result = asm_stream_request(w, out, slot, pos, addr, count, done, 0);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}

/* Validate both outputs before accepting a connection. A null peer on
 * accept ignores the length pointer. A short buffer gets the leading bytes
 * of sockaddr_in and the full record size in its length field. */
static inline uint32_t asm_endpoint_output(const AsmWord *w, AsmOutput *out,
                                           uint32_t stack, const uint32_t *state,
                                           uint32_t *args, uint32_t done,
                                           int accepting) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  const AsmMemory *m = &out->data;
  uint32_t pos = state[6], length = state[2], zero = asm_literal(w, 0),
           fault = asm_literal(w, 0ULL - 14), bad = asm_ir_const(b, UINT32_MAX);
  uint32_t skip =
      accepting ? asm_compare(w, 0, pos, zero) : ir_constant(b, ZX01_BOOL, 0);
  uint32_t tmp = asm_fd_field(
      b, out->files, out->file_bytes - 16 - (out->polling ? ASM_POLL_BYTES : 0));
  uint32_t at = asm_io_record(w, m, stack, length, 4, 0);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 1, at, bad)),
                 done, fault);
  uint32_t cap = asm_region_word(b, asm_choose(b, ZX01_I32, skip, tmp, at), 0);
  at = asm_io_record(w, m, stack, length, 4, 1);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 1, at, bad)),
                 done, fault);
  asm_file_check(
      b,
      asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 5, cap, asm_ir_const(b, 0))),
      done, asm_literal(w, 0ULL - 22));
  uint32_t size = asm_ir_const(b, 16),
           n = asm_choose(b, ZX01_I32, asm_compare(&u, 6, cap, size), cap, size);
  uint32_t empty =
      asm_choose(b, ZX01_BOOL, skip, skip, asm_compare(&u, 0, n, asm_ir_const(b, 0)));
  uint32_t width = asm_choose(b, ZX01_I32, empty, asm_ir_const(b, 1), n);
  uint32_t bytes = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, width}, 2);
  uint32_t dest = asm_io_region(w, m, stack, pos, bytes, 1);
  dest = asm_mapped_address(b, m, dest, pos, width, 1);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, empty, empty, asm_compare(&u, 1, dest, bad)),
                 done, fault);
  uint32_t slot = 0, index = 0, handle = 0;
  if (accepting) {
    index = asm_free_slot(w, out, done, &slot);
  }
  uint32_t reply = asm_file_request(out, b, args, 5, done);
  uint32_t value = asm_file_integer(b, accepting ? asm_cpu_field(b, reply, 1) : reply);
  uint32_t valid = asm_compare(w, 6, value, asm_literal(w, 1ULL << 48));
  if (accepting) {
    handle = asm_file_integer(b, asm_cpu_field(b, reply, 0));
    valid = asm_choose(b, ZX01_BOOL, valid,
                       asm_compare(w, 6, handle, asm_literal(w, 64)), valid);
  }
  asm_file_check(b, valid, done, asm_literal(w, 0ULL - 5));
  uint32_t copy = b->next;
  ir_transfer(b, empty, (IrEdge){copy + 1, 0, NULL}, (IrEdge){copy, 0, NULL});
  ir_position(b, copy);
  uint32_t port = asm_swap_bytes(&u, asm_truncate(b, value), 16);
  uint32_t address = asm_swap_bytes(
      &u, asm_truncate(b, asm_binary(w, ZX01_LSHR, value, asm_literal(w, 16))), 32);
  ir_memory(b, ZX01_STORE, ZX_STORE_I16, (uint32_t[]){tmp, asm_ir_const(b, 2)}, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I16, (uint32_t[]){asm_fd_field(b, tmp, 2), port},
            2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){asm_fd_field(b, tmp, 4), address},
            2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){asm_fd_field(b, tmp, 8), zero},
            2);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY, (uint32_t[]){dest, tmp, n}, 3);
  asm_flush_store(b, m, dest);
  ir_transfer(b, UINT32_MAX, (IrEdge){copy + 1, 0, NULL}, (IrEdge){0});
  ir_position(b, copy + 1);
  at = asm_io_record(w, m, stack, length, 4, 1);
  at = asm_choose(b, ZX01_I32, skip, tmp, at);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){at, size}, 2);
  asm_flush_store(b, m, at);
  if (accepting) {
    return asm_publish_file(w, slot, index, handle, asm_ir_const(b, ASM_TCP),
                            asm_ir_const(b, 1), 0, done);
  }
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_endpoint(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                    const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done),
           kind = asm_region_word(b, slot, 0);
  uint32_t ok = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_TCP));
  if (nr == 48) {
    ok = asm_compare(&u, 9, kind, asm_ir_const(b, ASM_UNIX));
  }
  if (nr == 49 || nr == 51) {
    ok = asm_choose(b, ZX01_BOOL, ok, ok,
                    asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UDP)));
  }
  asm_file_check(b, ok, done, asm_literal(w, 0ULL - 88));
  const char *op = nr == 43   ? "stream:endpoint:accept"
                   : nr == 48 ? "stream:endpoint:shutdown"
                   : nr == 49 ? "stream:endpoint:bind"
                   : nr == 50 ? "stream:endpoint:listen"
                              : "stream:endpoint:name";
  uint32_t args[9] = {ZX_OP_OBJECT, asm_start_name(names, "file"),
                      asm_start_text(b, names, op), asm_start_name(names, "handle"),
                      asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE))};
  if (nr == 43 || nr == 51) {
    return asm_endpoint_output(w, out, stack, state, args, done, nr == 43);
  }
  if (nr == 49) {
    asm_ipv4_request(w, out, stack, state[6], state[2], args + 5, done, 1);
  } else {
    args[5] = asm_start_name(names, nr == 48 ? "how" : "backlog");
    args[6] = asm_box_unsigned(b, asm_truncate(b, state[6]));
  }
  uint32_t result =
      asm_file_integer(b, asm_file_request(out, b, args, nr == 49 ? 9 : 7, done));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
