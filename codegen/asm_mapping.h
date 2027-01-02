#ifndef ZIRAN_ASM_MAPPING_H
#define ZIRAN_ASM_MAPPING_H

/* Guest addresses [4 GiB,8 GiB) use ten directory and ten leaf bits.
 * The first word is the first possibly free page. A leaf starts with a
 * live count and optional backing table pointer, then 1024 byte tags. */
enum { ASM_MAP_DIRECTORY = 4 + 1024 * 4, ASM_MAP_LEAF = 8 + 1024 };

static inline uint32_t asm_map_entry(const AsmWord *u, uint32_t dir, uint32_t page) {
  uint32_t index = asm_binary(u, ZX01_LSHR, page, asm_literal(u, 10));
  return asm_binary(u, ZX01_ADD, asm_binary(u, ZX01_ADD, dir, asm_literal(u, 4)),
                    asm_binary(u, ZX01_SHL, index, asm_literal(u, 2)));
}

static inline uint32_t asm_map_slot(const AsmWord *u, uint32_t leaf, uint32_t page) {
  uint32_t index = asm_binary(u, ZX01_BAND, page, asm_literal(u, 1023));
  return asm_binary(u, ZX01_ADD, asm_binary(u, ZX01_ADD, leaf, asm_literal(u, 8)),
                    index);
}

static inline uint32_t asm_map_backing(const AsmWord *u, uint32_t table,
                                       uint32_t page) {
  uint32_t index = asm_binary(u, ZX01_BAND, page, asm_literal(u, 1023));
  return asm_binary(u, ZX01_ADD, table,
                    asm_binary(u, ZX01_SHL, index, asm_literal(u, 2)));
}

static inline uint32_t asm_map_tag(const AsmWord *u, uint32_t leaf, uint32_t page) {
  uint32_t slot = asm_map_slot(u, leaf, page);
  return ir_memory(u->builder, ZX01_LOAD, ZX_LOAD_U8, &slot, 1);
}

static inline uint32_t asm_map_fill(const AsmWord *u, uint32_t leaf, uint32_t page,
                                    uint32_t end, uint32_t tag) {
  IrBuilder *b = u->builder;
  uint32_t room = asm_binary(u, ZX01_SUB, asm_literal(u, 1024),
                             asm_binary(u, ZX01_BAND, page, asm_literal(u, 1023)));
  uint32_t left = asm_binary(u, ZX01_SUB, end, page);
  uint32_t n = asm_choose(b, ZX01_I32, asm_compare(u, 6, left, room), left, room);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FILL,
            (uint32_t[]){asm_map_slot(u, leaf, page), tag, n}, 3);
  return n;
}

static inline void asm_map_store(IrBuilder *b, uint32_t at, uint32_t value) {
  ir_memory(b, ZX01_STORE, ZX_STORE_I32, (uint32_t[]){at, value}, 2);
}

/* Both range operations branch to block 9 on bad arguments and enter
 * block 1 with the half-open page range. Only mprotect permits length zero. */
static inline uint32_t asm_page_range(IrBuilder *b, uint32_t pos, uint32_t n,
                                      int protect, uint32_t prot, uint32_t *end) {
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t size = asm_literal(&w, 1ULL << 32), zero = asm_literal(&w, 0);
  uint32_t delta = asm_binary(&w, ZX01_SUB, pos, size);
  uint32_t remaining = asm_binary(&w, ZX01_SUB, size, delta);
  uint32_t low = asm_binary(&w, ZX01_BAND, delta, asm_literal(&w, 4095));
  uint32_t no = ir_constant(b, ZX01_BOOL, 0);
  uint32_t ok = asm_compare(&w, 6, delta, size);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 0, low, zero), ok, no);
  if (protect) {
    ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 7, prot, asm_literal(&w, 3)), ok, no);
  } else {
    ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 1, n, zero), ok, no);
  }
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 7, n, remaining), ok, no);
  ir_transfer(b, ok, (IrEdge){1, 0, NULL}, (IrEdge){9, 0, NULL});
  ir_position(b, 1);
  uint32_t start =
      asm_binary(&u, ZX01_LSHR, asm_truncate(b, delta), asm_literal(&u, 12));
  uint32_t rounded = asm_binary(&w, ZX01_ADD, n, asm_literal(&w, 4095));
  uint32_t pages =
      asm_truncate(b, asm_binary(&w, ZX01_LSHR, rounded, asm_literal(&w, 12)));
  *end = asm_binary(&u, ZX01_ADD, start, pages);
  return start;
}

