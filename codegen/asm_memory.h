#ifndef ZIRAN_ASM_MEMORY_H
#define ZIRAN_ASM_MEMORY_H

/* Guest offsets stay in the 64-bit register domain until the complete
 * byte span has been checked. ZX linear memory uses 32-bit addresses. */
enum { ASM_STACK_BYTES = 32768 };

typedef struct {
  void *context;
  uint32_t (*intern)(void *, const uint16_t *, uint32_t);
} AsmStrings;

/* The owning module reserves stable function slots. Each generated body
 * has its own builder scratch so emitting it cannot invalidate caller IDs. */
typedef struct {
  void *context;
  IrFunction *(*declare)(void *, IrSignature, uint32_t, uint32_t *);
} AsmFunctions;

typedef struct {
  const ZiranAsmSection *sections;
  size_t count;
  uint32_t *bases;
  uint32_t table, slots, stack, lookup;
  AsmFunctions functions;
  uint32_t directory_bytes, directory, unmap, reserve, page, access, flush;
  int maps, protections, needs_unmap;
  uint32_t protect, span;
  int streams;
} AsmMemory;

/* A padded, sorted directory permits a fixed-depth search without branches.
 * Entries contain guest base, private offset, readable and writable lengths. */
typedef struct {
  uint32_t base, offset, size, writable;
} AsmRegion;

static inline int asm_region_order(const void *a, const void *b) {
  uint32_t x = ((const AsmRegion *)a)->base, y = ((const AsmRegion *)b)->base;
  return (x > y) - (x < y);
}

static inline void asm_region_table(IrBuilder *b, AsmMemory *m, AsmStrings strings,
                                    uint32_t stack, uint32_t offset) {
  AsmRegion *rows = calloc(m->count, sizeof *rows);
  uint16_t *packed = calloc(m->slots, 8 * sizeof *packed);
  if (!rows || !packed) {
    zx_error("cannot allocate assembly region table");
  }
  uint32_t at = ASM_STACK_BYTES;
  for (size_t i = 0; i < m->count; i++) {
    const ZiranAsmSection *s = m->sections + i;
    rows[i] = (AsmRegion){s->base, at, s->size, s->writable ? s->size : 0};
    at += (s->size + 1u) & ~1u;
  }
  qsort(rows, m->count, sizeof *rows, asm_region_order);
  for (uint32_t i = 0; i < m->slots; i++) {
    AsmRegion r = rows[i < m->count ? i : m->count - 1];
    uint32_t values[] = {r.base, r.offset, r.size, r.writable};
    for (unsigned j = 0; j < 4; j++) {
      packed[8 * i + 2 * j] = (uint16_t)values[j];
      packed[8 * i + 2 * j + 1] = values[j] >> 16;
    }
  }
  free(rows);
  uint32_t id = strings.intern(strings.context, packed, m->slots * 8);
  free(packed);
  uint32_t text = ir_append(b, ZX01_STRING, ZX01_TEXT, &id, 1);
  uint32_t data = ir_append(b, ZX01_BOX, ZX01_DYN, &text, 1);
  m->stack = stack;
  m->table = ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, offset));
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_UNIT_DATA,
            (uint32_t[]){m->table, data, asm_ir_const(b, m->slots * 8)}, 3);
}

static inline void asm_region_function(AsmMemory *m);

/* Pack adjacent bytes into the existing ZX string table. Guest section
 * addresses retain their alignment gaps. The private allocation only needs
 * one padding byte per odd-sized initializer, inaccessible to the guest. */
static inline uint32_t asm_allocate(IrBuilder *b, AsmMemory *m, AsmStrings strings,
                                    uint64_t extra, uint32_t *tail) {
  uint64_t size = ASM_STACK_BYTES;
  for (size_t i = 0; i < m->count; i++) {
    size += (m->sections[i].size + 1ULL) & ~1ULL;
  }
  if (m->count >= 16) {
    if (m->count > UINT32_MAX / 16) {
      zx_error("too many assembly regions");
    }
    m->slots = 1;
    while (m->slots < m->count) {
      m->slots *= 2;
    }
    size += 16ULL * m->slots;
  }
  size += m->directory_bytes;
  if (size > UINT32_MAX || extra > UINT32_MAX - size) {
    zx_error("assembly static storage too large");
  }
  if (tail) {
    *tail = size;
  }
  uint32_t bytes = asm_ir_const(b, size + extra), one = asm_ir_const(b, 1);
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
  if (m->slots) {
    asm_region_table(b, m, strings, stack, offset);
    asm_region_function(m);
  }
  if (m->directory_bytes) {
    m->directory =
        ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, size - m->directory_bytes));
  }
  return stack;
}

