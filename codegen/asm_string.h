#ifndef ZIRAN_ASM_STRING_H
#define ZIRAN_ASM_STRING_H

enum { ASM_DIRECTION_SLOT = 34 };

static inline int asm_string_op(unsigned op) {
  return op == ZIRAN_ASM_MOVS || op == ZIRAN_ASM_STOS || op == ZIRAN_ASM_LODS;
}

static inline uint64_t asm_string_address(unsigned reg, unsigned address) {
  return ((uint64_t)address << 56) | (UINT64_C(1) << 48) | ((uint64_t)(reg + 1) << 32);
}

/* Loop parameters carry RCX and the two changing registers. For STOS
 * the accumulator stays invariant, for LODS it replaces the destination
 * pointer. The header dominates the exit, including the zero-count path. */
static inline void asm_string(const AsmWord *w, const AsmMemory *m, uint32_t *state,
                              uint32_t stack, const ZiranAsmStep64 *s) {
  IrBuilder *b = w->builder;
  int load = s->op == ZIRAN_ASM_LODS, store = s->op == ZIRAN_ASM_STOS;
  unsigned address = s->operand, bytes = s->width / 8;
  unsigned first = store ? 7 : 6, second = load ? 0 : 7;
  unsigned n = store ? 2 : 3;
  uint32_t pos = asm_literal(w, bytes), neg = asm_literal(w, UINT64_C(0) - bytes);
  uint32_t step = ir_append(b, ZX01_SELECT, w->type,
                            (uint32_t[]){state[ASM_DIRECTION_SLOT], neg, pos}, 3);
  uint32_t loop = b->next, params = 0;
  if (s->condition) {
    uint32_t initial[] = {state[1], state[first], state[second]};
    ir_transfer(b, UINT32_MAX, (IrEdge){loop, n, initial}, (IrEdge){0});
    params = ir_position(b, loop);
    state[1] = asm_slice(w, params, 0, address);
    state[first] = params + 1;
    if (!store) {
      state[second] = params + 2;
    }
    uint32_t more = asm_compare(w, 1, state[1], asm_literal(w, 0));
    ir_transfer(b, more, (IrEdge){loop + 1, 0, NULL}, (IrEdge){loop + 2, 0, NULL});
    ir_position(b, loop + 1);
  }
  /* Never batch overlapping moves. Each iteration must observe the bytes
   * stored by the previous iteration, in the selected direction. */
  AsmLocked unlocked = {0};
  if (!store) {
    ZiranAsmStep64 read = {.op = ZIRAN_ASM_LOAD,
                           .reg = load ? 0 : ZIRAN_ASM_TEMP,
                           .width = s->width,
                           .operand = asm_string_address(6, address)};
    asm_memory_step(w, m, state, stack, &read, &unlocked, UINT32_MAX);
  }
  if (!load) {
    ZiranAsmStep64 write = {.op = ZIRAN_ASM_STORE,
                            .reg = store ? 0 : ZIRAN_ASM_TEMP,
                            .width = s->width,
                            .operand = asm_string_address(7, address)};
    asm_memory_step(w, m, state, stack, &write, &unlocked, UINT32_MAX);
  }
  for (unsigned reg = store ? 7 : 6; reg <= (load ? 6u : 7u); ++reg) {
    state[reg] = asm_slice(w, asm_binary(w, ZX01_ADD, state[reg], step), 0, address);
  }
  if (s->condition) {
    uint32_t count = asm_binary(w, ZX01_SUB, state[1], asm_literal(w, 1));
    uint32_t next[] = {count, state[first], state[second]};
    ir_transfer(b, UINT32_MAX, (IrEdge){loop, n, next}, (IrEdge){0});
    ir_position(b, loop + 2);
    state[1] = params;
    state[first] = params + 1;
    if (!store) {
      state[second] = params + 2;
    }
  }
}
#endif
