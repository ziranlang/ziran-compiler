#ifndef ZIRAN_ASM_ROWS_H
#define ZIRAN_ASM_ROWS_H

/* Shape IDs select local regions of the generated function. Only fields
 * removed from the key are read from the private, little-endian row table. */
typedef struct {
  ZiranAsmStep64 step;
  unsigned flags, registers, bytes;
} AsmKey;

typedef struct {
  uint32_t first, count, block, length;
  /* Keep the normalized first step once per distinct shape. Its register
   * and literal widths also describe every row that uses the shape. */
  AsmKey key;
} AsmShape;

typedef struct {
  AsmShape *shape;
  uint32_t count, size, branch, returns;
  uint16_t *units;
} AsmRows;

static inline int asm_vector_access(const ZiranAsmStep64 *s) {
  if (s->op != ZIRAN_ASM_XMM && s->op != ZIRAN_ASM_YMM) {
    return 0;
  }
  unsigned kind = s->condition & ZIRAN_XMM_KIND;
  return kind == ZIRAN_XMM_LOAD || kind == ZIRAN_XMM_STORE;
}

static inline int asm_has_displacement(const ZiranAsmStep64 *s) {
  return (s->op >= ZIRAN_ASM_LOAD && s->op <= ZIRAN_ASM_LEA) || asm_vector_access(s);
}

static inline int asm_fixed_access(const ZiranAsmStep64 *s) {
  return (s->op == ZIRAN_ASM_LOAD || s->op == ZIRAN_ASM_STORE) &&
         !(s->condition & ZIRAN_ASM_BIT_STRING) && ziran_asm_base(s->operand) < 0 &&
         ziran_asm_index(s->operand) < 0;
}

