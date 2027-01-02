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
                                    uint32_t done) {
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
  asm_file_check(b, asm_compare(&u, 1, port, asm_ir_const(b, 0)), done,
                 asm_literal(w, 0ULL - 22));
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
  asm_ipv4_request(w, out, stack, pos, n, args + 5, done);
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
    asm_ipv4_request(w, out, stack, state[8], state[9], args + 5, done);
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
#endif
