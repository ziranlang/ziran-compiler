#ifndef ZIRAN_ASM_CHILDREN_H
#define ZIRAN_ASM_CHILDREN_H

enum { ASM_CHILD_BYTES = 64 * 4 };

static inline int asm_child_call(unsigned nr) {
  return nr == 57 || nr == 61 || nr == 62;
}

/* Return a private slot address, zero on miss. PID zero asks for a free
 * slot. Only the parent can retain its existing children after a fork. */
static inline void asm_child_function(AsmOutput *out) {
  uint32_t args[] = {ZX01_I32, ZX01_I32};
  IrSignature sig[] = {{args, 2}, {args, 1}, {0}, {0}, {0}};
  IrFunction *fn = out->functions.declare(out->functions.context, sig[0], ZX01_I32,
                                          &out->child_lookup);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I32, sig, 5), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t base = ir_position(b, 0), end = asm_fd_field(b, base, ASM_CHILD_BYTES);
  ir_transfer(b, UINT32_MAX, (IrEdge){1, 1, &base}, (IrEdge){0});
  uint32_t at = ir_position(b, 1);
  ir_transfer(b, asm_compare(&u, 1, at, end), (IrEdge){2, 0, NULL},
              (IrEdge){4, 0, NULL});
  ir_position(b, 2);
  uint32_t pid = asm_region_word(b, at, 0), next = asm_fd_field(b, at, 4);
  ir_transfer(b, asm_compare(&u, 0, pid, base + 1), (IrEdge){3, 0, NULL},
              (IrEdge){1, 1, &next});
  ir_position(b, 3);
  ir_return(b, at);
  ir_position(b, 4);
  ir_return(b, asm_ir_const(b, 0));
  fn->values = ir_finish(b);
  free(scratch.words);
}

static inline uint32_t asm_child_slot(IrBuilder *b, AsmOutput *out, uint32_t base,
                                      uint32_t pid) {
  return ir_append(b, ZX01_CALL, ZX01_I32, (uint32_t[]){out->child_lookup, base, pid},
                   3);
}

/* Child requests return an array beginning with a positive errno. */
static inline uint32_t asm_child_request(const AsmWord *w, AsmOutput *out,
                                         uint32_t *args, unsigned count,
                                         uint32_t done) {
  IrBuilder *b = w->builder;
  uint32_t fn = ir_host_bind(b, 2, out->service);
  uint32_t callable = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t request = ir_append(b, ZX01_INTRINSIC, ZX01_DYN, args, count);
  uint32_t reply = asm_start_call(b, callable, request);
  uint32_t array = asm_start_call(b, asm_builtin(b, ZX_BUILTIN_IS_ARRAY), reply);
  asm_file_check(b, ir_append(b, ZX01_UNBOX, ZX01_BOOL, &array, 1), done,
                 asm_literal(w, 0ULL - 38));
  uint32_t err = asm_file_integer(b, asm_cpu_field(b, reply, 0)),
           zero = asm_literal(w, 0);
  uint32_t negative =
      asm_choose(b, ZX01_I64, asm_compare(w, 2, err, zero), asm_literal(w, 0ULL - 5),
                 asm_binary(w, ZX01_SUB, zero, err));
  asm_file_check(b, asm_compare(w, 0, err, zero), done, negative);
  return reply;
}