static inline AsmKey asm_key(const ZiranAsmStep64 *s, const AsmPoint *p, int group) {
  AsmKey key = {.step = *s};
  unsigned op = s->op;
  if ((op >= ZIRAN_ASM_ADD && op <= ZIRAN_ASM_TEST) || asm_is_shift(op) ||
      asm_is_rotate(op) || op == ZIRAN_ASM_IMUL || op == ZIRAN_ASM_PRODUCT ||
      op == ZIRAN_ASM_DIV || op == ZIRAN_ASM_NEG || op == ZIRAN_ASM_CARRY ||
      op == ZIRAN_ASM_BT || op == ZIRAN_ASM_SCAN ||
      (op == ZIRAN_ASM_XMM && (s->condition & ZIRAN_XMM_KIND) == ZIRAN_XMM_COMPARE)) {
    key.flags = p[1].live >> 16;
  }
  if (op == ZIRAN_ASM_SYSCALL && !asm_terminates(s)) {
    key.flags = p[1].live & asm_bit(11);
  }
  if (group) {
    return key;
  }
  int literal = s->reg & ZIRAN_ASM_IMMEDIATE;
  if (op <= ZIRAN_ASM_TEST || op == ZIRAN_ASM_IMUL || op == ZIRAN_ASM_PUSH) {
    if (op != ZIRAN_ASM_PUSH && (s->reg & 31) < 16 && (literal || s->operand < 16)) {
      key.registers = 1;
      key.step.reg = literal;
      if (!literal) {
        key.step.operand = 1;
      }
    }
    /* A memory operand can arrive in the scratch register on either
     * side. Only the other operand needs a runtime register number. */
    if (!literal && op != ZIRAN_ASM_PUSH) {
      if (s->reg < 16 && s->operand == ZIRAN_ASM_TEMP) {
        key.registers = 1;
        key.step.reg = 0;
      } else if (s->reg == ZIRAN_ASM_TEMP && s->operand < 16) {
        key.registers = 1;
        key.step.operand = 1;
      }
    }
    if (literal) {
      uint64_t value = s->operand & asm_mask(s->width);
      key.bytes = value < 2 ? 0 : value <= UINT16_MAX ? 2 : value <= UINT32_MAX ? 4 : 8;
      key.step.operand = key.bytes ? 0 : value;
    }
    if (op == ZIRAN_ASM_PUSH && !literal && (s->reg & 31) < 16) {
      key.registers = 1;
      key.step.reg = 0;
    }
    return key;
  }
  /* RCX observes the return PC. Keep that per-site value in the row so
   * the service call and its error paths are emitted only once. */
  if (op == ZIRAN_ASM_SYSCALL) {
    key.step.operand &= UINT64_MAX << 32;
    key.bytes = asm_terminates(s) ? 0 : 4;
    if (!asm_console(s)) {
      key.step.reg = 255;
    }
    return key;
  }
  if (op == ZIRAN_ASM_JUMP) {
    key.step.operand &= UINT64_MAX << 32;
    if (s->condition == ZIRAN_ASM_TARGET_EQ || s->condition == ZIRAN_ASM_TARGET_ABOVE) {
      key.step.operand = 0;
      key.bytes = 4;
    }
    return key;
  }
  /* Resolve fixed addresses while packing the rows. Bit strings still
   * need their signed register index at run time. */
  if (asm_fixed_access(s)) {
    key.bytes = 4;
    key.step.operand &= UINT64_MAX << 32;
  } else if (asm_has_displacement(s) &&
             (op == ZIRAN_ASM_LEA || ziran_asm_base(s->operand) >= 0 ||
              ziran_asm_index(s->operand) >= 0)) {
    uint32_t disp = s->operand;
    if (disp) {
      key.bytes = disp <= INT16_MAX || disp >= UINT32_MAX - INT16_MAX ? 2 : 4;
      key.step.operand &= UINT64_MAX << 32;
    }
  }
  /* Bind data, base and index to distinct slots in the template. Read
   * every input before writing the result so aliases need no extra shape.
   * Keep high-byte, bit-string and locked operands in their original form. */
  if (asm_has_displacement(s) && !(s->condition & ZIRAN_ASM_BIT_STRING) &&
      (asm_vector_access(s) || s->reg < 16 || s->reg == ZIRAN_ASM_TEMP ||
       s->reg == ZIRAN_ASM_SAVED)) {
    int base = ziran_asm_base(s->operand), index = ziran_asm_index(s->operand);
    if (base >= 0 || index >= 0) {
      key.registers = index >= 0 ? 2 : 1;
      if (s->reg < 16) {
        key.step.reg = 0;
      }
      key.step.operand &= ~(UINT64_C(65535) << 32);
      if (base >= 0) {
        key.step.operand |= UINT64_C(2) << 32;
      }
      if (index >= 0) {
        key.step.operand |= UINT64_C(3) << 40;
      }
    }
  }
  if (op >= ZIRAN_ASM_LOAD && op <= ZIRAN_ASM_LEA) {
    return key;
  }
  /* XMM register pairs use the same operand byte as integer pairs. Keep
   * shuffle controls in the key and leave synthetic registers explicit. */
  if (op == ZIRAN_ASM_XMM && !asm_vector_access(s) && s->reg < 16 &&
      (s->operand & 255) < 16 &&
      (s->condition & ZIRAN_XMM_KIND) != ZIRAN_XMM_EXTENDED) {
    key.registers = 1;
    key.step.reg = 0;
    key.step.operand =
        (s->operand & ~UINT64_C(255)) | ((s->condition & ZIRAN_XMM_GPR) ? 1 : 0);
  }
  /* Only parameterize explicit operands. CL shifts and double shifts
   * retain their implicit or additional register in the key. */
  if ((s->reg & 31) < 16 &&
      (op == ZIRAN_ASM_NEG || op == ZIRAN_ASM_NOT || op == ZIRAN_ASM_BSWAP ||
       op == ZIRAN_ASM_SET || (op == ZIRAN_ASM_POP && s->reg != 4) ||
       (literal && (asm_is_rotate(op) ||
                    (asm_is_shift(op) && !(s->condition & ZIRAN_ASM_DOUBLE_SHIFT)))))) {
    key.registers = 1;
    key.step.reg = literal;
  }
  if (op == ZIRAN_ASM_CMOV && s->reg < 16 && s->operand < 16) {
    key.registers = 1;
    key.step.reg = 0;
    key.step.operand = 1;
  }
  return key;
}

