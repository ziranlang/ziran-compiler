#ifndef ZIRAN_ASM_PAGES_H
#define ZIRAN_ASM_PAGES_H

/* One read-only zero page per invocation. For a single instruction spanning
 * two discontiguous pages, stage up to one page and remember both
 * destinations. No other guest transfer intervenes before the store commits. */
enum {
  ASM_MAP_ZERO = ASM_MAP_DIRECTORY,
  ASM_MAP_PARTS = ASM_MAP_ZERO + 4096,
  ASM_MAP_SCRATCH = ASM_MAP_PARTS + 16,
  ASM_MAP_BYTES = ASM_MAP_SCRATCH + 4096
};

static inline uint32_t asm_map_plus(IrBuilder *b, uint32_t base, uint32_t bytes) {
  return ir_arithmetic(b, ZX01_ADD, base, asm_ir_const(b, bytes));
}

/* Page number is bounds checked by the caller. Zero denotes a fault. */
static inline void asm_page_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I32, ZX01_I32};
  IrSignature sig[11] = {{args, 3}, {0}, {0}, {0}, {0}, {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I32, &m->page);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I32, sig, 11), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t dir = ir_position(b, 0), page = dir + 1, permission = dir + 2,
           nil = asm_literal(&u, 0);
  uint32_t leaf = asm_region_word(b, asm_map_entry(&u, dir, page), 0);
  IrEdge fail = {7, 0, NULL};
  ir_transfer(b, asm_compare(&u, 1, leaf, nil), (IrEdge){1, 0, NULL}, fail);
  ir_position(b, 1);
  uint32_t tag = asm_map_tag(&u, leaf, page);
  uint32_t allowed = asm_binary(&u, ZX01_BAND, tag, permission);
  ir_transfer(b, asm_compare(&u, 0, allowed, permission), (IrEdge){2, 0, NULL}, fail);
  ir_position(b, 2);
  uint32_t table = asm_region_word(b, leaf, 4);
  uint32_t backed = asm_compare(&u, 1, table, nil);
  /* The zero page is also a read-only all-zero pointer table. */
  uint32_t empty = asm_map_plus(b, dir, ASM_MAP_ZERO);
  uint32_t lookup = asm_choose(b, ZX01_I32, backed, table, empty);
  uint32_t data = asm_region_word(b, asm_map_backing(&u, lookup, page), 0);
  ir_transfer(b, asm_compare(&u, 1, data, nil), (IrEdge){3, 0, NULL},
              (IrEdge){4, 0, NULL});
  ir_position(b, 3);
  ir_return(b, data);
  ir_position(b, 4);
  uint32_t one = asm_literal(&u, 1);
  ir_transfer(b, asm_compare(&u, 0, permission, one), (IrEdge){5, 0, NULL},
              (IrEdge){8, 0, NULL});
  ir_position(b, 5);
  ir_return(b, asm_map_plus(b, dir, ASM_MAP_ZERO));
  uint32_t pointers = ir_position(b, 6);
  uint32_t fresh = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED,
                             (uint32_t[]){one, asm_literal(&u, 4096)}, 2);
  asm_map_store(b, asm_map_backing(&u, pointers, page), fresh);
  ir_return(b, fresh);
  ir_position(b, 7);
  ir_return(b, nil);
  ir_position(b, 8);
  ir_transfer(b, backed, (IrEdge){6, 1, &table}, (IrEdge){9, 0, NULL});
  ir_position(b, 9);
  uint32_t new_table = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED,
                                 (uint32_t[]){one, asm_literal(&u, 4096)}, 2);
  ir_transfer(b, asm_compare(&u, 1, new_table, nil), (IrEdge){10, 0, NULL}, fail);
  ir_position(b, 10);
  asm_map_store(b, asm_map_plus(b, leaf, 4), new_table);
  ir_transfer(b, UINT32_MAX, (IrEdge){6, 1, &new_table}, (IrEdge){0});
  fn->values = ir_finish(b);
  free(scratch.words);
}

static inline void asm_map_copy(IrBuilder *b, uint32_t dst, uint32_t src,
                                uint32_t count) {
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_COPY, (uint32_t[]){dst, src, count}, 3);
}

