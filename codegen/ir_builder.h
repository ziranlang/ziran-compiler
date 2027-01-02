#ifndef ZIRAN_IR_BUILDER_H
#define ZIRAN_IR_BUILDER_H
#include "typed_ir.h"

/* Producers declare block signatures before emitting in layout order. The
 * declarations are borrowed until finish. Value types live in reusable
 * scratch, separate from the owned function words. */
typedef struct {
  const uint32_t *types;
  uint32_t count;
} IrSignature;

typedef struct {
  IrWords *body, *types;
  const IrSignature *signatures;
  uint32_t blocks, next, result;
  size_t current;
} IrBuilder;

static inline int ir_type(uint32_t type) {
  switch (type) {
#define IR_TYPE(name, id, text) case ZX01_##name:
    ZX01_TYPES(IR_TYPE)
#undef IR_TYPE
    return 1;
  default:
    return 0;
  }
}

static inline IrBuilder ir_begin(IrWords *body, IrWords *types, uint32_t result,
                                 const IrSignature *signatures, uint32_t blocks) {
  if (!blocks || !signatures || !ir_type(result) || body == types || body->size) {
    zx_error("invalid IR function declaration");
  }
  types->size = 0;
  *ir_reserve(body, 1) = blocks;
  return (IrBuilder){body, types, signatures, blocks, 0, result, 0};
}

static inline uint32_t ir_position(IrBuilder *b, uint32_t block) {
  if (b->current || block != b->next || block >= b->blocks) {
    zx_error("invalid IR block order");
  }
  IrSignature sig = b->signatures[block];
  uint32_t first = (uint32_t)b->types->size;
  b->current = ir_block(b->body, sig.count);
  uint32_t *params = ir_reserve(b->types, sig.count);
  for (uint32_t i = 0; i < sig.count; ++i) {
    if (!sig.types || !sig.types[i] || !ir_type(sig.types[i])) {
      zx_error("invalid IR parameter type");
    }
    params[i] = b->body->words[b->current - sig.count + i] = sig.types[i];
  }
  ++b->next;
  return first;
}

static inline void ir_expect(const IrBuilder *b, uint32_t value, uint32_t type) {
  if (value >= b->types->size || b->types->words[value] != type) {
    zx_error("IR value %u does not have type %u", value, type);
  }
}

static inline uint32_t ir_append(IrBuilder *b, uint32_t op, uint32_t type,
                                 const uint32_t *args, uint32_t n) {
  if (!b->current || !ir_type(type) || (op >= ZX01_JUMP && type)) {
    zx_error("invalid IR emission");
  }
  ir_emit(b->body, b->current, op, type, args, n);
  if (op >= ZX01_JUMP) {
    b->current = 0;
  }
  if (!type) {
    return UINT32_MAX;
  }
  *ir_reserve(b->types, 1) = type;
  return (uint32_t)b->types->size - 1;
}

/* A direct body has no import table yet. Keep the interface and the
 * program string ID together until the linker assigns dense import IDs. */
static inline uint32_t ir_host_bind(IrBuilder *b, unsigned interface_id,
                                    uint32_t name) {
  if (interface_id >= 3 || name >= (UINT32_C(1) << 30)) {
    zx_error("invalid IR host reference");
  }
  uint32_t symbol = ((uint32_t)interface_id << 30) | name;
  return ir_append(b, ZX01_HOST_BIND, ZX01_FN, &symbol, 1);
}

static inline uint32_t ir_constant(IrBuilder *b, uint32_t type, uint64_t bits) {
  int wide = type == ZX01_I64 || type == ZX01_F64;
  if (!zx01_scalar(type) || (!wide && bits > UINT32_MAX) ||
      (type == ZX01_BOOL && bits > 1)) {
    zx_error("invalid IR scalar constant");
  }
  uint32_t words[] = {(uint32_t)bits, (uint32_t)(bits >> 32)};
  return ir_append(b, ZX01_CONST, type, words, 1 + wide);
}

static inline uint32_t ir_memory(IrBuilder *b, uint32_t op, uint32_t kind,
                                 const uint32_t *values, uint32_t count) {
  uint32_t types[3], args[4] = {kind};
  uint32_t result = ir_memory_shape(op, kind, count, types);
  if (!values || count > 3) {
    zx_error("invalid IR memory inputs");
  }
  for (uint32_t i = 0; i < count; ++i) {
    ir_expect(b, values[i], types[i]);
    args[i + 1] = values[i];
  }
  return ir_append(b, op, result, args, count + 1);
}

static inline uint32_t ir_arithmetic(IrBuilder *b, uint32_t op, uint32_t x,
                                     uint32_t y) {
  if (x >= b->types->size || (op != ZX01_ADD && op != ZX01_SUB && op != ZX01_MUL)) {
    zx_error("invalid IR arithmetic");
  }
  uint32_t type = b->types->words[x];
  if (!zx01_scalar(type) || type == ZX01_BOOL) {
    zx_error("expected IR number");
  }
  ir_expect(b, y, type);
  return ir_append(b, op, type, (uint32_t[]){x, y}, 2);
}

typedef struct {
  uint32_t target, count;
  const uint32_t *args;
} IrEdge;

static inline void ir_transfer(IrBuilder *b, uint32_t condition, IrEdge yes,
                               IrEdge no) {
  int branch = condition != UINT32_MAX;
  if (branch) {
    ir_expect(b, condition, ZX01_BOOL);
  }
  IrEdge edges[] = {yes, no};
  size_t n = branch;
  for (int i = 0; i <= branch; ++i) {
    IrEdge e = edges[i];
    if (!e.target || e.target >= b->blocks || (e.count && !e.args) ||
        e.count != b->signatures[e.target].count ||
        n + 2ULL + e.count > UINT32_MAX / 4) {
      zx_error("invalid IR edge");
    }
    const uint32_t *types = b->signatures[e.target].types;
    for (uint32_t k = 0; k < e.count; ++k) {
      if (!types) {
        zx_error("missing IR parameter types");
      }
      ir_expect(b, e.args[k], types[k]);
    }
    n += 2 + e.count;
  }
  if (!b->current) {
    zx_error("IR transfer outside a block");
  }
  uint32_t *out =
      ir_operands(b->body, b->current, branch ? ZX01_BRANCH : ZX01_JUMP, ZX01_VOID, n);
  if (branch) {
    *out++ = condition;
  }
  for (int i = 0; i <= branch; ++i) {
    IrEdge e = edges[i];
    *out++ = e.target;
    *out++ = e.count;
    if (e.count) {
      memcpy(out, e.args, e.count * sizeof *out);
      out += e.count;
    }
  }
  b->current = 0;
}

static inline void ir_return(IrBuilder *b, uint32_t value) {
  if (b->result) {
    ir_expect(b, value, b->result);
  } else if (value != UINT32_MAX) {
    zx_error("unexpected IR return value");
  }
  ir_append(b, ZX01_RETURN, ZX01_VOID, &value, !!b->result);
}

static inline uint32_t ir_finish(IrBuilder *b) {
  if (b->current || !b->blocks || b->next != b->blocks) {
    zx_error("unfinished IR function");
  }
  uint32_t values = (uint32_t)b->types->size;
  *b = (IrBuilder){0};
  return values;
}
#endif
