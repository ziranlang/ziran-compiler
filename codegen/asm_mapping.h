#ifndef ZIRAN_ASM_MAPPING_H
#define ZIRAN_ASM_MAPPING_H

/* Guest addresses [4 GiB,8 GiB) use ten directory and ten leaf bits.
 * The first word is the first possibly free page. A leaf starts with a
 * live count, followed by 1024 (permissions, private backing) pairs. */
enum { ASM_MAP_DIRECTORY = 4 + 1024 * 4, ASM_MAP_LEAF = 4 + 1024 * 8 };

static inline uint32_t asm_map_entry(const AsmWord *u, uint32_t dir, uint32_t page) {
  uint32_t index = asm_binary(u, ZX01_LSHR, page, asm_literal(u, 10));
  return asm_binary(u, ZX01_ADD, asm_binary(u, ZX01_ADD, dir, asm_literal(u, 4)),
                    asm_binary(u, ZX01_SHL, index, asm_literal(u, 2)));
}

static inline uint32_t asm_map_slot(const AsmWord *u, uint32_t leaf, uint32_t page) {
  uint32_t index = asm_binary(u, ZX01_BAND, page, asm_literal(u, 1023));
  return asm_binary(u, ZX01_ADD, asm_binary(u, ZX01_ADD, leaf, asm_literal(u, 4)),
                    asm_binary(u, ZX01_SHL, index, asm_literal(u, 3)));
}

static inline void asm_map_store(IrBuilder *b, uint32_t at, uint32_t value) {
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){at, value}, 2);
}

/* Holes are valid. Skip a missing leaf in one step even for a request
 * spanning the full arena. Release the last page's directory entry too. */
static inline void asm_unmap_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I64, ZX01_I64};
  IrSignature sig[10] = {{args, 3}, {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I64, &m->unmap);
  IrWords types = {0};
  IrBuilder builder = ir_begin(&fn->body, &types, ZX01_I64, sig, 10), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), pos = dir + 1, n = dir + 2;
  uint32_t size = asm_literal(&w, 1ULL << 32), zero = asm_literal(&w, 0);
  uint32_t delta = asm_binary(&w, ZX01_SUB, pos, size);
  uint32_t remaining = asm_binary(&w, ZX01_SUB, size, delta);
  uint32_t low = asm_binary(&w, ZX01_BAND, delta, asm_literal(&w, 4095));
  uint32_t no = ir_constant(b, ZX01_BOOL, 0);
  uint32_t ok = asm_compare(&w, 6, delta, size);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 0, low, zero), ok, no);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 1, n, zero), ok, no);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 7, n, remaining), ok, no);
  ir_transfer(b, ok, (IrEdge){1, 0, NULL}, (IrEdge){9, 0, NULL});
  ir_position(b, 1);
  uint32_t start =
      asm_binary(&u, ZX01_LSHR, asm_truncate(b, delta), asm_literal(&u, 12));
  uint32_t rounded = asm_binary(&w, ZX01_ADD, n, asm_literal(&w, 4095));
  uint32_t pages =
      asm_truncate(b, asm_binary(&w, ZX01_LSHR, rounded, asm_literal(&w, 12)));
  uint32_t end = asm_binary(&u, ZX01_ADD, start, pages);
  uint32_t first = asm_region_word(b, dir, 0), nil = asm_literal(&u, 0);
  asm_map_store(
      b, dir, asm_choose(b, ZX01_I32, asm_compare(&u, 6, start, first), start, first));
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 1, &start}, (IrEdge){0});
  uint32_t page = ir_position(b, 2);
  ir_transfer(b, asm_compare(&u, 6, page, end), (IrEdge){3, 0, NULL},
              (IrEdge){8, 0, NULL});
  ir_position(b, 3);
  uint32_t entry = asm_map_entry(&u, dir, page), leaf = asm_region_word(b, entry, 0);
  uint32_t next = asm_binary(&u, ZX01_ADD, page, asm_literal(&u, 1));
  uint32_t skip =
      asm_binary(&u, ZX01_BAND, asm_binary(&u, ZX01_ADD, page, asm_literal(&u, 1024)),
                 asm_literal(&u, ~1023u));
  ir_transfer(b, asm_compare(&u, 1, leaf, nil), (IrEdge){4, 0, NULL},
              (IrEdge){2, 1, &skip});
  ir_position(b, 4);
  uint32_t slot = asm_map_slot(&u, leaf, page), tag = asm_region_word(b, slot, 0);
  uint32_t data = asm_region_word(b, slot, 4);
  ir_transfer(b, asm_compare(&u, 1, data, nil), (IrEdge){5, 0, NULL},
              (IrEdge){6, 0, NULL});
  ir_position(b, 5);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &data, 1);
  ir_transfer(b, UINT32_MAX, (IrEdge){6, 0, NULL}, (IrEdge){0});
  ir_position(b, 6);
  ir_memory(b, ZX01_STORE, ZX_STORE_I64, (uint32_t[]){slot, zero}, 2);
  uint32_t used = asm_region_word(b, leaf, 0);
  uint32_t dec =
      asm_choose(b, ZX01_I32, asm_compare(&u, 1, tag, nil), asm_literal(&u, 1), nil);
  uint32_t left = asm_binary(&u, ZX01_SUB, used, dec);
  asm_map_store(b, leaf, left);
  ir_transfer(b, asm_compare(&u, 0, left, nil), (IrEdge){7, 0, NULL},
              (IrEdge){2, 1, &next});
  ir_position(b, 7);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &leaf, 1);
  asm_map_store(b, entry, nil);
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 1, &skip}, (IrEdge){0});
  ir_position(b, 8);
  ir_return(b, zero);
  ir_position(b, 9);
  ir_return(b, asm_literal(&w, 0ULL - 22));
  fn->values = ir_finish(b);
  free(types.words);
}
#endif
