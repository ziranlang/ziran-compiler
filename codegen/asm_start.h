#ifndef ZIRAN_ASM_START_H
#define ZIRAN_ASM_START_H

/* Build the Linux guest frame entirely in the image. The host supplies
 * its normal process facts. No guest addresses escape to the provider. */
enum { ASM_START_BLOCKS = 13 };

static inline void asm_start_signatures(IrSignature *sig) {
  static const uint32_t pair[] = {ZX01_I32, ZX01_I32}, text = ZX01_DYN;
  sig[3] = (IrSignature){pair, 2};
  sig[7] = (IrSignature){&text, 1};
  sig[11] = (IrSignature){pair, 1};
}

static inline uint32_t asm_start_call(IrBuilder *b, uint32_t fn, uint32_t arg) {
  return ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_CALL, fn, arg}, 3);
}

static inline uint32_t asm_start_count(IrBuilder *b, uint32_t items) {
  uint32_t n = asm_start_call(b, asm_builtin(b, ZX_BUILTIN_LENGTH_OF), items);
  uint32_t length = ir_append(b, ZX01_UNBOX, ZX01_F64, &n, 1);
  return asm_truncate(b,
                      ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){5, length}, 2));
}

static inline uint32_t asm_start_get(IrBuilder *b, uint32_t items, uint32_t key) {
  return ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_GET, items, key}, 3);
}

static inline uint32_t asm_start_name(AsmStrings strings, const char *name) {
  uint16_t units[16];
  size_t n = strlen(name);
  if (n > sizeof units / sizeof *units) {
    zx_error("invalid process fact name");
  }
  for (size_t i = 0; i < n; i++) {
    units[i] = (unsigned char)name[i];
  }
  return strings.intern(strings.context, units, n);
}

static inline uint32_t asm_start_text(IrBuilder *b, AsmStrings strings,
                                      const char *name) {
  uint32_t id = asm_start_name(strings, name);
  uint32_t text = ir_append(b, ZX01_STRING, ZX01_TEXT, &id, 1);
  return ir_append(b, ZX01_BOX, ZX01_DYN, &text, 1);
}

static inline uint32_t asm_start_slot(const AsmWord *u, uint32_t base, uint32_t i,
                                      uint32_t argc) {
  IrBuilder *b = u->builder;
  uint32_t skip = asm_choose(b, ZX01_I32, asm_compare(u, 6, i, argc),
                             asm_ir_const(b, 8), asm_ir_const(b, 16));
  uint32_t offset = ir_arithmetic(b, ZX01_MUL, i, asm_ir_const(b, 8));
  return ir_arithmetic(b, ZX01_ADD, base, ir_arithmetic(b, ZX01_ADD, offset, skip));
}

/* Stage the frame at offset zero, then move it to the highest aligned
 * position and relocate only the pointer slots. Both vector terminators
 * and the upper halves of the guest words start zeroed. */