static inline uint32_t asm_truncate(IrBuilder *b, uint32_t value) {
  return ir_append(b, ZX01_CONVERT, ZX01_I32, (uint32_t[]){0, value}, 2);
}

static inline uint32_t asm_effective(const AsmWord *w, const uint32_t *state,
                                     uint64_t descriptor, uint32_t field) {
  int base = ziran_asm_base(descriptor), index = ziran_asm_index(descriptor);
  uint64_t displacement = (uint32_t)descriptor;
  if (displacement >> 31) {
    displacement |= UINT64_MAX << 32;
  }
  uint32_t at = field == UINT32_MAX ? asm_literal(w, displacement) : field;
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

static inline uint32_t asm_region_word(IrBuilder *b, uint32_t row, unsigned offset) {
  uint32_t field =
      offset ? ir_arithmetic(b, ZX01_ADD, row, asm_ir_const(b, offset)) : row;
  return ir_memory(b, ZX01_LOAD, ZX_LOAD_I32, &field, 1);
}

/* Only the comparison used for table traversal may discard the high word.
 * Validate the full guest offset and span before selecting a private address. */
static inline void asm_region_function(AsmMemory *m) {
  uint32_t params[] = {ZX01_I32, ZX01_I32, ZX01_I64, ZX01_I64, ZX01_I32, ZX01_I32};
  IrSignature entry = {params, 6};
  IrFunction *fn =
      m->functions.declare(m->functions.context, entry, ZX01_I64, &m->lookup);
  IrWords types = {0};
  IrBuilder builder = ir_begin(&fn->body, &types, ZX01_I64, &entry, 1), *b = &builder;
  uint32_t row = ir_position(b, 0), stack = row + 1, pos = row + 2, count = row + 3,
           length_field = row + 4, addr = row + 5;
  AsmWord word = {b, ZX01_I64, 64};
  const AsmWord *w = &word;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t key = asm_truncate(b, pos);
  for (uint32_t step = m->slots / 2; step; step /= 2) {
    uint32_t next = ir_arithmetic(b, ZX01_ADD, row, asm_ir_const(b, 16 * step));
    uint32_t take = asm_compare(&u, 7, asm_region_word(b, next, 0), key);
    row = ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){take, next, row}, 3);
  }
  uint32_t base = ir_append(b, ZX01_CONVERT, ZX01_I64,
                            (uint32_t[]){2, asm_region_word(b, row, 0)}, 2);
  uint32_t field = ir_arithmetic(b, ZX01_ADD, row, length_field);
  uint32_t size = ir_append(b, ZX01_CONVERT, ZX01_I64,
                            (uint32_t[]){2, asm_region_word(b, field, 0)}, 2);
  uint32_t delta = asm_binary(w, ZX01_SUB, pos, base);
  uint32_t left = asm_binary(w, ZX01_SUB, size, delta);
  uint32_t inside = asm_compare(w, 6, delta, size);
  uint32_t valid = ir_append(b, ZX01_SELECT, ZX01_BOOL,
                             (uint32_t[]){inside, asm_compare(w, 7, count, left),
                                          ir_constant(b, ZX01_BOOL, 0)},
                             3);
  uint32_t offset =
      ir_arithmetic(b, ZX01_ADD, asm_region_word(b, row, 4), asm_truncate(b, delta));
  uint32_t at = ir_arithmetic(b, ZX01_ADD, stack, offset);
  uint32_t low = ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){valid, at, addr}, 3);
  uint32_t high = ir_append(b, ZX01_SELECT, ZX01_I64,
                            (uint32_t[]){valid, left, asm_literal(w, 0)}, 3);
  uint32_t address = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, low}, 2);
  ir_return(b, asm_binary(w, ZX01_BOR, address,
                          asm_binary(w, ZX01_SHL, high, asm_literal(w, 32))));
  fn->values = ir_finish(b);
  free(types.words);
}

/* The low word includes the caller's checked stack address on a miss.
 * A zero high word leaves the caller's stack path limit intact. */
