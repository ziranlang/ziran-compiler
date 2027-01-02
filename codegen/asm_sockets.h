#ifndef ZIRAN_ASM_SOCKETS_H
#define ZIRAN_ASM_SOCKETS_H

/* Stream handles are scoped to the owning process provider. Publish only
 * guest slot numbers, after validating the complete socket or pair. */
static inline uint32_t asm_socket_open(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                       const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmStrings names = out->strings;
  AsmWord u = {b, ZX01_I32, 32};
  int pair = nr == 53;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t family = state[7], type = state[6], protocol = state[2];
  uint32_t zero = asm_literal(w, 0), one = asm_literal(w, 1), two = asm_literal(w, 2);
  uint32_t local = asm_compare(w, 0, family, one),
           inet = asm_compare(w, 0, family, two);
  asm_file_check(b, pair ? local : asm_choose(b, ZX01_BOOL, local, local, inet), done,
                 asm_literal(w, 0ULL - 97));
  uint32_t mask = asm_choose(b, ZX01_I64, local, asm_literal(w, ~526336ULL),
                             asm_literal(w, ~2048ULL));
  uint32_t base = asm_binary(w, ZX01_BAND, type, mask);
  uint32_t stream = asm_compare(w, 0, base, one), udp = asm_compare(w, 0, base, two);
  uint32_t other = pair ? asm_compare(w, 0, base, asm_literal(w, 5))
                        : asm_choose(b, ZX01_BOOL, inet, udp, inet);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, stream, stream, other), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t expected =
      asm_choose(b, ZX01_I64, local, zero,
                 asm_choose(b, ZX01_I64, udp, asm_literal(w, 17), asm_literal(w, 6)));
  uint32_t automatic = asm_compare(w, 0, protocol, zero);
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, automatic, automatic,
                            asm_compare(w, 0, protocol, expected)),
                 done, asm_literal(w, 0ULL - 93));
  uint32_t dest = UINT32_MAX;
  if (pair) {
    dest = asm_io_record(w, &out->data, stack, state[10], 8, 1);
    asm_file_check(b, asm_compare(&u, 1, dest, asm_ir_const(b, UINT32_MAX)), done,
                   asm_literal(w, 0ULL - 14));
  }
  uint32_t slots[2], indices[2];
  indices[0] = asm_free_slot(w, out, done, slots);
  if (pair) {
    indices[1] = asm_free_from(w, out, done, slots + 1,
                               asm_binary(w, ZX01_ADD, indices[0], one));
  }
  uint32_t op =
      pair ? asm_start_text(b, names, "stream:pair")
           : asm_choose(b, ZX01_DYN, udp, asm_start_text(b, names, "stream:udp:open"),
                        asm_start_text(b, names, "stream:open"));
  uint32_t nonblock =
      asm_slice(w, asm_binary(w, ZX01_LSHR, type, asm_literal(w, 11)), 0, 1);
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     op,
                     asm_start_name(names, pair ? "type" : "family"),
                     asm_box_unsigned(b, pair ? base : family),
                     asm_start_name(names, "nonblock"),
                     asm_box_unsigned(b, nonblock)};
  uint32_t reply = asm_file_request(out, b, args, 7, done);
  uint32_t handles[2], valid = ir_constant(b, ZX01_BOOL, 1);
  for (unsigned i = 0; i < (pair ? 2u : 1u); i++) {
    handles[i] = asm_file_integer(b, pair ? asm_cpu_field(b, reply, i) : reply);
    valid = asm_choose(b, ZX01_BOOL, valid,
                       asm_compare(w, 6, handles[i], asm_literal(w, 64)), valid);
  }
  if (pair) {
    valid = asm_choose(b, ZX01_BOOL, valid, asm_compare(w, 1, handles[0], handles[1]),
                       valid);
  }
  asm_file_check(b, valid, done, asm_literal(w, 0ULL - 5));
  uint32_t flags = asm_truncate(b, type);
  if (!pair) {
    uint32_t kind = asm_choose(b, ZX01_I32, local, asm_ir_const(b, ASM_UNIX),
                               asm_choose(b, ZX01_I32, udp, asm_ir_const(b, ASM_UDP),
                                          asm_ir_const(b, ASM_TCP)));
    return asm_publish_file(w, slots[0], indices[0], handles[0], kind, flags, 0, done);
  }
  for (unsigned i = 0; i < 2; i++) {
    asm_set_descriptor(w, slots[i], handles[i], asm_ir_const(b, ASM_PAIR), flags, 0);
    uint32_t fd = asm_fd_field(b, asm_truncate(b, indices[i]), 3);
    ir_memory(b, ZX01_STORE, ZX_STORE_I32,
              (uint32_t[]){asm_fd_field(b, dest, 4 * i), fd}, 2);
  }
  asm_flush_store(b, &out->data, dest);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  return ir_position(b, done);
}

