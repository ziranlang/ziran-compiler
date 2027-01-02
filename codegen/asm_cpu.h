#ifndef ZIRAN_ASM_CPU_H
#define ZIRAN_ASM_CPU_H
#include "../../zx/ops01.h"

static inline int asm_cpu_query(unsigned op) {
  return op == ZIRAN_ASM_CPUID || op == ZIRAN_ASM_XGETBV;
}

static inline uint32_t asm_box_unsigned(IrBuilder *b, uint32_t id) {
  uint32_t value = ir_append(b, ZX01_CONVERT, ZX01_F64, (uint32_t[]){4, id}, 2);
  return ir_append(b, ZX01_BOX, ZX01_DYN, &value, 1);
}

static inline uint32_t asm_cpu_field(IrBuilder *b, uint32_t result, unsigned index) {
  uint32_t key = asm_box_unsigned(b, asm_ir_const(b, index));
  return ir_append(b, ZX01_INTRINSIC, ZX01_DYN, (uint32_t[]){ZX_OP_GET, result, key},
                   3);
}

/* The provider returns [status, ...words] or [status, error]. Query once
 * before replacing any input register. The failure block throws the host
 * error, leaving the success path with unsigned 32-bit register values. */
static inline void asm_cpu(const AsmWord *w, uint32_t *state, uint32_t machine,
                           unsigned op, uint32_t stack) {
  IrBuilder *b = w->builder;
  int cpuid = op == ZIRAN_ASM_CPUID;
  uint32_t fn = ir_host_bind(b, 0, machine);
  uint32_t callable = ir_append(b, ZX01_BOX, ZX01_DYN, &fn, 1);
  uint32_t kind = asm_box_unsigned(b, asm_ir_const(b, cpuid ? 5 : 6));
  uint32_t ecx = asm_box_unsigned(b, asm_slice(w, state[1], 1, 32));
  uint32_t leaf = cpuid ? asm_box_unsigned(b, asm_slice(w, state[0], 0, 32)) : ecx;
  uint32_t result = ir_append(b, ZX01_INTRINSIC, ZX01_DYN,
                              (uint32_t[]){ZX_OP_CALL, callable, kind, leaf, ecx}, 5);
  uint32_t status = asm_cpu_field(b, result, 0);
  uint32_t number = ir_append(b, ZX01_UNBOX, ZX01_F64, &status, 1);
  uint32_t zero = ir_constant(b, ZX01_F64, 0);
  uint32_t ok = ir_append(b, ZX01_COMPARE, ZX01_BOOL, (uint32_t[]){0, number, zero}, 3);
  uint32_t error = b->next;
  ir_transfer(b, ok, (IrEdge){error + 1, 0, NULL}, (IrEdge){error, 0, NULL});
  ir_position(b, error);
  uint32_t reason = asm_cpu_field(b, result, 1);
  if (stack != UINT32_MAX) {
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
  }
  ir_append(b, ZX01_THROW, ZX01_VOID, &reason, 1);
  ir_position(b, error + 1);
  static const unsigned outputs[] = {0, 3, 1, 2};
  for (unsigned i = 0; i < (cpuid ? 4u : 2u); ++i) {
    uint32_t field = asm_cpu_field(b, result, i + 1);
    uint32_t word = ir_append(b, ZX01_UNBOX, ZX01_F64, &field, 1);
    state[cpuid ? outputs[i] : 2 * i] =
        ir_append(b, ZX01_CONVERT, w->type, (uint32_t[]){6, word}, 2);
  }
}
#endif