static inline uint32_t asm_region_lookup(const AsmWord *w, const AsmMemory *m,
                                         uint32_t addr, uint32_t pos, uint32_t count,
                                         int store, uint32_t *room) {
  IrBuilder *b = w->builder;
  uint32_t result = ir_append(b, ZX01_CALL, ZX01_I64,
                              (uint32_t[]){m->lookup, m->table, m->stack, pos, count,
                                           asm_ir_const(b, store ? 12 : 8), addr},
                              7);
  if (room) {
    uint32_t left = asm_binary(w, ZX01_LSHR, result, asm_literal(w, 32));
    uint32_t found = asm_compare(w, 1, left, asm_literal(w, 0));
    *room = ir_append(b, ZX01_SELECT, ZX01_I64, (uint32_t[]){found, left, *room}, 3);
  }
  return asm_truncate(b, result);
}

static inline uint32_t asm_translate_static_regions(const AsmWord *w,
                                                    const AsmMemory *m, uint32_t addr,
                                                    uint32_t offset, unsigned width,
                                                    int store) {
  IrBuilder *b = w->builder;
  if (m->slots) {
    return asm_region_lookup(w, m, addr, offset, asm_literal(w, width / 8), store,
                             NULL);
  }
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

/* Split accesses share one staging slot. Consume or flush the result before
 * asking for another split span. Callers bound bytes to one page. */
static inline uint32_t asm_mapped_address(IrBuilder *b, const AsmMemory *m,
                                          uint32_t addr, uint32_t offset,
                                          uint32_t bytes, int store) {
  if (!m->maps) {
    return addr;
  }
  return ir_append(b, ZX01_CALL, ZX01_I32,
                   (uint32_t[]){m->access, m->directory, addr, offset, bytes,
                                asm_ir_const(b, store ? 2 : 1)},
                   6);
}

static inline uint32_t asm_translate(const AsmWord *w, const AsmMemory *m,
                                     uint32_t addr, uint32_t offset, unsigned width,
                                     int store) {
  addr = asm_translate_static_regions(w, m, addr, offset, width, store);
  if (!m->maps) {
    return addr;
  }
  return asm_mapped_address(w->builder, m, addr, offset,
                            asm_ir_const(w->builder, width / 8), store);
}

/* An aligned eight-byte stack slot cannot span mapped pages. */
static inline uint32_t asm_stack_slot(const AsmWord *w, const AsmMemory *m,
                                      uint32_t stack, uint32_t offset, int store) {
  uint32_t addr = asm_stack_address(w, stack, offset, 64, !m->maps);
  if (!m->maps) {
    return addr;
  }
  IrBuilder *b = w->builder;
  uint32_t aligned = asm_compare(
      w, 0, asm_binary(w, ZX01_BAND, offset, asm_literal(w, 7)), asm_literal(w, 0));
  offset = ir_append(b, ZX01_SELECT, ZX01_I64,
                     (uint32_t[]){aligned, offset, asm_literal(w, UINT64_MAX)}, 3);
  addr = ir_append(b, ZX01_SELECT, ZX01_I32,
                   (uint32_t[]){aligned, addr, asm_ir_const(b, UINT32_MAX)}, 3);
  return asm_mapped_address(b, m, addr, offset, asm_ir_const(b, 8), store);
}

static inline void asm_flush_store(IrBuilder *b, const AsmMemory *m, uint32_t addr) {
  if (m->maps) {
    ir_append(b, ZX01_CALL, ZX01_I32, (uint32_t[]){m->flush, m->directory, addr}, 3);
  }
}

/* Static RIP-relative accesses already have an exact guest offset. Resolve
 * once while building the graph instead of emitting a test per section. */
static inline uint32_t asm_static_offset(const AsmMemory *m, uint64_t descriptor,
                                         unsigned bytes, int store) {
  uint32_t at = (uint32_t)descriptor;
  if (ziran_asm_address_bits(descriptor) == 64 && at > INT32_MAX) {
    return UINT32_MAX;
  }
  if (at <= ASM_STACK_BYTES - bytes) {
    return at;
  }
  uint64_t offset = ASM_STACK_BYTES;
  for (size_t i = 0; i < m->count; ++i) {
    const ZiranAsmSection *section = m->sections + i;
    if (at >= section->base && section->size >= bytes &&
        at - section->base <= section->size - bytes) {
      if (store && !section->writable) {
        break;
      }
      offset += at - section->base;
      return offset < UINT32_MAX ? (uint32_t)offset : UINT32_MAX;
    }
    offset += (section->size + 1ULL) & ~1ULL;
  }
  return UINT32_MAX;
}

static inline uint32_t asm_static_address(IrBuilder *b, const AsmMemory *m,
                                          uint32_t stack, uint64_t descriptor,
                                          unsigned bytes, int store) {
  uint32_t at = asm_static_offset(m, descriptor, bytes, store);
  if (at == UINT32_MAX) {
    return asm_ir_const(b, UINT32_MAX);
  }
  return ir_arithmetic(b, ZX01_ADD, stack, asm_ir_const(b, at));
}

/* ZX allocates private linear memory for this invocation. No other thread
 * observes it. Keep a locked pair in one block and use the same checked,
 * writable address for both operations, even when a register aliases it. */
typedef struct {
  const ZiranAsmStep64 *load;
  uint32_t block, address;
} AsmLocked;

static inline void asm_memory_step(const AsmWord *w, const AsmMemory *m,
                                   uint32_t *state, uint32_t stack,
                                   const ZiranAsmStep64 *s, AsmLocked *locked,
                                   uint32_t immediate) {
  IrBuilder *b = w->builder;
  unsigned reg = asm_slot(s->reg & 31), width = s->width;
  int push = s->op == ZIRAN_ASM_PUSH, pop = s->op == ZIRAN_ASM_POP;
  int atomic = (s->op == ZIRAN_ASM_LOAD || s->op == ZIRAN_ASM_STORE) &&
               s->condition == ZIRAN_ASM_LOCKED;
  int store = s->op == ZIRAN_ASM_STORE;
  int bit_string =
      (store || s->op == ZIRAN_ASM_LOAD) && (s->condition & ZIRAN_ASM_BIT_STRING);
  uint32_t offset = 0, addr;
  if (atomic && store && !locked->load) {
    zx_error("unpaired locked store");
  }
  if (locked->load) {
    if (!atomic || !store || locked->block != b->next || locked->load->width != width ||
        locked->load->operand != s->operand) {
      zx_error("invalid locked memory pair");
    }
    addr = locked->address;
    locked->load = NULL;
  } else if (!push && !pop && !bit_string && s->op != ZIRAN_ASM_LEA &&
             ziran_asm_base(s->operand) < 0 && ziran_asm_index(s->operand) < 0) {
    if (immediate == UINT32_MAX) {
      addr = asm_static_address(b, m, stack, s->operand, width / 8, store || atomic);
    } else {
      /* Compact rows carry a checked allocation offset. Keep an invalid
       * row invalid even when the allocation base is nonzero. */
      AsmWord small = {b, ZX01_I32, 32};
      uint32_t at = asm_truncate(b, immediate), bad = asm_ir_const(b, UINT32_MAX);
      uint32_t valid = asm_compare(&small, 1, at, bad);
      uint32_t ptr = ir_arithmetic(b, ZX01_ADD, stack, at);
      addr = ir_append(b, ZX01_SELECT, ZX01_I32, (uint32_t[]){valid, ptr, bad}, 3);
    }
  } else {
    offset = push || pop ? state[4] : asm_effective(w, state, s->operand, immediate);
    if (bit_string) {
      /* The index is signed at operand width. Clear its in-word bits
       * before dividing by eight, including for negative offsets. */
      uint32_t index = asm_slice(w, state[s->condition & 15], 0, width);
      uint32_t sign = asm_literal(w, UINT64_C(1) << (width - 1));
      index = asm_binary(w, ZX01_SUB, asm_binary(w, ZX01_XOR, index, sign), sign);
      index = asm_binary(w, ZX01_BAND, index, asm_literal(w, ~(uint64_t)(width - 1)));
      index = asm_binary(w, ZX01_ASHR, index, asm_literal(w, 3));
      offset = asm_slice(w, asm_binary(w, ZX01_ADD, offset, index), 0,
                         ziran_asm_address_bits(s->operand));
    }
    if (s->op == ZIRAN_ASM_LEA) {
      state[reg] =
          asm_merge(w, state[reg], asm_slice(w, offset, 0, width), s->reg, width);
      return;
    }
    if (push) {
      offset = asm_binary(w, ZX01_SUB, offset, asm_literal(w, 8));
    }
    if (push || pop) {
      addr = asm_stack_slot(w, m, stack, offset, push);
    } else {
      addr = asm_stack_address(w, stack, offset, width, 0);
      addr = asm_translate(w, m, addr, offset, width, store || atomic);
    }
  }
  if (atomic && !store) {
    *locked = (AsmLocked){s, b->next, addr};
  }
  if (push || s->op == ZIRAN_ASM_STORE) {
    uint32_t value = push && immediate != UINT32_MAX ? immediate
                     : s->reg & ZIRAN_ASM_IMMEDIATE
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
    if (!push && width > 8) {
      asm_flush_store(b, m, addr);
    }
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