static inline int asm_same_key(const AsmKey *a, const AsmKey *b) {
  return a->step.op == b->step.op && a->step.reg == b->step.reg &&
         a->step.width == b->step.width && a->step.condition == b->step.condition &&
         a->step.operand == b->step.operand && a->flags == b->flags &&
         a->registers == b->registers && a->bytes == b->bytes;
}

static inline uint32_t asm_key_hash(const AsmKey *k) {
  uint64_t h = k->step.operand ^ ((uint64_t)k->step.op << 56) ^
               ((uint64_t)k->step.reg << 48) ^ ((uint64_t)k->step.width << 40) ^
               ((uint64_t)k->step.condition << 32) ^ (k->flags << 8) ^
               (k->registers << 4) ^ k->bytes;
  h = (h ^ (h >> 33)) * UINT64_C(0xff51afd7ed558ccd);
  return h ^ (h >> 32);
}

static inline unsigned asm_tag_size(uint32_t id) {
  return id < 255 ? 1 : 3;
}

static inline void asm_row_field(uint16_t *units, uint32_t *at, uint64_t v,
                                 unsigned bytes) {
  for (unsigned j = 0; j < bytes; j++) {
    uint32_t i = (*at)++;
    units[i / 2] |= (uint16_t)((v & 255) << ((i & 1) * 8));
    v >>= 8;
  }
}

/* Give the 255 shortest tags to the most frequent templates. Ties use
 * source order so the emitted bytes do not depend on the sort algorithm.
 * The block field is available as a use counter until graph layout. */
static inline int asm_rank_shape(const void *left, const void *right) {
  const AsmShape *a = left, *b = right;
  if (a->block != b->block) {
    return a->block > b->block ? -1 : 1;
  }
  return (a->first > b->first) - (a->first < b->first);
}

/* A compare and its sole flag consumer share one row when no other
 * edge can enter at the jump and neither successor observes the flags. */
static inline int asm_compare_branch(const ZiranAsmStep64 *s, const AsmPoint *p,
                                     size_t i, size_t n) {
  if ((s[i].op != ZIRAN_ASM_CMP && s[i].op != ZIRAN_ASM_TEST) || i + 2 >= n ||
      p[i + 1].leader || s[i + 1].op != ZIRAN_ASM_JUMP || s[i + 1].condition >= 16) {
    return 0;
  }
  uint32_t target = s[i + 1].operand;
  return !((p[i + 2].live | p[target].live) >> 16);
}

static inline int asm_fused(const ZiranAsmStep64 *s, AsmShape a) {
  return a.count == 2 && s[a.first + 1].op == ZIRAN_ASM_JUMP;
}

/* The predecessor lists are dead after liveness. Reuse incoming for the
 * shape ID and block for the byte offset, retaining the source index. */
