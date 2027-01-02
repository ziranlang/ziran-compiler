#ifndef ZIRAN_ASM_IR_H
#define ZIRAN_ASM_IR_H
#include "ir_builder.h"
#include "../../../modules/asm/ziran_asm.h"

static inline uint32_t asm_ir_const(void *b, uint32_t bits) {
  return ir_constant(b, ZX01_I32, bits);
}

static inline uint32_t asm_ir_add(void *b, uint32_t x, uint32_t y) {
  return ir_arithmetic(b, ZX01_ADD, x, y);
}

static inline uint32_t asm_ir_sub(void *b, uint32_t x, uint32_t y) {
  return ir_arithmetic(b, ZX01_SUB, x, y);
}

static inline int asm_ir_ret(void *b, uint32_t value) {
  ir_return(b, value);
  return 1;
}

/* Explicit direct producer for a scalar main. Publish only a sealed body.
 * Layout and allocation follow the same rules as compiler-generated bodies. */
static inline int asm_ir_scalar(const char *source, size_t length, int intel,
                                IrWords *body, IrWords *types, uint32_t *values,
                                char *error, size_t capacity) {
  IrSignature entry = {0};
  IrBuilder builder = ir_begin(body, types, ZX01_I32, &entry, 1);
  ir_position(&builder, 0);
  ZiranAsmIr sink = {&builder, asm_ir_const, asm_ir_add, asm_ir_sub, asm_ir_ret};
  if (!ziran_asm_ir_x86_64(source, length, intel, &sink, error, capacity)) {
    body->size = types->size = *values = 0;
    return 0;
  }
  *values = ir_finish(&builder);
  return 1;
}
#endif
