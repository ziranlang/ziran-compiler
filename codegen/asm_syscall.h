#ifndef ZIRAN_ASM_SYSCALL_H
#define ZIRAN_ASM_SYSCALL_H
#include "asm_entropy.h"
#include "asm_endpoint.h"
#include "asm_poll.h"
#include "asm_message.h"
#include "asm_pcm.h"
#include "asm_sandbox.h"

static inline uint32_t asm_yield(const AsmWord *w, uint32_t scheduler) {
  IrBuilder *b = w->builder;
  uint32_t fn = ir_host_bind(b, 0, scheduler);
  uint32_t call = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t zero = asm_box_unsigned(b, asm_ir_const(b, 0));
  uint32_t args[] = {ZX_OP_CALL, call, asm_box_unsigned(b, asm_ir_const(b, 5)), zero,
                     zero};
  uint32_t result = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 5);
  return asm_binary(w, ZX01_SUB, asm_literal(w, 0), asm_numeric_field(b, result, 0));
}

/* Read the entire request before sleeping. A remaining-time pointer is
 * relevant only on EINTR, and may alias the original timespec. */
static inline uint32_t asm_sleep(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                 const uint32_t *state) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t done = b->next + 4;
  uint32_t bad = asm_ir_const(b, UINT32_MAX), fault = asm_literal(w, 0ULL - 14);
  uint32_t request = asm_io_record(w, &out->data, stack, state[7], 16, 0);
  asm_file_check(b, asm_compare(&u, 1, request, bad), done, fault);
  uint32_t second = asm_fd_field(b, request, 8), zero = asm_literal(w, 0);
  uint32_t secs = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &request, 1);
  uint32_t nanos = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &second, 1);
  uint32_t valid = asm_choose(b, ZX01_BOOL, asm_compare(w, 5, secs, zero),
                              asm_compare(w, 6, nanos, asm_literal(w, 1000000000)),
                              ir_constant(b, ZX01_BOOL, 0));
  asm_file_check(b, valid, done, asm_literal(w, 0ULL - 22));
  uint32_t fn = ir_host_bind(b, 0, out->clock);
  uint32_t call = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t args[] = {ZX_OP_CALL,
                     call,
                     asm_box_unsigned(b, asm_ir_const(b, 6)),
                     asm_box_unsigned(b, asm_ir_const(b, 1)),
                     asm_box_unsigned(b, secs),
                     asm_box_unsigned(b, nanos)};
  uint32_t result = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, 6);
  uint32_t error = asm_binary(w, ZX01_SUB, zero, asm_numeric_field(b, result, 0));
  uint32_t interrupted = asm_compare(w, 0, error, asm_literal(w, 0ULL - 4));
  asm_file_check(b,
                 asm_choose(b, ZX01_BOOL, interrupted,
                            asm_compare(w, 1, state[6], zero), interrupted),
                 done, error);
  uint32_t remaining = asm_io_record(w, &out->data, stack, state[6], 16, 1);
  asm_file_check(b, asm_compare(&u, 1, remaining, bad), done, fault);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64,
            (uint32_t[]){remaining, asm_numeric_field(b, result, 1)}, 2);
  ir_memory(
      b, ZX01_STORE, ZX_STORE_I64,
      (uint32_t[]){asm_fd_field(b, remaining, 8), asm_numeric_field(b, result, 2)}, 2);
  asm_flush_store(b, &out->data, remaining);
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &error}, (IrEdge){0});
  return ir_position(b, done);
}

static inline uint32_t asm_syscall(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                   const uint32_t *state, const ZiranAsmStep64 *s) {
  unsigned nr = asm_number(s);
  switch (nr) {
  case 7:
    return asm_poll(w, out, stack, state);
  case 9:
    return ir_append(w->builder, ZX01_CALL, ZX01_I64,
                     (uint32_t[]){out->data.reserve, out->data.directory, state[6],
                                  state[2], state[10], state[9]},
                     6);
  case 10:
    return ir_append(w->builder, ZX01_CALL, ZX01_I64,
                     (uint32_t[]){out->data.protect, out->data.directory, state[7],
                                  state[6], state[2]},
                     5);
  case 11:
    return ir_append(
        w->builder, ZX01_CALL, ZX01_I64,
        (uint32_t[]){out->data.unmap, out->data.directory, state[7], state[6]}, 4);
  case 16:
    return asm_pcm(w, out, stack, state);
  case 24:
    return asm_yield(w, out->scheduler);
  case 35:
    return asm_sleep(w, out, stack, state);
  case 39:
    return asm_pid(w, out->identity);
  case 41:
  case 53:
    return asm_socket_open(w, out, stack, state, nr);
  case 42:
    return asm_connect(w, out, stack, state);
  case 43:
  case 48:
  case 49:
  case 50:
  case 51:
    return asm_endpoint(w, out, stack, state, nr);
  case 44:
  case 45:
    return asm_datagram(w, out, stack, state, nr);
  case 46:
  case 47:
    return asm_message(w, out, stack, state, nr);
  case 54:
    return asm_tcp_option(w, out, stack, state);
  case 444:
  case 445:
  case 446:
    return asm_landlock(w, out, stack, state, nr);
  case 157:
  case 272:
  case 317:
    return asm_restrict(w, out, stack, state, nr);
  case 318:
    return asm_entropy(w, out, stack, state);
  case 228:
    return asm_clock_read(w, &out->data, stack, out->clock, state);
  default:
    if (asm_child_call(nr)) {
      return asm_child_step(w, out, stack, state, nr);
    }
    if (asm_console(s)) {
      return asm_console_io(w, &out->data, stack, s, state);
    }
    return asm_file_step(w, out, stack, state, s);
  }
}
#endif