/* Validate every page before changing any permission. Data and backing
 * ownership survive PROT_NONE. Guest data is never executable. */
static inline void asm_protect_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I64, ZX01_I64, ZX01_I64};
  IrSignature sig[10] = {{args, 4}, {0}, {args, 1}, {0}, {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I64, &m->protect);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I64, sig, 10), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), pos = dir + 1, n = dir + 2, prot = dir + 3, end;
  uint32_t start = asm_page_range(b, pos, n, 1, prot, &end), nil = asm_literal(&u, 0);
  uint32_t tag = asm_binary(&u, ZX01_BOR, asm_truncate(b, prot), asm_literal(&u, 4));
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 1, &start}, (IrEdge){0});
  uint32_t scan = ir_position(b, 2);
  ir_transfer(b, asm_compare(&u, 6, scan, end), (IrEdge){3, 0, NULL},
              (IrEdge){5, 1, &start});
  ir_position(b, 3);
  uint32_t table = asm_region_word(b, asm_map_entry(&u, dir, scan), 0);
  IrEdge hole = {8, 0, NULL};
  ir_transfer(b, asm_compare(&u, 1, table, nil), (IrEdge){4, 0, NULL}, hole);
  ir_position(b, 4);
  uint32_t old = asm_map_tag(&u, table, scan);
  uint32_t next = asm_binary(&u, ZX01_ADD, scan, asm_literal(&u, 1));
  ir_transfer(b, asm_compare(&u, 1, old, nil), (IrEdge){2, 1, &next}, hole);
  uint32_t page = ir_position(b, 5);
  ir_transfer(b, asm_compare(&u, 6, page, end), (IrEdge){6, 0, NULL},
              (IrEdge){7, 0, NULL});
  ir_position(b, 6);
  uint32_t leaf = asm_region_word(b, asm_map_entry(&u, dir, page), 0);
  uint32_t chunk = asm_map_fill(&u, leaf, page, end, tag);
  uint32_t step = asm_binary(&u, ZX01_ADD, page, chunk);
  ir_transfer(b, UINT32_MAX, (IrEdge){5, 1, &step}, (IrEdge){0});
  ir_position(b, 7);
  ir_return(b, asm_literal(&w, 0));
  ir_position(b, 8);
  ir_return(b, asm_literal(&w, 0ULL - 12));
  ir_position(b, 9);
  ir_return(b, asm_literal(&w, 0ULL - 22));
  fn->values = ir_finish(b);
  free(scratch.words);
}

/* Holes are valid. Skip a missing leaf in one step even for a request
 * spanning the full arena. Release the last page's directory entry too. */
static inline void asm_unmap_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I64, ZX01_I64};
  IrSignature sig[14] = {{args, 3}, {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I64, &m->unmap);
  IrWords types = {0};
  IrBuilder builder = ir_begin(&fn->body, &types, ZX01_I64, sig, 14), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), pos = dir + 1, n = dir + 2;
  uint32_t zero = asm_literal(&w, 0), end;
  uint32_t start = asm_page_range(b, pos, n, 0, 0, &end);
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
  uint32_t table = asm_region_word(b, leaf, 4);
  uint32_t backed = asm_compare(&u, 1, table, nil);
  uint32_t whole =
      asm_compare(&u, 0, asm_binary(&u, ZX01_BAND, page, asm_literal(&u, 1023)), nil);
  whole = asm_choose(b, ZX01_BOOL, whole, asm_compare(&u, 7, skip, end), whole);
  ir_transfer(b, backed, (IrEdge){10, 0, NULL}, (IrEdge){11, 0, NULL});
  ir_position(b, 5);
  uint32_t backing = asm_map_backing(&u, table, page);
  uint32_t data = asm_region_word(b, backing, 0);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &data, 1);
  asm_map_store(b, backing, nil);
  ir_transfer(b, UINT32_MAX, (IrEdge){6, 0, NULL}, (IrEdge){0});
  ir_position(b, 6);
  uint32_t slot = asm_map_slot(&u, leaf, page);
  uint32_t tag = ir_memory(b, ZX01_LOAD, ZX_LOAD_U8, &slot, 1);
  ir_memory(b, ZX01_STORE, ZX_STORE_I8, (uint32_t[]){slot, nil}, 2);
  uint32_t used = asm_region_word(b, leaf, 0);
  uint32_t dec =
      asm_choose(b, ZX01_I32, asm_compare(&u, 1, tag, nil), asm_literal(&u, 1), nil);
  uint32_t left = asm_binary(&u, ZX01_SUB, used, dec);
  asm_map_store(b, leaf, left);
  ir_transfer(b, asm_compare(&u, 0, left, nil), (IrEdge){12, 0, NULL},
              (IrEdge){2, 1, &next});
  ir_position(b, 7);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &leaf, 1);
  asm_map_store(b, entry, nil);
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 1, &skip}, (IrEdge){0});
  ir_position(b, 8);
  ir_return(b, zero);
  ir_position(b, 9);
  ir_return(b, asm_literal(&w, 0ULL - 22));
  ir_position(b, 10);
  uint32_t at = asm_map_backing(&u, table, page);
  ir_transfer(b, asm_compare(&u, 1, asm_region_word(b, at, 0), nil),
              (IrEdge){5, 0, NULL}, (IrEdge){6, 0, NULL});
  ir_position(b, 11);
  ir_transfer(b, whole, (IrEdge){7, 0, NULL}, (IrEdge){6, 0, NULL});
  ir_position(b, 12);
  ir_transfer(b, backed, (IrEdge){13, 0, NULL}, (IrEdge){7, 0, NULL});
  ir_position(b, 13);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &table, 1);
  ir_transfer(b, UINT32_MAX, (IrEdge){7, 0, NULL}, (IrEdge){0});
  fn->values = ir_finish(b);
  free(types.words);
}

