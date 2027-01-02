#ifndef ZIRAN_TYPED_IR_H
#define ZIRAN_TYPED_IR_H
#include "../core/compiler_image.h"
#include "../../zx/wire.h"
#include <string.h>

/* Compiler-owned SSA. A function starts with its block count. A block holds
 * parameter types followed by counted operations. Parameters and non-void
 * results receive consecutive value IDs in definition order. Keep offsets
 * while building, and borrow spans only after the last growth. */
typedef struct {
  uint32_t *words;
  size_t size, capacity;
} IrWords;

static inline uint32_t *ir_reserve(IrWords *g, size_t count) {
  if (g->size > UINT32_MAX / 4 || count > UINT32_MAX / 4 - g->size) {
    zx_error("ZX01 image too large");
  }
  size_t end = g->size + count;
  if (end > g->capacity) {
    size_t capacity = g->capacity ? g->capacity : 512;
    while (capacity < end) {
      capacity = capacity <= UINT32_MAX / 8 ? capacity * 2 : UINT32_MAX / 4;
    }
    g->words = realloc(g->words, capacity * sizeof *g->words);
    if (!g->words) {
      zx_error("out of memory");
    }
    g->capacity = capacity;
  }
  uint32_t *start = g->words ? g->words + g->size : NULL;
  g->size = end;
  return start;
}

/* Scratch header for the compiler graph, never serialized as an instruction. */
static inline uint32_t ir_header(uint32_t op, uint32_t type, uint32_t n) {
  return op | (type << 8) | ((n < UINT16_MAX ? n : UINT16_MAX) << 16);
}

/* Return the stable offset of the operation count. The caller fills the
 * preceding parameter types before emitting operations. */
static inline size_t ir_block(IrWords *body, uint32_t params) {
  if (params > UINT32_MAX / 4 - 2) {
    zx_error("too many IR parameters");
  }
  uint32_t *block = ir_reserve(body, (size_t)params + 2);
  block[0] = params;
  block[params + 1] = 0;
  return body->size - 1;
}

static inline uint32_t *ir_operands(IrWords *body, size_t block, uint32_t op,
                                    uint32_t type, size_t n) {
  if (block >= body->size || op > UINT8_MAX || type > UINT8_MAX ||
      n > UINT32_MAX / 4 - 2) {
    zx_error("invalid IR instruction");
  }
  size_t prefix = 1 + (n >= UINT16_MAX);
  uint32_t *out = ir_reserve(body, n + prefix);
  body->words[block]++;
  out[0] = ir_header(op, type, (uint32_t)n);
  if (prefix == 2) {
    out[1] = (uint32_t)n;
  }
  return out + prefix;
}

/* Operands belong to the producer and must not alias the growing body. */
static inline void ir_emit(IrWords *body, size_t block, uint32_t op, uint32_t type,
                           const uint32_t *args, size_t n) {
  if (n && !args) {
    zx_error("missing IR operands");
  }
  uint32_t *out = ir_operands(body, block, op, type, n);
  if (n) {
    memcpy(out, args, n * sizeof *args);
  }
}

/* Shared structural reader for optimization and serialization. Semantic
 * checks (including edge argument types and dominance) still run on ZX. */
typedef struct {
  uint32_t *at, *end;
} IrCursor;

static inline uint32_t *ir_read_block(IrCursor *cursor, uint32_t *params,
                                      uint32_t *count) {
  uint32_t *p = cursor->at;
  size_t left = (size_t)(cursor->end - p);
  if (left < 2 || p[0] > left - 2) {
    zx_error("truncated IR block");
  }
  *params = *p++;
  *count = p[*params];
  if (!*count || *count > left - 2 - *params) {
    zx_error("invalid IR block length");
  }
  cursor->at = p + *params + 1;
  return p;
}

static inline uint32_t *ir_read_op(IrCursor *cursor, uint32_t *op, uint32_t *type,
                                   uint32_t *n) {
  uint32_t *p = cursor->at;
  if (p == cursor->end) {
    zx_error("missing IR instruction");
  }
  uint32_t header = *p++;
  *op = header & 255;
  *type = (header >> 8) & 255;
  *n = header >> 16;
  if (*n == UINT16_MAX) {
    if (p == cursor->end) {
      zx_error("missing IR operand count");
    }
    *n = *p++;
  }
  if (*n > (size_t)(cursor->end - p)) {
    zx_error("truncated IR operands");
  }
  cursor->at = p + *n;
  return p;
}

