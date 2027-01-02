#ifndef ZIRAN_IR_BUILDER_H
#define ZIRAN_IR_BUILDER_H
#include "typed_ir.h"

/* Producers either lend signatures until finish or supply each parameter
 * in layout order. Value types live in reusable scratch, separate from the
 * owned function words and any producer-specific inference. */
typedef struct {
  const uint32_t *types;
  uint32_t count;
} IrSignature;

typedef struct {
  IrWords *body, *types;
  const IrSignature *signatures;
  uint32_t blocks, next, result;
  size_t current;
  uint32_t pending;
} IrBuilder;

static inline IrBuilder ir_begin_body(IrWords *body, IrWords *types, uint32_t result,
                                      uint32_t blocks) {
  if (!blocks || !ir_type(result) || body == types || body->size) {
    zx_error("invalid IR function declaration");
  }
  types->size = 0;
  *ir_reserve(body, 1) = blocks;
  return (IrBuilder){body, types, NULL, blocks, 0, result, 0, 0};
}

static inline IrBuilder ir_begin(IrWords *body, IrWords *types, uint32_t result,
                                 const IrSignature *signatures, uint32_t blocks) {
  if (!signatures) {
    zx_error("missing IR block signatures");
  }
  IrBuilder builder = ir_begin_body(body, types, result, blocks);
  builder.signatures = signatures;
  return builder;
}

/* Register import discovers parameter types from liveness in layout order.
 * Forward edges are checked against those signatures by the graph verifier. */
static inline uint32_t ir_open_block(IrBuilder *b, uint32_t block, uint32_t count) {
  if (b->current || block != b->next || block >= b->blocks) {
    zx_error("invalid IR block order");
  }
  uint32_t first = (uint32_t)b->types->size;
  b->current = ir_block(b->body, count);
  ir_reserve(b->types, count);
  b->pending = count;
  ++b->next;
  return first;
}

static inline void ir_parameter(IrBuilder *b, uint32_t id, uint32_t type) {
  if (!type || !ir_type(type) || !b->pending || id != b->types->size - b->pending) {
    zx_error("invalid IR parameter type");
  }
  b->types->words[id] = b->body->words[b->current - b->pending] = type;
  --b->pending;
}

static inline uint32_t ir_position(IrBuilder *b, uint32_t block) {
  if (!b->signatures || block >= b->blocks) {
    zx_error("invalid IR block signature");
  }
  IrSignature sig = b->signatures[block];
  uint32_t first = ir_open_block(b, block, sig.count);
  if (sig.count && !sig.types) {
    zx_error("missing IR parameter types");
  }
  for (uint32_t i = 0; i < sig.count; ++i) {
    ir_parameter(b, first + i, sig.types[i]);
  }
  return first;
}

static inline void ir_expect(const IrBuilder *b, uint32_t value, uint32_t type) {
  if (b->pending || value >= b->types->size || b->types->words[value] != type) {
    zx_error("IR value %u does not have type %u", value, type);
  }
}

static inline uint32_t ir_append(IrBuilder *b, uint32_t op, uint32_t type,
                                 const uint32_t *args, uint32_t n) {
  if (!b->current || b->pending || !ir_opcode(op) || !ir_type(type) ||
      (op >= ZX01_JUMP && type)) {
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
  if (b->pending || x >= b->types->size ||
      (op != ZX01_ADD && op != ZX01_SUB && op != ZX01_MUL)) {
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

/* Reserve both successor lists together. No operation can grow the body
 * until the producer has filled the returned argument spans. */
typedef struct {
  uint32_t *yes, *no;
} IrEdgeSlots;

static inline IrEdgeSlots ir_transfer_slots(IrWords *body, size_t block, uint32_t op,
                                            uint32_t condition, uint32_t first,
                                            uint32_t yes, uint32_t second,
                                            uint32_t no) {
  int branch = op == ZX01_BRANCH;
  uint64_t n = (branch ? 5ULL : 2ULL) + yes + no;
  if (!block || block >= body->size || !first || first >= body->words[0] ||
      n > UINT32_MAX / 4 ||
      (branch ? !second || second >= body->words[0] || condition == UINT32_MAX
              : (op != ZX01_JUMP && op != ZX01_SCOPE_EXIT) || second || no)) {
    zx_error("invalid IR transfer");
  }
  uint32_t *out = ir_operands(body, block, op, ZX01_VOID, (size_t)n);
  if (branch) {
    *out++ = condition;
  }
  out[0] = first;
  out[1] = yes;
  if (branch) {
    out[2 + yes] = second;
    out[3 + yes] = no;
  }
  return (IrEdgeSlots){out + 2, branch ? out + 4 + yes : NULL};
}

static inline IrEdgeSlots ir_end_block(IrBuilder *b, uint32_t op, uint32_t condition,
                                       uint32_t first, uint32_t yes, uint32_t second,
                                       uint32_t no) {
  if (b->pending) {
    zx_error("unfinished IR parameters");
  }
  if (op == ZX01_BRANCH) {
    ir_expect(b, condition, ZX01_BOOL);
  }
  IrEdgeSlots slots =
      ir_transfer_slots(b->body, b->current, op, condition, first, yes, second, no);
  b->current = 0;
  return slots;
}

static inline void ir_transfer(IrBuilder *b, uint32_t condition, IrEdge yes,
                               IrEdge no) {
  int branch = condition != UINT32_MAX;
  if (2ULL + yes.count + (branch ? 3ULL + no.count : 0) > UINT32_MAX / 4) {
    zx_error("IR transfer too large");
  }
  IrEdge edges[] = {yes, no};
  for (int i = 0; i <= branch; ++i) {
    IrEdge e = edges[i];
    if (!b->signatures || !e.target || e.target >= b->blocks || (e.count && !e.args) ||
        e.count != b->signatures[e.target].count) {
      zx_error("invalid IR edge");
    }
    const uint32_t *types = b->signatures[e.target].types;
    for (uint32_t k = 0; k < e.count; ++k) {
      if (!types) {
        zx_error("missing IR parameter types");
      }
      ir_expect(b, e.args[k], types[k]);
    }
  }
  IrEdgeSlots slots = ir_end_block(b, branch ? ZX01_BRANCH : ZX01_JUMP, condition,
                                   yes.target, yes.count, no.target, no.count);
  if (yes.count) {
    memcpy(slots.yes, yes.args, yes.count * sizeof *yes.args);
  }
  if (no.count) {
    memcpy(slots.no, no.args, no.count * sizeof *no.args);
  }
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
  if (b->current || b->pending || !b->blocks || b->next != b->blocks) {
    zx_error("unfinished IR function");
  }
  uint32_t values = (uint32_t)b->types->size;
  *b = (IrBuilder){0};
  return values;
}
#endif
