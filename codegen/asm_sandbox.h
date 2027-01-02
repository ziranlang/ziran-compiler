#ifndef ZIRAN_ASM_SANDBOX_H
#define ZIRAN_ASM_SANDBOX_H

/* Only the self-restrictions provided by the process service are exposed.
 * Marshal the complete filter into a private byte view before the call. */
static inline uint32_t asm_restrict(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                    const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t zero = asm_literal(w, 0), invalid = asm_literal(w, 0ULL - 22);
  uint32_t args[5] = {ZX_OP_OBJECT, asm_start_name(names, "file")};
  unsigned count = 3;
  if (nr == 157) {
    uint32_t diff = asm_binary(w, ZX01_XOR, state[7], asm_literal(w, 38));
    diff = asm_binary(w, ZX01_BOR, diff,
                      asm_binary(w, ZX01_XOR, state[6], asm_literal(w, 1)));
    diff = asm_binary(w, ZX01_BOR, diff, asm_binary(w, ZX01_BOR, state[2], state[10]));
    diff = asm_binary(w, ZX01_BOR, diff, state[8]);
    asm_file_check(b, asm_compare(w, 0, diff, zero), done, invalid);
    args[2] = asm_start_text(b, names, "sandbox:no-new-privs");
  } else if (nr == 272) {
    asm_file_check(b, asm_compare(w, 0, state[7], asm_literal(w, 0x50000000)), done,
                   invalid);
    args[2] = asm_start_text(b, names, "sandbox:unshare");
  } else {
    uint32_t diff = asm_binary(w, ZX01_BOR, state[6],
                               asm_binary(w, ZX01_XOR, state[7], asm_literal(w, 1)));
    asm_file_check(b, asm_compare(w, 0, diff, zero), done, invalid);
    uint32_t bad = asm_ir_const(b, UINT32_MAX), fault = asm_literal(w, 0ULL - 14);
    uint32_t header =
        asm_io_address(w, &out->data, stack, state[2], asm_literal(w, 16), 0);
    asm_file_check(b, asm_compare(&u, 1, header, bad), done, fault);
    uint32_t n = ir_memory(b, ZX01_LOAD, ZX_LOAD_U16, &header, 1);
    uint32_t last = asm_binary(&u, ZX01_SUB, n, asm_ir_const(b, 1));
    asm_file_check(b, asm_compare(&u, 6, last, asm_ir_const(b, 4096)), done, invalid);
    uint32_t at = asm_fd_field(b, header, 8);
    uint32_t pos = ir_memory(b, ZX01_LOAD, ZX_LOAD_I64, &at, 1);
    uint32_t size = asm_binary(&u, ZX01_SHL, n, asm_ir_const(b, 3));
    uint32_t length = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, size}, 2);
    uint32_t data = asm_io_address(w, &out->data, stack, pos, length, 0);
    asm_file_check(b, asm_compare(&u, 1, data, bad), done, fault);
    args[2] = asm_start_text(b, names, "sandbox:filter");
    args[3] = asm_start_name(names, "data");
    args[4] = asm_byte_view(b, asm_box_unsigned(b, length));
    asm_file_copy(w, data, args[4], length, 1);
    count = 5;
  }
  uint32_t result = asm_file_integer(b, asm_file_request(out, b, args, count, done));
  ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &result}, (IrEdge){0});
  return ir_position(b, done);
}
#endif
