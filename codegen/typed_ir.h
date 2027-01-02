#ifndef ZIRAN_TYPED_IR_H
#define ZIRAN_TYPED_IR_H
#include "../core/compiler_image.h"
#include "../../zx/intrinsics01.h"
#include <string.h>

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

/* Use the wire declarations so reserved IDs cannot enter optimization,
 * including through bodies that bypass the typed builder. */
static inline int ir_opcode(uint32_t op) {
#define IR_OPCODE(name, id, text) [id] = 1,
  static const unsigned char known[] = {ZX01_OPERATIONS(IR_OPCODE)};
#undef IR_OPCODE
  return op < sizeof known && known[op];
}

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
  const uint32_t *at, *end;
} IrCursor;

static inline const uint32_t *ir_read_block(IrCursor *cursor, uint32_t *params,
                                            uint32_t *count) {
  const uint32_t *p = cursor->at;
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

static inline const uint32_t *ir_read_op(IrCursor *cursor, uint32_t *op, uint32_t *type,
                                         uint32_t *n) {
  const uint32_t *p = cursor->at;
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
  uint32_t *a;
  uint32_t n, result, line;
  /* Tags occupy one byte each in the instruction header. Keep full-width
   * operand counts for long calls and branches. */
  uint8_t op, type, live;
} IrOp;

typedef struct {
  uint32_t params, first;
  const uint32_t *types;
  uint32_t count, start;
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

/* Borrow declarations only while checking one function. Signature offsets
 * survive growth of the output graph between functions. Synthesized slot
 * accessors follow the producer functions and have no captures. */
typedef struct {
  const ZxProgram *program;
  const uint32_t *words, *offsets;
  uint32_t count, current, module, imports;
} IrDeclarations;

static inline void ir_check_call(const IrIndex *index, const IrDeclarations *decl,
                                 const IrOp *op) {
  if (!op->n || op->a[0] >= decl->count) {
    zx_error("invalid IR callee");
  }
  uint32_t id = op->a[0], captures = 0;
  if (id < decl->program->function_count) {
    const ZxFunction *fn = &decl->program->functions[id];
    if (fn->module >= decl->program->module_count ||
        decl->program->modules[fn->module].init == id) {
      zx_error("IR reference to initializer");
    }
    captures = fn->captures;
  }
  if (op->op == ZX01_CLOSURE) {
    if (op->type != ZX01_FN || op->n - 1 != captures) {
      zx_error("invalid IR closure");
    }
    for (uint32_t k = 1; k < op->n; k++) {
      if (ir_value_type(index, op->a[k]) != ZX01_CELL) {
        zx_error("IR capture is not a cell");
      }
    }
    return;
  }
  const uint32_t *sig = decl->words + decl->offsets[id];
  if (captures || op->n - 1 != sig[0] || sig[op->n] != op->type || sig[op->n + 1]) {
    zx_error("invalid IR direct signature");
  }
  for (uint32_t k = 1; k < op->n; k++) {
    if (ir_value_type(index, op->a[k]) != sig[k]) {
      zx_error("invalid IR argument type");
    }
  }
}

static inline void ir_check_global(const IrIndex *index, const IrDeclarations *decl,
                                   const IrOp *op) {
  int set = op->op == ZX01_GLOBAL_SET;
  const uint32_t *a = op->a;
  if (op->n != 2u + set || a[0] >= decl->program->module_count) {
    zx_error("invalid IR global");
  }
  const ZxModule *m = &decl->program->modules[a[0]];
  if (a[1] >= m->slots) {
    zx_error("invalid IR global slot");
  }
  uint32_t type = m->types && m->types[a[1]] ? m->types[a[1]] : ZX01_DYN;
  if (set ? (op->type || ir_value_type(index, a[2]) != type) : op->type != type) {
    zx_error("invalid IR global type");
  }
  if (a[0] != decl->module) {
    for (uint32_t i = 0; !set && i < m->export_count; i++) {
      if (m->exports[i].slot == a[1]) {
        return;
      }
    }
    zx_error("invalid IR cross-module global access");
  }
}

static inline void ir_check_function(const IrIndex *index, const IrDeclarations *decl) {
  const ZxProgram *p = decl->program;
  if (decl->current >= decl->count || decl->module >= p->module_count) {
    zx_error("invalid IR function declaration");
  }
  int init = p->modules[decl->module].init == decl->current;
  uint32_t captures = !init && decl->current < p->function_count
                          ? p->functions[decl->current].captures
                          : 0;
  int environment = 0, debug = 0;
  const uint32_t *sig = decl->words + decl->offsets[decl->current];
  const IrBlock *entry = index->blocks;
  if (entry->params != sig[0] ||
      (entry->params && memcmp(entry->types, sig + 1, entry->params * sizeof *sig))) {
    zx_error("invalid IR entry signature");
  }
  uint32_t result = sig[1 + sig[0]];
  for (uint32_t b = 0; b < index->block_count; b++) {
    const IrBlock *block = index->blocks + b;
    for (uint32_t j = 0; j < block->count; j++) {
      const IrOp *op = index->ops + block->start + j;
      switch (op->op) {
      case ZX01_LINE:
        if (op->type || op->n != 1) {
          zx_error("invalid IR line marker");
        }
        break;
      case ZX01_DEBUG_INFO:
        if (op->type || b || j || op->n < 2 ||
            !((sig[sig[0] + 2] == 1 && op->n - 2 < captures) ||
              (!result && !sig[0] && op->n == 2))) {
          zx_error("invalid IR function debug metadata");
        }
        for (uint32_t k = 2; k < op->n; k++) {
          if (op->a[k] >= p->string_count) {
            zx_error("invalid IR capture name");
          }
        }
        debug = 1;
        break;
      case ZX01_DEBUG_SCOPE:
        if (!debug || op->type || op->n < 2 || (op->n & 1)) {
          zx_error("invalid IR debug scope");
        }
        for (uint32_t k = 2; k < op->n; k += 2) {
          uint32_t cell = op->a[k + 1];
          if (op->a[k] >= p->string_count || ir_value_type(index, cell) != ZX01_CELL ||
              (index->defs[cell] != UINT32_MAX &&
               index->ops[index->defs[cell]].op == ZX01_CAPTURE)) {
            zx_error("invalid IR debug local");
          }
        }
        break;
      case ZX01_GLOBAL_GET:
      case ZX01_GLOBAL_SET:
        ir_check_global(index, decl, op);
        break;
      case ZX01_STRING:
      case ZX01_HOST_BIND:
      case ZX01_RESOURCE:
      case ZX01_CAPTURE: {
        uint32_t limit = op->op == ZX01_STRING      ? p->string_count
                         : op->op == ZX01_HOST_BIND ? decl->imports
                         : op->op == ZX01_RESOURCE  ? p->resource_count
                                                    : captures;
        if (op->n != 1 || op->a[0] >= limit) {
          zx_error("invalid IR reference for operation %u", op->op);
        }
        break;
      }
      case ZX01_ENV_CELL:
        if (!init || b || environment) {
          zx_error("invalid IR environment cell");
        }
        environment = 1;
        break;
      case ZX01_ARGUMENT:
      case ZX01_REST:
        if (sig[sig[0] + 2] != 1 && sig[sig[0] + 2] != 2) {
          zx_error("invalid IR argument pack");
        }
        break;
      }
    }
    const IrOp *term = index->ops + block->start + block->count - 1;
    if (term->op == ZX01_RETURN &&
        (term->n != !!result ||
         (result && ir_value_type(index, term->a[0]) != result))) {
      zx_error("invalid IR return signature");
    }
  }
}

/* Validate even dead scalar operations before simplification. The independent
 * reader still validates the final serialized graph. */
static inline int ir_conversion(uint32_t mode, uint32_t from, uint32_t to) {
  int fi = from == ZX01_I32 || from == ZX01_I64, ti = to == ZX01_I32 || to == ZX01_I64;
  int ff = from == ZX01_F32 || from == ZX01_F64, tf = to == ZX01_F32 || to == ZX01_F64;
  switch (mode) {
  case 0:
    return from == ZX01_I64 && to == ZX01_I32;
  case 1:
  case 2:
    return from == ZX01_I32 && to == ZX01_I64;
  case 3:
  case 4:
    return fi && tf;
  case 5:
  case 6:
    return ff && ti;
  case 7:
    return from == ZX01_F32 && to == ZX01_F64;
  case 8:
    return from == ZX01_F64 && to == ZX01_F32;
  case 10:
    return ff && to == ZX01_I32;
  default:
    return 0;
  }
}

/* The reader only accepts a non-Boolean, non-f64 unbox when the producer
 * proves the exact tag. A block parameter carries no such proof. */
static inline int ir_boxable(uint32_t type) {
  return type && type != ZX01_CELL && type != ZX01_DYN && type != ZX01_I64;
}

static inline int ir_unbox(const IrIndex *index, uint32_t id, uint32_t type) {
  if (ir_value_type(index, id) != ZX01_DYN) {
    return 0;
  }
  if (type == ZX01_BOOL || type == ZX01_F64) {
    return 1;
  }
  uint32_t def = index->defs[id];
  if (def == UINT32_MAX) {
    return 0;
  }
  const IrOp *box = index->ops + def;
  if (box->op == ZX01_INTRINSIC && box->n && type) {
    return zx_wire_intrinsic_type(box->a[0], box->n > 1 ? box->a[1] : 0) == type;
  }
  return box->op == ZX01_BOX && box->n == 1 && ir_boxable(type) &&
         ir_value_type(index, box->a[0]) == type;
}

static inline void ir_check_intrinsic(const IrIndex *index, const IrOp *op,
                                      const IrDeclarations *decl) {
  ZxWireIntrinsic schema;
  const uint32_t *a = op->a;
  if (!op->n || !zx_wire_intrinsic(a[0], &schema) ||
      !zx_wire_intrinsic_shape(schema, op->n, op->type, op->n > 1 ? a[1] : 0)) {
    zx_error("invalid IR intrinsic signature");
  }
  for (uint32_t k = 1; k < op->n; k++) {
    uint32_t id = a[k];
    char role = zx_wire_intrinsic_role(schema, k - 1);
    if (role == 'v' && ir_value_type(index, id) != ZX01_DYN) {
      zx_error("invalid IR intrinsic argument");
    }
    if (decl && role == 's' && id >= decl->program->string_count) {
      zx_error("invalid IR intrinsic string");
    }
    if (decl && role == 'f') {
      const ZxProgram *p = decl->program;
      if (id >= decl->count) {
        zx_error("invalid IR intrinsic function");
      }
      if (id < p->function_count) {
        const ZxFunction *fn = &p->functions[id];
        if (fn->module >= p->module_count || fn->captures ||
            p->modules[fn->module].init == id) {
          zx_error("invalid IR intrinsic target");
        }
      }
    }
  }
}

static inline void ir_check_value(const IrIndex *index, const IrOp *op) {
  uint32_t code = op->op, type = op->type, n = op->n;
  const uint32_t *a = op->a;
  int integer = type == ZX01_I32 || type == ZX01_I64;
  int floating = type == ZX01_F32 || type == ZX01_F64;
  int ok;
  if (zx01_uses_distances(code)) {
    int div = code == ZX01_DIV || code == ZX01_FREM;
    ok = n == 2 && ((integer && !div) || (floating && (div || code <= ZX01_MUL))) &&
         ir_value_type(index, a[0]) == type && ir_value_type(index, a[1]) == type;
  } else if (code == ZX01_NEG || ZX01_FLOAT_UNARY(code) || code == ZX01_NOT) {
    ok = n == 1 &&
         (code == ZX01_NOT ? type == ZX01_BOOL
                           : floating || (integer && code == ZX01_NEG)) &&
         ir_value_type(index, a[0]) == type;
  } else {
    switch (code) {
    case ZX01_UNDEFINED:
    case ZX01_NULL:
      ok = !n && type == ZX01_DYN;
      break;
    case ZX01_STRING:
      ok = n == 1 && type == ZX01_TEXT;
      break;
    case ZX01_RESOURCE:
      ok = n == 1 && type == ZX01_BYTES;
      break;
    case ZX01_HOST_BIND:
      ok = n == 1 && type == ZX01_FN;
      break;
    case ZX01_BOX:
      ok = n == 1 && type == ZX01_DYN && ir_boxable(ir_value_type(index, a[0]));
      break;
    case ZX01_UNBOX:
      ok = n == 1 && ir_unbox(index, a[0], type);
      break;
    case ZX01_NEW:
      ok = n == 1 && type == ZX01_CELL && ir_value_type(index, a[0]) == ZX01_DYN;
      break;
    case ZX01_GET:
      ok = n == 1 && type == ZX01_DYN && ir_value_type(index, a[0]) == ZX01_CELL;
      break;
    case ZX01_SET:
    case ZX01_RENEW:
      ok = n == 2 && !type && ir_value_type(index, a[0]) == ZX01_CELL &&
           ir_value_type(index, a[1]) == ZX01_DYN &&
           (code != ZX01_RENEW || index->defs[a[0]] == UINT32_MAX ||
            index->ops[index->defs[a[0]]].op != ZX01_CAPTURE);
      break;
    case ZX01_ENV_CELL:
      ok = !n && type == ZX01_CELL;
      break;
    case ZX01_CAPTURE:
      ok = n == 1 && type == ZX01_CELL;
      break;
    case ZX01_ARGUMENT:
    case ZX01_REST:
      ok = n == 2 && type == ZX01_DYN && !a[0];
      break;
    case ZX01_CONST:
      ok = zx01_scalar(type) && n == 1u + (type == ZX01_I64 || type == ZX01_F64) &&
           (type != ZX01_BOOL || a[0] < 2);
      break;
    case ZX01_COMPARE: {
      uint32_t from = n == 3 ? ir_value_type(index, a[1]) : 0;
      ok = n == 3 && type == ZX01_BOOL && ir_value_type(index, a[2]) == from &&
           zx01_scalar(from) &&
           (a[0] < 2 || ((from == ZX01_I32 || from == ZX01_I64)
                             ? a[0] < 10
                             : from != ZX01_BOOL && a[0] >= 10 && a[0] <= 13));
      break;
    }
    case ZX01_SELECT:
      ok = n == 3 && type && type != ZX01_CELL &&
           ir_value_type(index, a[0]) == ZX01_BOOL &&
           ir_value_type(index, a[1]) == type && ir_value_type(index, a[2]) == type;
      break;
    case ZX01_BITS: {
      uint32_t from = n == 1 ? ir_value_type(index, a[0]) : 0;
      ok = (from == ZX01_I32 && type == ZX01_F32) ||
           (from == ZX01_F32 && type == ZX01_I32) ||
           (from == ZX01_I64 && type == ZX01_F64) ||
           (from == ZX01_F64 && type == ZX01_I64);
      break;
    }
    case ZX01_CONVERT:
      ok = n == 2 && ir_conversion(a[0], ir_value_type(index, a[1]), type);
      break;
    default:
      return;
    }
  }
  if (!ok) {
    zx_error("invalid IR value operation %u", code);
  }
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