/* Borrow the optimizer's definition index. Parameters have no defining
 * instruction. A forward destination may refer to any declared block except
 * entry, so validate edges only after indexing all blocks. */
typedef struct {
  uint32_t op, type, n, result, line, *a;
  int live;
} IrOp;

typedef struct {
  uint32_t params, first, *types, count, start;
} IrBlock;

typedef struct {
  const IrBlock *blocks;
  const IrOp *ops;
  const uint32_t *defs, *owners;
  uint32_t block_count, values;
} IrIndex;

static inline uint32_t ir_value_type(const IrIndex *index, uint32_t id) {
  if (id >= index->values) {
    zx_error("undefined IR value %u", id);
  }
  uint32_t def = index->defs[id];
  if (def != UINT32_MAX) {
    return index->ops[def].type;
  }
  const IrBlock *block = index->blocks + index->owners[id];
  return block->types[id - block->first];
}

/* The operand vector starts with a memory selector. Derive its complete
 * signature for both direct construction and legacy producer verification. */
static inline uint32_t ir_memory_shape(uint32_t op, uint32_t kind, uint32_t count,
                                       uint32_t types[3]) {
  uint32_t result;
  types[0] = ZX01_I32;
  if (op == ZX01_LOAD && kind < ZX_LOAD_KINDS && count == 1) {
    return zx01_load_type(kind);
  }
  if (op == ZX01_STORE && kind < ZX_STORE_KINDS && count == 2) {
    types[1] = zx01_store_type(kind);
    return ZX01_VOID;
  }
  if (op == ZX01_MEMORY && count && zx01_memory_shape(kind, types, &result) == count) {
    return result;
  }
  zx_error("invalid IR memory operation %u selector %u", op, kind);
}

static inline void ir_check_memory(const IrIndex *index, const IrOp *op) {
  uint32_t types[3];
  if (!op->n || ir_memory_shape(op->op, op->a[0], op->n - 1, types) != op->type) {
    zx_error("wrong IR memory result type");
  }
  for (uint32_t i = 1; i < op->n; ++i) {
    if (ir_value_type(index, op->a[i]) != types[i - 1]) {
      zx_error("wrong IR memory operand type at %u", i);
    }
  }
}

static inline void ir_check_edge(const IrIndex *index, const uint32_t *edge) {
  if (!edge[0] || edge[0] >= index->block_count) {
    zx_error("invalid IR target %u", edge[0]);
  }
  const IrBlock *target = index->blocks + edge[0];
  if (edge[1] != target->params) {
    zx_error("wrong argument count for IR block %u", edge[0]);
  }
  for (uint32_t i = 0; i < target->params; ++i) {
    if (ir_value_type(index, edge[2 + i]) != target->types[i]) {
      zx_error("wrong argument type for IR block %u parameter %u", edge[0], i);
    }
  }
}

static inline void ir_check_terminator(const IrIndex *index, uint32_t block,
                                       const IrOp *term) {
  const uint32_t *a = term->a;
  uint32_t n = term->n;
  if (term->type) {
    zx_error("IR terminator defines a value in block %u", block);
  }
  switch (term->op) {
  case ZX01_BRANCH:
    if (n < 5 || a[2] > n - 5 || a[4 + a[2]] != n - 5 - a[2] ||
        ir_value_type(index, a[0]) != ZX01_BOOL) {
      break;
    }
    ir_check_edge(index, a + 1);
    ir_check_edge(index, a + 3 + a[2]);
    return;
  case ZX01_SCOPE_EXIT:
  case ZX01_JUMP:
    if (n < 2 || a[1] != n - 2 || (!block && term->op == ZX01_SCOPE_EXIT)) {
      break;
    }
    ir_check_edge(index, a);
    return;
  case ZX01_RETURN:
    if (!n || (n == 1 && ir_value_type(index, a[0]))) {
      return;
    }
    break;
  case ZX01_THROW:
    if (n == 1 && ir_value_type(index, a[0]) == ZX01_DYN) {
      return;
    }
    break;
  }
  zx_error("invalid IR terminator in block %u", block);
}
#endif
