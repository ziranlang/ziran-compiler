#ifndef ZIRAN_ASM_MEMORY_H
#define ZIRAN_ASM_MEMORY_H

/* Guest offsets stay in the 64-bit register domain until the complete
 * byte span has been checked. ZX linear memory uses 32-bit addresses. */
enum { ASM_STACK_BYTES = 32768 };

typedef struct {
  void *context;
  uint32_t (*intern)(void *, const uint16_t *, uint32_t);
} AsmStrings;

typedef struct {
  const ZiranAsmSection *sections;
  size_t count;
  uint32_t *bases;
} AsmMemory;

/* Pack adjacent bytes into the existing ZX string table. Guest section
 * addresses retain their alignment gaps. The private allocation only needs
 * one padding byte per odd-sized initializer, inaccessible to the guest. */
static inline uint32_t asm_allocate(IrBuilder *b, AsmMemory *m, AsmStrings strings) {
  uint64_t size = ASM_STACK_BYTES;
  for (size_t i = 0; i < m->count; i++) {
    size += (m->sections[i].size + 1u) & ~1u;
  }
  if (size > UINT32_MAX) {
    zx_error("assembly static storage too large");
  }
  uint32_t bytes = asm_ir_const(b, size), one = asm_ir_const(b, 1);
  uint32_t stack =
      ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED, (uint32_t[]){one, bytes}, 2);
  uint32_t offset = ASM_STACK_BYTES;
  for (size_t i = 0; i < m->count; i++) {
    const ZiranAsmSection *s = m->sections + i;
    uint32_t base = ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, offset));
    m->bases[i] = base;
    uint32_t count = (s->size + 1) / 2;
    offset += 2 * count;
    if (!s->bytes) {
      continue;
    }
    uint16_t *units = malloc(count * sizeof *units);
    if (!units) {
      zx_error("cannot pack assembly section");
    }
    for (uint32_t j = 0; j < count; ++j) {
      uint32_t k = 2 * j;
      units[j] = s->bytes[k] | ((k + 1 < s->size ? s->bytes[k + 1] : 0) << 8);
    }
    uint32_t id = strings.intern(strings.context, units, count);
    free(units);
    uint32_t text = ir_append(b, ZX01_STRING, ZX01_TEXT, &id, 1);
    uint32_t data = ir_append(b, ZX01_BOX, ZX01_DYN, &text, 1);
    uint32_t capacity = asm_ir_const(b, count);
    ir_memory(b, ZX01_MEMORY, ZX_MEMORY_UNIT_DATA, (uint32_t[]){base, data, capacity},
              3);
  }
  return stack;
}

static inline uint32_t asm_truncate(IrBuilder *b, uint32_t value) {
  return ir_append(b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, value}, 2);
}

static inline uint32_t asm_effective(const AsmWord *w, const uint32_t *state,
                                     uint64_t descriptor) {
  int base = ziran_asm_base(descriptor), index = ziran_asm_index(descriptor);
  uint64_t displacement = (uint32_t)descriptor;
  if (displacement >> 31) {
    displacement |= UINT64_MAX << 32;
  }
  uint32_t at = asm_literal(w, displacement);
  if (base >= 0) {
    at = asm_binary(w, ZX01_ADD, at, state[base]);
  }
  if (index >= 0) {
    unsigned scale = ziran_asm_scale(descriptor);
    uint32_t offset = state[index];
    if (scale != 1) {
      offset = asm_binary(w, ZX01_MUL, offset, asm_literal(w, scale));
    }
    at = asm_binary(w, ZX01_ADD, at, offset);
  }
  return asm_slice(w, at, 0, ziran_asm_address_bits(descriptor));
}