static inline void asm_access_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I32, ZX01_I64, ZX01_I32, ZX01_I32};
  IrSignature sig[8] = {{args, 5}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I32, &m->access);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I32, sig, 8), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), addr = dir + 1, pos = dir + 2, count = dir + 3,
           perm = dir + 4;
  uint32_t size = asm_literal(&w, 1ULL << 32),
           delta = asm_binary(&w, ZX01_SUB, pos, size);
  IrEdge fail = {7, 0, NULL};
  ir_transfer(b, asm_compare(&w, 6, delta, size), (IrEdge){1, 0, NULL}, fail);
  ir_position(b, 1);
  uint32_t offset = asm_truncate(b, delta), nil = asm_literal(&u, 0);
  uint32_t page = asm_binary(&u, ZX01_LSHR, offset, asm_literal(&u, 12));
  uint32_t data =
      ir_append(b, ZX01_CALL, ZX01_I32, (uint32_t[]){m->page, dir, page, perm}, 4);
  ir_transfer(b, asm_compare(&u, 1, data, nil), (IrEdge){2, 0, NULL}, fail);
  ir_position(b, 2);
  uint32_t low = asm_binary(&u, ZX01_BAND, offset, asm_literal(&u, 4095));
  uint32_t room = asm_binary(&u, ZX01_SUB, asm_literal(&u, 4096), low);
  uint32_t first = asm_binary(&u, ZX01_ADD, data, low);
  ir_transfer(b, asm_compare(&u, 7, count, room), (IrEdge){3, 0, NULL},
              (IrEdge){4, 0, NULL});
  ir_position(b, 3);
  ir_return(b, first);
  ir_position(b, 4);
  uint32_t next = asm_map_plus(b, page, 1);
  ir_transfer(b, asm_compare(&u, 6, next, asm_literal(&u, 1 << 20)),
              (IrEdge){5, 0, NULL}, fail);
  ir_position(b, 5);
  uint32_t second =
      ir_append(b, ZX01_CALL, ZX01_I32, (uint32_t[]){m->page, dir, next, perm}, 4);
  ir_transfer(b, asm_compare(&u, 1, second, nil), (IrEdge){6, 0, NULL}, fail);
  ir_position(b, 6);
  uint32_t tail = asm_binary(&u, ZX01_SUB, count, room),
           tmp = asm_map_plus(b, dir, ASM_MAP_SCRATCH);
  uint32_t parts[] = {first, room, second, tail};
  for (unsigned i = 0; i < 4; i++) {
    asm_map_store(b, asm_map_plus(b, dir, ASM_MAP_PARTS + 4 * i), parts[i]);
  }
  asm_map_copy(b, tmp, first, room);
  asm_map_copy(b, asm_binary(&u, ZX01_ADD, tmp, room), second, tail);
  ir_return(b, tmp);
  ir_position(b, 7);
  ir_return(b, addr);
  fn->values = ir_finish(b);
  free(scratch.words);
}

static inline void asm_flush_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I32};
  IrSignature sig[3] = {{args, 2}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I32, &m->flush);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I32, sig, 3), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32};
  uint32_t dir = ir_position(b, 0), addr = dir + 1;
  uint32_t tmp = asm_map_plus(b, dir, ASM_MAP_SCRATCH);
  ir_transfer(b, asm_compare(&u, 0, addr, tmp), (IrEdge){1, 0, NULL},
              (IrEdge){2, 0, NULL});
  ir_position(b, 1);
  uint32_t parts[4];
  for (unsigned i = 0; i < 4; i++) {
    parts[i] = asm_region_word(b, dir, ASM_MAP_PARTS + 4 * i);
  }
  asm_map_copy(b, parts[0], tmp, parts[1]);
  asm_map_copy(b, parts[2], asm_binary(&u, ZX01_ADD, tmp, parts[1]), parts[3]);
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 0, NULL}, (IrEdge){0});
  ir_position(b, 2);
  ir_return(b, addr);
  fn->values = ir_finish(b);
  free(scratch.words);
}

/* Check every guest page before a stream consumes input or publishes output.
 * Do not materialize backing pages for an untrusted request length. */
static inline void asm_span_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I32, ZX01_I64, ZX01_I64, ZX01_I32};
  IrSignature sig[7] = {{args, 5}, {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I32, &m->span);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I32, sig, 7), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), addr = dir + 1, pos = dir + 2, n = dir + 3,
           perm = dir + 4;
  uint32_t size = asm_literal(&w, 1ULL << 32),
           delta = asm_binary(&w, ZX01_SUB, pos, size);
  uint32_t room = asm_binary(&w, ZX01_SUB, size, delta);
  uint32_t ok = asm_compare(&w, 6, delta, size), no = ir_constant(b, ZX01_BOOL, 0);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 7, n, room), ok, no);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 1, n, asm_literal(&w, 0)), ok, no);
  IrEdge miss = {6, 0, NULL};
  ir_transfer(b, ok, (IrEdge){1, 0, NULL}, miss);
  ir_position(b, 1);
  uint32_t first =
      asm_binary(&u, ZX01_LSHR, asm_truncate(b, delta), asm_literal(&u, 12));
  uint32_t rounded = asm_binary(&w, ZX01_ADD, asm_binary(&w, ZX01_ADD, delta, n),
                                asm_literal(&w, 4095));
  uint32_t end =
      asm_truncate(b, asm_binary(&w, ZX01_LSHR, rounded, asm_literal(&w, 12)));
  uint32_t nil = asm_literal(&u, 0);
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 1, &first}, (IrEdge){0});
  uint32_t page = ir_position(b, 2);
  ir_transfer(b, asm_compare(&u, 6, page, end), (IrEdge){3, 0, NULL},
              (IrEdge){5, 0, NULL});
  ir_position(b, 3);
  uint32_t leaf = asm_region_word(b, asm_map_entry(&u, dir, page), 0);
  ir_transfer(b, asm_compare(&u, 1, leaf, nil), (IrEdge){4, 0, NULL}, miss);
  ir_position(b, 4);
  uint32_t allowed = asm_binary(&u, ZX01_BAND, asm_map_tag(&u, leaf, page), perm);
  uint32_t next = asm_map_plus(b, page, 1);
  ir_transfer(b, asm_compare(&u, 0, allowed, perm), (IrEdge){2, 1, &next}, miss);
  ir_position(b, 5);
  ir_return(b, nil);
  ir_position(b, 6);
  ir_return(b, addr);
  fn->values = ir_finish(b);
  free(scratch.words);
}
#endif