static inline uint32_t asm_child_step(const AsmWord *w, AsmOutput *out, uint32_t stack,
                                      const uint32_t *state, unsigned nr) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  AsmStrings names = out->strings;
  uint32_t done = b->next + asm_service_plan(nr).blocks - 1;
  uint32_t base = asm_fd_field(b, out->files, ASM_FD_BYTES);
  uint32_t nil = asm_ir_const(b, 0), zero = asm_literal(w, 0);
  uint32_t pid = nr == 57 ? nil : asm_truncate(b, state[7]);
  uint32_t slot = asm_child_slot(b, out, base, pid);
  uint32_t owned = asm_compare(&u, 1, slot, nil);
  uint32_t args[7] = {ZX_OP_OBJECT, asm_start_name(names, "child")};
  if (nr == 57) {
    asm_file_check(b, owned, done, asm_literal(w, 0ULL - 11));
    args[2] = asm_start_text(b, names, "fork");
    uint32_t reply = asm_child_request(w, out, args, 3, done);
    uint32_t child = asm_file_integer(b, asm_cpu_field(b, reply, 1));
    asm_file_check(b, asm_compare(w, 7, child, asm_literal(w, INT32_MAX)), done,
                   asm_literal(w, 0ULL - 5));
    uint32_t at = b->next;
    ir_transfer(b, asm_compare(w, 0, child, zero), (IrEdge){at, 0, NULL},
                (IrEdge){at + 1, 0, NULL});
    ir_position(b, at);
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FILL,
              (uint32_t[]){base, nil, asm_ir_const(b, ASM_CHILD_BYTES)}, 3);
    ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
    ir_position(b, at + 1);
    ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){slot, asm_truncate(b, child)},
              2);
    ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &child}, (IrEdge){0});
  } else if (nr == 62) {
    uint32_t number = asm_truncate(b, state[6]);
    asm_file_check(b, asm_compare(&u, 7, number, asm_ir_const(b, 64)), done,
                   asm_literal(w, 0ULL - 22));
    asm_file_check(b,
                   asm_choose(b, ZX01_BOOL, asm_compare(&u, 2, nil, pid), owned,
                              ir_constant(b, ZX01_BOOL, 0)),
                   done, asm_literal(w, 0ULL - 3));
    args[2] = asm_start_text(b, names, "signal");
    args[3] = asm_start_name(names, "target");
    args[4] = asm_box_unsigned(b, pid);
    args[5] = asm_start_name(names, "signal");
    args[6] = asm_box_unsigned(b, number);
    asm_child_request(w, out, args, 7, done);
    ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &zero}, (IrEdge){0});
  } else {
    uint32_t options = asm_truncate(b, state[2]);
    uint32_t extra = asm_binary(&u, ZX01_BAND, options, asm_ir_const(b, ~11u));
    asm_file_check(b, asm_compare(&u, 0, extra, nil), done, asm_literal(w, 0ULL - 22));
    asm_file_check(b, asm_compare(&u, 1, pid, asm_ir_const(b, 0x80000000u)), done,
                   asm_literal(w, 0ULL - 3));
    uint32_t any = ir_constant(b, ZX01_BOOL, 1), missing = asm_literal(w, 0ULL - 10);
    asm_file_check(b,
                   asm_choose(b, ZX01_BOOL, asm_compare(&u, 2, nil, pid), owned, any),
                   done, missing);
    uint32_t status = asm_io_record(w, &out->data, stack, state[6], 4, 1);
    uint32_t usage = asm_io_record(w, &out->data, stack, state[10], 144, 1);
    uint32_t has_status = asm_compare(w, 1, state[6], zero),
             has_usage = asm_compare(w, 1, state[10], zero);
    uint32_t bad = asm_ir_const(b, UINT32_MAX);
    uint32_t valid =
        asm_choose(b, ZX01_BOOL, has_status, asm_compare(&u, 1, status, bad), any);
    uint32_t usage_ok =
        asm_choose(b, ZX01_BOOL, has_usage, asm_compare(&u, 1, usage, bad), any);
    asm_file_check(b, asm_choose(b, ZX01_BOOL, valid, usage_ok, valid), done,
                   asm_literal(w, 0ULL - 14));
    args[2] = asm_choose(b, ZX01_DYN, has_usage, asm_start_text(b, names, "wait4"),
                         asm_start_text(b, names, "waitpid"));
    args[3] = asm_start_name(names, "pid");
    uint32_t selector = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){3, pid}, 2);
    args[4] = ir_append(b, ZX01_BOX, ZX01_DYN, &selector, 1);
    args[5] = asm_start_name(names, "options");
    args[6] = asm_box_unsigned(b, options);
    uint32_t reply = asm_child_request(w, out, args, 7, done);
    uint32_t child = asm_numeric_field(b, reply, 1);
    asm_file_check(b, asm_compare(w, 2, zero, child), done, zero);
    uint32_t child_pid = asm_truncate(b, child);
    uint32_t found = asm_child_slot(b, out, base, child_pid);
    asm_file_check(b, asm_compare(&u, 1, found, nil), done, missing);
    uint32_t result = asm_truncate(b, asm_numeric_field(b, reply, 2));
    uint32_t term = asm_binary(&u, ZX01_BAND, result, asm_ir_const(b, 127));
    uint32_t keep = asm_compare(&u, 0, term, asm_ir_const(b, 127));
    ir_memory(b, ZX01_STORE, ZX_STORE_I32,
              (uint32_t[]){found, asm_choose(b, ZX01_I32, keep, child_pid, nil)}, 2);
    uint32_t at = b->next;
    ir_transfer(b, has_status, (IrEdge){at, 0, NULL}, (IrEdge){at + 1, 0, NULL});
    ir_position(b, at);
    /* Both outputs may span pages. Restage each just before writing it. */
    if (out->data.maps) {
      status = asm_io_record(w, &out->data, stack, state[6], 4, 1);
    }
    ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){status, result}, 2);
    asm_flush_store(b, &out->data, status);
    ir_transfer(b, UINT32_MAX, (IrEdge){at + 1, 0, NULL}, (IrEdge){0});
    ir_position(b, at + 1);
    ir_transfer(b, has_usage, (IrEdge){at + 2, 0, NULL}, (IrEdge){done, 1, &child});
    ir_position(b, at + 2);
    if (out->data.maps) {
      usage = asm_io_record(w, &out->data, stack, state[10], 144, 1);
    }
    uint32_t fields = asm_cpu_field(b, reply, 3);
    for (unsigned j = 0; j < 18; ++j) {
      uint32_t dest = asm_fd_field(b, usage, 8 * j);
      ir_memory(b, ZX01_STORE, ZX_STORE_I64,
                (uint32_t[]){dest, asm_numeric_field(b, fields, j + 1)}, 2);
    }
    asm_flush_store(b, &out->data, usage);
    ir_transfer(b, UINT32_MAX, (IrEdge){done, 1, &child}, (IrEdge){0});
  }
  return ir_position(b, done);
}
#endif