static inline void asm_release_maps(IrBuilder *b, const AsmMemory *m) {
  if (m->maps) {
    uint32_t size = ir_constant(b, ZX01_I64, 1ULL << 32);
    ir_append(b, ZX01_CALL, ZX01_I64, (uint32_t[]){m->unmap, m->directory, size, size},
              4);
  }
}

static inline void asm_release_stack(IrBuilder *b, const AsmMemory *m, uint32_t stack) {
  asm_release_maps(b, m);
  ir_memory(b, ZX01_MEMORY, ZX_MEMORY_FREE, &stack, 1);
}

/* Private anonymous mappings ignore the hint and descriptor. Find an entire
 * free run before reserving it. Only metadata is allocated here. */
static inline void asm_reserve_function(AsmMemory *m) {
  uint32_t args[] = {ZX01_I32, ZX01_I64, ZX01_I64, ZX01_I64, ZX01_I64};
  uint32_t pair[] = {ZX01_I32, ZX01_I32};
  IrSignature sig[16] = {{args, 5}, {0},       {pair, 2}, {0}, {0},      {0},
                         {0},       {args, 1}, {0},       {0}, {args, 1}};
  IrFunction *fn =
      m->functions.declare(m->functions.context, sig[0], ZX01_I64, &m->reserve);
  IrWords scratch = {0};
  IrBuilder builder = ir_begin(&fn->body, &scratch, ZX01_I64, sig, 16), *b = &builder;
  AsmWord u = {b, ZX01_I32, 32}, w = {b, ZX01_I64, 64};
  uint32_t dir = ir_position(b, 0), n = dir + 1, prot = dir + 2, flags = dir + 3,
           off = dir + 4;
  uint32_t zero = asm_literal(&w, 0), size = asm_literal(&w, 1ULL << 32),
           no = ir_constant(b, ZX01_BOOL, 0);
  uint32_t ok = asm_compare(&w, 1, n, zero);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 0, off, zero), ok, no);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 0, flags, asm_literal(&w, 34)), ok, no);
  ok = asm_choose(b, ZX01_BOOL, asm_compare(&w, 7, prot, asm_literal(&w, 3)), ok, no);
  ir_transfer(b, ok, (IrEdge){1, 0, NULL}, (IrEdge){15, 0, NULL});
  ir_position(b, 1);
  uint32_t nil = asm_literal(&u, 0), one = asm_literal(&u, 1),
           limit = asm_literal(&u, 1 << 20);
  uint32_t rounded = asm_binary(&w, ZX01_ADD, n, asm_literal(&w, 4095));
  uint32_t count =
      asm_truncate(b, asm_binary(&w, ZX01_LSHR, rounded, asm_literal(&w, 12)));
  uint32_t first = asm_region_word(b, dir, 0);
  ir_transfer(b, asm_compare(&w, 7, n, size),
              (IrEdge){2, 2, (uint32_t[]){first, first}}, (IrEdge){14, 0, NULL});
  uint32_t start = ir_position(b, 2), scan = start + 1;
  uint32_t end = asm_binary(&u, ZX01_ADD, start, count);
  ir_transfer(b, asm_compare(&u, 7, end, limit), (IrEdge){3, 0, NULL},
              (IrEdge){14, 0, NULL});
  ir_position(b, 3);
  ir_transfer(b, asm_compare(&u, 9, scan, end), (IrEdge){6, 0, NULL},
              (IrEdge){4, 0, NULL});
  ir_position(b, 4);
  uint32_t table = asm_region_word(b, asm_map_entry(&u, dir, scan), 0);
  uint32_t skip =
      asm_binary(&u, ZX01_BAND, asm_binary(&u, ZX01_ADD, scan, asm_literal(&u, 1024)),
                 asm_literal(&u, ~1023u));
  ir_transfer(b, asm_compare(&u, 0, table, nil),
              (IrEdge){2, 2, (uint32_t[]){start, skip}}, (IrEdge){5, 0, NULL});
  ir_position(b, 5);
  uint32_t busy = asm_map_tag(&u, table, scan);
  uint32_t next = asm_binary(&u, ZX01_ADD, scan, one);
  uint32_t candidate =
      asm_choose(b, ZX01_I32, asm_compare(&u, 1, busy, nil), next, start);
  ir_transfer(b, UINT32_MAX, (IrEdge){2, 2, (uint32_t[]){candidate, next}},
              (IrEdge){0});
  ir_position(b, 6);
  uint32_t tag = asm_binary(&u, ZX01_BOR, asm_truncate(b, prot), asm_literal(&u, 4));
  uint32_t wide = ir_append(b, ZX01_CONVERT, ZX01_I64, (uint32_t[]){2, start}, 2);
  uint32_t pos = asm_binary(&w, ZX01_ADD, size,
                            asm_binary(&w, ZX01_SHL, wide, asm_literal(&w, 12)));
  ir_transfer(b, UINT32_MAX, (IrEdge){7, 1, &start}, (IrEdge){0});
  uint32_t page = ir_position(b, 7);
  ir_transfer(b, asm_compare(&u, 0, page, end), (IrEdge){12, 0, NULL},
              (IrEdge){8, 0, NULL});
  ir_position(b, 8);
  uint32_t entry = asm_map_entry(&u, dir, page), old = asm_region_word(b, entry, 0);
  ir_transfer(b, asm_compare(&u, 0, old, nil), (IrEdge){9, 0, NULL},
              (IrEdge){10, 1, &old});
  ir_position(b, 9);
  uint32_t fresh = ir_memory(b, ZX01_MEMORY, ZX_MEMORY_ZEROED,
                             (uint32_t[]){one, asm_literal(&u, ASM_MAP_LEAF)}, 2);
  asm_map_store(b, entry, fresh);
  ir_transfer(b, asm_compare(&u, 0, fresh, nil), (IrEdge){13, 0, NULL},
              (IrEdge){10, 1, &fresh});
  uint32_t leaf = ir_position(b, 10);
  uint32_t chunk = asm_map_fill(&u, leaf, page, end, tag);
  asm_map_store(b, leaf, asm_binary(&u, ZX01_ADD, asm_region_word(b, leaf, 0), chunk));
  ir_transfer(b, UINT32_MAX, (IrEdge){11, 0, NULL}, (IrEdge){0});
  ir_position(b, 11);
  uint32_t step = asm_binary(&u, ZX01_ADD, page, chunk);
  ir_transfer(b, UINT32_MAX, (IrEdge){7, 1, &step}, (IrEdge){0});
  ir_position(b, 12);
  asm_map_store(b, dir,
                asm_choose(b, ZX01_I32, asm_compare(&u, 0, start, first), end, first));
  ir_return(b, pos);
  ir_position(b, 13);
  /* The entire run was free on entry, so rollback can include its untouched suffix. */
  ir_append(b, ZX01_CALL, ZX01_I64, (uint32_t[]){m->unmap, dir, pos, n}, 4);
  ir_transfer(b, UINT32_MAX, (IrEdge){14, 0, NULL}, (IrEdge){0});
  ir_position(b, 14);
  ir_return(b, asm_literal(&w, 0ULL - 12));
  ir_position(b, 15);
  ir_return(b, asm_literal(&w, 0ULL - 22));
  fn->values = ir_finish(b);
  free(scratch.words);
}

#include "asm_pages.h"
#endif
