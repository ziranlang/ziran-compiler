#ifndef ZIRAN_TYPED_IR_H
#define ZIRAN_TYPED_IR_H
#include "../core/compiler_image.h"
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
  if (count > UINT32_MAX / 4 - g->size) {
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
  uint32_t *start = g->words + g->size;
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

/* Operands belong to the producer and must not alias the growing body. */
static inline void ir_emit(IrWords *body, size_t block, uint32_t op, uint32_t type,
                           const uint32_t *args, size_t n) {
  if (block >= body->size || op > UINT8_MAX || type > UINT8_MAX ||
      n > UINT32_MAX / 4 - 2 || (n && !args)) {
    zx_error("invalid IR instruction");
  }
  size_t prefix = 1 + (n >= UINT16_MAX);
  uint32_t *out = ir_reserve(body, n + prefix);
  body->words[block]++;
  out[0] = ir_header(op, type, (uint32_t)n);
  if (prefix == 2) {
    out[1] = (uint32_t)n;
  }
  if (n) {
    memcpy(out + prefix, args, n * sizeof *args);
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
#endif