static inline void asm_tcp_require(const AsmWord *w, uint32_t slot, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  asm_file_check(
      b, asm_compare(&u, 0, asm_region_word(b, slot, 0), asm_ir_const(b, ASM_TCP)),
      done, asm_literal(w, 0ULL - 88));
}

static inline uint32_t asm_tcp_switch(const AsmWord *w, AsmOutput *out, uint32_t slot,
                                      uint32_t op, uint32_t enabled, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmStrings names = out->strings;
  uint32_t args[] = {ZX_OP_OBJECT,
                     asm_start_name(names, "file"),
                     op,
                     asm_start_name(names, "handle"),
                     asm_box_unsigned(b, asm_region_word(b, slot, ASM_FD_HANDLE)),
                     asm_start_name(names, "enabled"),
                     asm_box_unsigned(b, enabled)};
  return asm_file_integer(b, asm_file_request(out, b, args, 7, done));
}

static inline void asm_tcp_flags(const AsmWord *w, AsmOutput *out, uint32_t slot,
                                 const uint32_t *state, uint32_t done) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t kind = asm_region_word(b, slot, 0);
  uint32_t tcp = asm_compare(&u, 0, kind, asm_ir_const(b, ASM_TCP));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, tcp, tcp,
                            asm_compare(&u, 0, kind, asm_ir_const(b, ASM_UDP))),
                 done, asm_literal(w, 0ULL - 88));
  uint32_t get = asm_compare(w, 0, state[6], asm_literal(w, 3)),
           set = asm_compare(w, 0, state[6], asm_literal(w, 4));
  uint32_t bad = asm_binary(w, ZX01_BAND, state[2], asm_literal(w, ~2050ULL));
  uint32_t valid =
      asm_choose(b, ZX01_BOOL, set, asm_compare(w, 0, bad, asm_literal(w, 0)), set);
  asm_file_check(b, asm_choose(b, ZX01_BOOL, get, get, valid), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t op =
      asm_choose(b, ZX01_DYN, get, asm_start_text(b, out->strings, "stream:inet:getfl"),
                 asm_start_text(b, out->strings, "stream:inet:setfl"));
  uint32_t reply = asm_tcp_switch(
      w, out, slot, op,
      asm_slice(w, asm_binary(w, ZX01_LSHR, state[2], asm_literal(w, 11)), 0, 1), done);
  uint32_t flags = asm_choose(b, ZX01_I64, asm_compare(w, 0, reply, asm_literal(w, 1)),
                              asm_literal(w, 2050), asm_literal(w, 2));
  uint32_t result = asm_choose(b, ZX01_I64, get, flags, reply);
  result = asm_choose(
      b, ZX01_I64,
      asm_compare(w, 7, reply,
                  asm_choose(b, ZX01_I64, get, asm_literal(w, 1), asm_literal(w, 0))),
      result, asm_literal(w, 0ULL - 5));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
}

static inline uint32_t asm_tcp_option(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                      const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t done = b->next + asm_service_plan(54).blocks - 1;
  uint32_t slot = asm_fd_slot(w, out, state[7], 0, done);
  asm_tcp_require(w, slot, done);
  uint32_t diff =
      asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_XOR, state[6], asm_literal(w, 6)),
                 asm_binary(w, ZX01_XOR, state[2], asm_literal(w, 1)));
  uint32_t reuse =
      asm_binary(w, ZX01_BOR, asm_binary(w, ZX01_XOR, state[6], asm_literal(w, 1)),
                 asm_binary(w, ZX01_XOR, state[2], asm_literal(w, 2)));
  uint32_t nodelay = asm_compare(w, 0, diff, asm_literal(w, 0));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, nodelay, nodelay,
                            asm_compare(w, 0, reuse, asm_literal(w, 0))),
                 done, asm_literal(w, 0ULL - 92));
  asm_file_check(b, asm_compare(w, 0, state[8], asm_literal(w, 4)), done,
                 asm_literal(w, 0ULL - 22));
  uint32_t at = asm_io_record(w, &out->data, stack, state[10], 4, 0);
  asm_file_check(b, asm_compare(&u, 1, at, asm_ir_const(b, UINT32_MAX)), done,
                 asm_literal(w, 0ULL - 14));
  uint32_t enabled = asm_compare(&u, 1, asm_region_word(b, at, 0), asm_ir_const(b, 0));
  uint32_t result = asm_tcp_switch(
      w, out, slot,
      asm_choose(b, ZX01_DYN, nodelay,
                 asm_start_text(b, out->strings, "stream:tcp:nodelay"),
                 asm_start_text(b, out->strings, "stream:tcp:reuseaddr")),
      asm_choose(b, ZX01_I32, enabled, asm_ir_const(b, 1), asm_ir_const(b, 0)), done);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