static inline uint32_t asm_stack_address(const AsmWord *w, uint32_t stack,
                                         uint32_t offset, unsigned width, int aligned) {
  IrBuilder *b = w->builder;
  uint32_t limit = asm_literal(w, ASM_STACK_BYTES - width / 8);
  uint32_t valid = asm_compare(w, 7, offset, limit);
  uint32_t addr = ir_arithmetic(b, ZX01_ADD, stack, asm_truncate(b, offset));
  /* UINT32_MAX is outside the accessible ZX memory range. The load/store
   * itself retains the trap, including when a load result is unused. */
  uint32_t invalid = asm_ir_const(b, UINT32_MAX);
  if (aligned) {
    uint32_t low = asm_binary(w, ZX01_BAND, offset, asm_literal(w, 7));
    uint32_t ok = asm_compare(w, 0, low, asm_literal(w, 0));
    addr = ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){ok, addr, invalid}, 3);
  }
  return ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){valid, addr, invalid}, 3);
}

static inline uint32_t asm_translate(const AsmWord *w, const AsmMemory *m,
                                     uint32_t addr, uint32_t offset, unsigned width,
                                     int store) {
  IrBuilder *b = w->builder;
  for (size_t i = 0; i < m->count; i++) {
    const ZiranAsmSection *s = m->sections + i;
    if ((store && !s->writable) || s->size < width / 8) {
      continue;
    }
    uint32_t delta = asm_binary(w, ZX01_SUB, offset, asm_literal(w, s->base));
    uint32_t valid = asm_compare(w, 7, delta, asm_literal(w, s->size - width / 8));
    uint32_t at = ir_arithmetic(b, ZX01_ADD, m->bases[i], asm_truncate(b, delta));
    addr = ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){valid, at, addr}, 3);
  }
  return addr;
}

static inline void asm_memory_step(const AsmWord *w, const AsmMemory *m,
                                   uint32_t *state, uint32_t stack,
                                   const ZiranAsmStep64 *s) {
  IrBuilder *b = w->builder;
  unsigned reg = asm_slot(s->reg & 31), width = s->width;
  int push = s->op == ZIRAN_ASM_PUSH, pop = s->op == ZIRAN_ASM_POP;
  uint32_t offset = push || pop ? state[4] : asm_effective(w, state, s->operand);
  if (s->op == ZIRAN_ASM_LEA) {
    state[reg] =
        asm_merge(w, state[reg], asm_slice(w, offset, 0, width), s->reg, width);
    return;
  }
  if (push) {
    offset = asm_binary(w, ZX01_SUB, offset, asm_literal(w, 8));
  }
  uint32_t addr = asm_stack_address(w, stack, offset, width, push || pop);
  if (!push && !pop) {
    addr = asm_translate(w, m, addr, offset, width, s->op == ZIRAN_ASM_STORE);
  }
  if (push || s->op == ZIRAN_ASM_STORE) {
    uint32_t value = s->reg & ZIRAN_ASM_IMMEDIATE
                         ? asm_literal(w, s->operand)
                         : asm_slice(w, state[reg], s->reg, width);
    unsigned kind = width == 8    ? ZX_STORE_I8
                    : width == 16 ? ZX_STORE_I16
                    : width == 32 ? ZX_STORE_I32
                                  : ZX_STORE_I64;
    if (width < 64) {
      value = asm_truncate(b, value);
    }
    ir_memory(b, ZX01_STORE, kind, (uint32_t[]){addr, value}, 2);
    if (push) {
      state[4] = offset;
    }
  } else {
    unsigned kind = width == 8    ? ZX_LOAD_U8
                    : width == 16 ? ZX_LOAD_U16
                    : width == 32 ? ZX_LOAD_I32
                                  : ZX_LOAD_I64;
    uint32_t value = ir_memory(b, ZX01_LOAD, kind, &addr, 1);
    if (width < 64) {
      value = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, value}, 2);
    }
    /* POP RSP replaces the incremented pointer with the loaded value. */
    if (pop) {
      state[4] = asm_binary(w, ZX01_ADD, offset, asm_literal(w, 8));
    }
    state[reg] = asm_merge(w, state[reg], value, s->reg, width);
  }
}
#endif