static inline uint32_t asm_start_stack(const AsmWord *w, AsmStrings strings,
                                       uint32_t stack) {
  IrBuilder *b = w->builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t fn = ir_host_bind(b, 2, asm_start_name(strings, "process"));
  fn = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t args = asm_start_call(b, fn, ir_append(b, ZX01_NULL, ZX01_DYN, NULL, 0));
  uint32_t fact = asm_start_name(strings, "fact"),
           name = asm_start_text(b, strings, "environment");
  uint32_t query =
      ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_OBJECT, fact, name}, 3);
  uint32_t env = asm_start_call(b, fn, query);
  uint32_t keys = asm_start_call(b, asm_builtin(b, ZX_BUILTIN_OWN_KEYS), env);
  uint32_t argc = asm_start_count(b, args), envc = asm_start_count(b, keys);
  uint32_t zero = asm_ir_const(b, 0), one = asm_ir_const(b, 1),
           limit = asm_ir_const(b, ASM_STACK_BYTES - 16);
  uint32_t count = ir_arithmetic(b, ZX01_ADD, argc, envc);
  uint32_t bound = asm_ir_const(b, (ASM_STACK_BYTES - 16 - 24) / 8);
  uint32_t largest =
      asm_choose(b, ZX01_I32, asm_compare(&u, 8, argc, envc), argc, envc);
  IrEdge fail = {1, 0, NULL};
  ir_transfer(b, asm_compare(&u, 7, largest, bound), (IrEdge){2, 0, NULL}, fail);
  ir_position(b, 1);
  asm_terminate(w, &(ZiranAsmStep64){.op = ZIRAN_ASM_ABORT}, NULL, stack);
  ir_position(b, 2);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){stack, argc}, 2);
  uint32_t header =
      ir_arithmetic(b, ZX01_ADD, asm_ir_const(b, 24),
                    ir_arithmetic(b, ZX01_MUL, count, asm_ir_const(b, 8)));
  ir_transfer(b, asm_compare(&u, 7, count, bound),
              (IrEdge){3, 2, (uint32_t[]){zero, header}}, fail);
  uint32_t i = ir_position(b, 3), pos = i + 1;
  ir_transfer(b, asm_compare(&u, 6, i, count), (IrEdge){4, 0, NULL},
              (IrEdge){10, 0, NULL});
  ir_position(b, 4);
  ir_transfer(b, asm_compare(&u, 6, i, argc), (IrEdge){5, 0, NULL},
              (IrEdge){6, 0, NULL});
  ir_position(b, 5);
  uint32_t arg = asm_start_get(b, args, asm_box_unsigned(b, i));
  ir_transfer(b, UINT32_MAX, (IrEdge){7, 1, &arg}, (IrEdge){0});
  ir_position(b, 6);
  uint32_t key =
      asm_start_get(b, keys, asm_box_unsigned(b, ir_arithmetic(b, ZX01_SUB, i, argc)));
  uint32_t value = asm_start_get(b, env, key), join = asm_builtin(b, ZX_BUILTIN_JOIN);
  uint32_t prefix = asm_invoke2(b, join, key, asm_start_text(b, strings, "="));
  uint32_t assignment = asm_invoke2(b, join, prefix, value);
  ir_transfer(b, UINT32_MAX, (IrEdge){7, 1, &assignment}, (IrEdge){0});
  uint32_t text = ir_position(b, 7);
  uint32_t data = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_UTF8, &text, 1);
  ir_transfer(b, asm_compare(&u, 1, data, zero), (IrEdge){8, 0, NULL}, fail);
  ir_position(b, 8);
  uint32_t length = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_LENGTH, &data, 1);
  uint32_t room = ir_arithmetic(b, ZX01_SUB, limit, pos);
  ir_transfer(b, asm_compare(&u, 6, length, room), (IrEdge){9, 0, NULL}, fail);
  ir_position(b, 9);
  uint32_t slot = asm_start_slot(&u, stack, i, argc),
           bytes = ir_arithmetic(b, ZX01_ADD, length, one);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){slot, pos}, 2);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY,
            (uint32_t[]){ir_arithmetic(b, ZX01_ADD, stack, pos), data, bytes}, 3);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &data, 1);
  uint32_t next[] = {ir_arithmetic(b, ZX01_ADD, i, one),
                     ir_arithmetic(b, ZX01_ADD, pos, bytes)};
  ir_transfer(b, UINT32_MAX, (IrEdge){3, 2, next}, (IrEdge){0});
  ir_position(b, 10);
  uint32_t space = ir_arithmetic(b, ZX01_SUB, asm_ir_const(b, ASM_STACK_BYTES), pos);
  uint32_t sp = asm_binary(&u, ZX01_BAND, space, asm_ir_const(b, ~15u));
  uint32_t base = ir_arithmetic(b, ZX01_ADD, stack, sp);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY, (uint32_t[]){base, stack, pos}, 3);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FILL, (uint32_t[]){stack, zero, sp}, 3);
  ir_transfer(b, UINT32_MAX, (IrEdge){11, 1, &zero}, (IrEdge){0});
  uint32_t j = ir_position(b, 11);
  ir_transfer(b, asm_compare(&u, 6, j, count), (IrEdge){12, 0, NULL},
              (IrEdge){13, 0, NULL});
  ir_position(b, 12);
  slot = asm_start_slot(&u, base, j, argc);
  uint32_t offset = ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &slot, 1);
  ir_memory(b, ZX01_STORE, ZX_STORE_I32,
            (uint32_t[]){slot, ir_arithmetic(b, ZX01_ADD, offset, sp)}, 2);
  uint32_t inc = ir_arithmetic(b, ZX01_ADD, j, one);
  ir_transfer(b, UINT32_MAX, (IrEdge){11, 1, &inc}, (IrEdge){0});
  ir_position(b, 13);
  return ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, sp}, 2);
}
#endif