static inline AsmRows asm_rows(const ZiranAsmStep64 *s, size_t n, AsmPoint *p,
                               const AsmMemory *memory, const uint32_t *continuations) {
  size_t limit = n < 65536 ? n : 65536, capacity = 2;
  while (capacity < 2 * limit) {
    capacity *= 2;
  }
  uint32_t *map = calloc(capacity, sizeof *map);
  AsmRows rows = {.shape = calloc(limit, sizeof *rows.shape), .branch = 3};
  if (!map || !rows.shape) {
    zx_error("cannot allocate assembly shapes");
  }
  uint64_t size = 0;
  size_t dispatch = 0, end = 0;
  uint32_t calls = 0;
  for (size_t i = 0; i < n;) {
    if (!p[i].reached) {
      i++;
      continue;
    }
    /* If liveness forced a plain graph into compact layout, recover the
     * targets from its dispatch leaves. Otherwise use the original table. */
    if (s[i].op == ZIRAN_ASM_JUMP && s[i].condition == ASM_POP_TOKEN) {
      calls = s[i].operand >> 32;
      if (!calls || (continuations ? calls > n : 2ULL * calls > n - i)) {
        zx_error("invalid assembly return table");
      }
      if (continuations) {
        dispatch = 1;
        end = calls + 1;
      } else {
        dispatch = i + 1;
        end = i + 2ULL * calls;
        for (size_t j = dispatch; j < end; j++) {
          p[j].reached = 0;
        }
      }
    }
    uint32_t count = asm_compare_branch(s, p, i, n) ? 2 : 1;
    /* The expanded direct call pushes its continuation and branches.
     * Keep the two actions in one scheduling quantum and one dispatch. */
    if (s[i].op == ZIRAN_ASM_PUSH && (s[i].reg & ZIRAN_ASM_IMMEDIATE) && i + 1 < n &&
        !p[i + 1].leader && s[i + 1].op == ZIRAN_ASM_JUMP && s[i + 1].condition == 16) {
      count = 2;
    }
    if (s[i].op == ZIRAN_ASM_LOAD && s[i].condition == ZIRAN_ASM_LOCKED) {
      for (;;) {
        size_t j = i + count;
        if (j >= n || !p[j].reached || p[j].leader || !asm_falls(s + j) ||
            s[j].op == ZIRAN_ASM_JUMP) {
          zx_error("broken locked assembly group");
        }
        count++;
        if (s[j].op == ZIRAN_ASM_STORE) {
          break;
        }
      }
    }
    int locked = count > 1 && s[i].op == ZIRAN_ASM_LOAD;
    AsmKey key = asm_key(s + i, p + i, locked);
    uint32_t hash = asm_key_hash(&key);
    for (uint32_t j = 1; j < count; j++) {
      AsmKey part = asm_key(s + i + j, p + i + j, locked);
      hash = hash * 31 + asm_key_hash(&part);
    }
    size_t slot = hash & (capacity - 1);
    while (map[slot]) {
      AsmShape *a = rows.shape + map[slot] - 1;
      if (a->count == count && asm_same_key(&key, &a->key)) {
        uint32_t j = 1;
        while (j < count) {
          AsmKey left = asm_key(s + i + j, p + i + j, locked);
          AsmKey right = asm_key(s + a->first + j, p + a->first + j, locked);
          if (!asm_same_key(&left, &right)) {
            break;
          }
          j++;
        }
        if (j == count) {
          break;
        }
      }
      slot = (slot + 1) & (capacity - 1);
    }
    if (!map[slot]) {
      if (rows.count == 65536) {
        zx_error("too many assembly shapes");
      }
      uint32_t length = asm_tag_size(rows.count) + key.registers + key.bytes +
                        (s[i + count - 1].op == ZIRAN_ASM_JUMP ? 3 : 0);
      rows.shape[rows.count] = (AsmShape){i, count, 0, length, key};
      map[slot] = ++rows.count;
    }
    p[i].incoming = map[slot] - 1;
    rows.shape[p[i].incoming].block++;
    i += count;
  }
  if (rows.count > 255) {
    qsort(rows.shape, rows.count, sizeof *rows.shape, asm_rank_shape);
    for (uint32_t j = 0; j < rows.count; j++) {
      AsmShape *a = rows.shape + j;
      uint32_t old = p[a->first].incoming;
      map[old] = j;
      a->length = a->length - asm_tag_size(old) + asm_tag_size(j);
      size += (uint64_t)a->block * a->length;
    }
  } else {
    for (uint32_t j = 0; j < rows.count; j++) {
      size += (uint64_t)rows.shape[j].block * rows.shape[j].length;
    }
  }
  if (size >= 1u << 24) {
    rows.branch = 4;
    for (uint32_t j = 0; j < rows.count; j++) {
      if (s[rows.shape[j].first + rows.shape[j].count - 1].op == ZIRAN_ASM_JUMP) {
        rows.shape[j].length++;
      }
    }
  }
  size = 0;
  for (size_t i = 0; i < n;) {
    if (!p[i].reached) {
      i++;
      continue;
    }
    if (rows.count > 255) {
      p[i].incoming = map[p[i].incoming];
    }
    const AsmShape *a = &rows.shape[p[i].incoming];
    p[i].site.block = size;
    size += a->length;
    if (size > UINT32_MAX - 1) {
      zx_error("assembly row table too large");
    }
    i += a->count;
  }
  free(map);
  rows.returns = size;
  size += (uint64_t)calls * rows.branch;
  if (size > UINT32_MAX - 1) {
    zx_error("assembly return table too large");
  }
  rows.size = size;
  rows.units = calloc((size + 1) / 2, sizeof *rows.units);
  if (!rows.units) {
    zx_error("cannot allocate assembly rows");
  }
  uint32_t at = 0;
  for (size_t i = 0; i < n;) {
    if (!p[i].reached) {
      i++;
      continue;
    }
    uint32_t id = p[i].incoming;
    const AsmShape *a = &rows.shape[id];
    const AsmKey *k = &a->key;
    if (id >= 255) {
      asm_row_field(rows.units, &at, 255, 1);
    }
    asm_row_field(rows.units, &at, id, id >= 255 ? 2 : 1);
    if (k->registers) {
      unsigned fields = s[i].reg & 15;
      if (asm_has_displacement(s + i)) {
        int base = ziran_asm_base(s[i].operand), index = ziran_asm_index(s[i].operand);
        if (base >= 0) {
          fields |= (unsigned)base << 4;
        }
        if (index >= 0) {
          fields |= (unsigned)index << 8;
        }
      } else if (!(s[i].reg & ZIRAN_ASM_IMMEDIATE)) {
        fields |= (unsigned)s[i].operand << 4;
      }
      asm_row_field(rows.units, &at, fields, k->registers);
    }
    if (k->bytes) {
      uint64_t value = s[i].op == ZIRAN_ASM_JUMP ? s[i].operand >> 32
                       : s[i].op == ZIRAN_ASM_SYSCALL || asm_has_displacement(s + i)
                           ? (uint32_t)s[i].operand
                           : s[i].operand & asm_mask(s[i].width);
      if (asm_fixed_access(s + i)) {
        value = asm_static_offset(memory, s[i].operand, s[i].width / 8,
                                  s[i].op == ZIRAN_ASM_STORE);
      }
      asm_row_field(rows.units, &at, value, k->bytes);
    }
    const ZiranAsmStep64 *last = s + i + a->count - 1;
    if (last->op == ZIRAN_ASM_JUMP) {
      asm_row_field(rows.units, &at, p[(uint32_t)last->operand].site.block,
                    rows.branch);
    }
    if (at != p[i].site.block + a->length) {
      zx_error("inconsistent assembly row length");
    }
    i += a->count;
  }
  for (size_t j = dispatch; j < end; j++) {
    if (!continuations && s[j].condition == ASM_TOKEN_ABOVE) {
      continue;
    }
    uint64_t target = continuations ? continuations[j] : s[j].operand;
    if ((!continuations && (s[j].op != ZIRAN_ASM_JUMP || s[j].condition != 16)) ||
        !calls || target >= n || !p[target].reached) {
      zx_error("invalid assembly continuation");
    }
    asm_row_field(rows.units, &at, p[target].site.block, rows.branch);
    calls--;
  }
  if (calls || at != rows.size) {
    zx_error("inconsistent assembly continuations");
  }
  return rows;
}
#endif
