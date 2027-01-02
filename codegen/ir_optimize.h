#ifndef ZIRAN_IR_OPTIMIZE_H
#define ZIRAN_IR_OPTIMIZE_H
#include "typed_ir.h"
#include "../../zx/i32.h"
#include "../../zx/ssa.h"

/* Lowering keeps mutable word offsets until this final shared SSA pass. */
typedef IrOp CleanOp;
typedef IrBlock CleanBlock;

/* Most instructions have a fixed prefix of immediates followed by SSA values.
 * Index by the encoded opcode byte, including after constant folding. */
#define MIXED_OPERANDS (UINT32_MAX - 1)
static const uint32_t clean_prefix[256] = {
    [ZX01_CONST] = UINT32_MAX,
    [ZX01_STRING] = UINT32_MAX,
    [ZX01_UNDEFINED] = UINT32_MAX,
    [ZX01_NULL] = UINT32_MAX,
    [ZX01_CAPTURE] = UINT32_MAX,
    [ZX01_RESOURCE] = UINT32_MAX,
    [ZX01_HOST_BIND] = UINT32_MAX,
    [ZX01_ENV_CELL] = UINT32_MAX,
    [ZX01_LINE] = UINT32_MAX,
    [ZX01_DEBUG_INFO] = UINT32_MAX,
    [ZX01_GLOBAL_GET] = UINT32_MAX,
    [ZX01_CALL] = 1,
    [ZX01_CLOSURE] = 1,
    [ZX01_LOAD] = 1,
    [ZX01_STORE] = 1,
    [ZX01_MEMORY] = 1,
    [ZX01_COMPARE] = 1,
    [ZX01_CONVERT] = 1,
    [ZX01_GLOBAL_SET] = 2,
    [ZX01_JUMP] = 2,
    [ZX01_SCOPE_EXIT] = 2,
    [ZX01_DEBUG_SCOPE] = MIXED_OPERANDS,
    [ZX01_ARGUMENT] = MIXED_OPERANDS,
    [ZX01_REST] = MIXED_OPERANDS,
    [ZX01_INTRINSIC] = MIXED_OPERANDS,
    [ZX01_BRANCH] = MIXED_OPERANDS,
};

static int clean_mixed_value(const CleanOp *op, uint32_t k) {
  switch (op->op) {
  case ZX01_DEBUG_SCOPE:
    return k >= 3 && (k & 1);
  case ZX01_ARGUMENT:
  case ZX01_REST:
    return k == 0;
  case ZX01_INTRINSIC: {
    const char *roles = zx01_roles(op->a[0]);
    if (!roles) {
      zx_error("unknown cleanup intrinsic");
    }
    return k && zx01_role(op->a[0], roles, k - 1) == 'v';
  }
  case ZX01_BRANCH:
    return k == 0 || (k >= 3 && k != 3 + op->a[2] && k != 4 + op->a[2]);
  default:
    zx_error("unknown cleanup operand layout");
  }
}

#define CLEAN_VALUE(inst, k)                                                           \
  ((k) >= clean_prefix[(inst)->op] ||                                                  \
   (clean_prefix[(inst)->op] == MIXED_OPERANDS && clean_mixed_value((inst), (k))))

/* Total, identity-free operations only. Retain checked conversions and unboxing,
 * integer division, memory, allocation, calls and all debug records. A box that
 * nothing reads goes too: one dynamic value keeps a function off the typed route. */
static const unsigned char total_operation[256] = {
    [ZX01_BOX] = 1,       [ZX01_GLOBAL_GET] = 1, [ZX01_CONST] = 1, [ZX01_STRING] = 1,
    [ZX01_UNDEFINED] = 1, [ZX01_NULL] = 1,       [ZX01_BITS] = 1,  [ZX01_SELECT] = 1,
    [ZX01_ADD] = 1,       [ZX01_SUB] = 1,        [ZX01_MUL] = 1,   [ZX01_DIV] = 1,
    [ZX01_FREM] = 1,      [ZX01_BAND] = 1,       [ZX01_BOR] = 1,   [ZX01_XOR] = 1,
    [ZX01_SHL] = 1,       [ZX01_LSHR] = 1,       [ZX01_ASHR] = 1,  [ZX01_COMPARE] = 1,
    [ZX01_NEG] = 1,       [ZX01_FLOOR] = 1,      [ZX01_CEIL] = 1,  [ZX01_TRUNC] = 1,
    [ZX01_SQRT] = 1,      [ZX01_NOT] = 1,
};

/* The only operand-dependent case is a checked float-to-integer conversion.
   Both callers read the encoded opcode byte or a known scalar opcode. */
static inline int ir_pure(uint32_t code, uint32_t type, const uint32_t *args) {
  return code == ZX01_CONVERT ? args[0] != 5 && args[0] != 6
                              : type != ZX01_VOID && total_operation[code];
}

#define CLEAN_PURE(inst) ir_pure((inst)->op, (inst)->type, (inst)->a)

/* No error and no call comes from these, so nothing asks for their line. */
static int clean_silent(const CleanOp *op) {
  switch (op->op) {
  case ZX01_INTRINSIC:
    return op->a[0] == ZX_OP_ARRAY || op->a[0] == ZX_OP_OBJECT ||
           op->a[0] == ZX_OP_BUILTIN || op->a[0] == ZX_OP_VARARGS;
  case ZX01_NEW:
  case ZX01_GET:
  case ZX01_SET:
  case ZX01_GLOBAL_SET:
  case ZX01_CLOSURE:
  case ZX01_REST:
  case ZX01_JUMP:
  case ZX01_BRANCH:
  case ZX01_SCOPE_EXIT:
  case ZX01_RETURN:
  case ZX01_DEBUG_INFO:
  case ZX01_DEBUG_SCOPE:
  case ZX01_LINE:
  case ZX01_ENV_CELL:
  case ZX01_CAPTURE:
  case ZX01_ARGUMENT:
    return 1;
  default:
    return CLEAN_PURE(op);
  }
}

static uint32_t clean_alias(uint32_t *alias, uint32_t id) {
  uint32_t root = id;
  while (alias[root] != root) {
    root = alias[root];
  }
  while (alias[id] != id) {
    uint32_t next = alias[id];
    alias[id] = root;
    id = next;
  }
  return root;
}

/* Resolve block arguments only after dominance and backedge checks. A folded
 * instruction keeps its SSA id. The normal liveness walk then drops operands
 * used only by the calculation, retaining effects and any trapping operations. */
static const CleanOp *constant_input(const CleanOp *ops, uint32_t index,
                                     uint32_t type) {
  if (index == UINT32_MAX || ops[index].op != ZX01_CONST || ops[index].type != type) {
    return NULL;
  }
  return ops + index;
}

static double constant_double(const CleanOp *op) {
  uint64_t bits = (uint64_t)op->a[1] << 32 | op->a[0];
  double x;
  memcpy(&x, &bits, sizeof x);
  return x;
}

/* Each candidate already owns two operand words, enough for binary64. */
static void folded_double(CleanOp *op, double result) {
  if (isfinite(result)) {
    uint64_t bits;
    memcpy(&bits, &result, sizeof bits);
    op->op = ZX01_CONST;
    op->a[0] = (uint32_t)bits;
    op->a[1] = (uint32_t)(bits >> 32);
  }
}

/* Only the typed word operation disappears. An effectful producer (including
 * a call masked by zero) remains a liveness root. Never apply these identities
 * to floating point, where signed zero and NaN make them unsound. */
static void simplify_word(CleanOp *op, const CleanOp *left, const CleanOp *right,
                          uint32_t *alias, uint32_t x, uint32_t y) {
  uint32_t code = op->op;
  if (x == y && (code == ZX01_BAND || code == ZX01_BOR)) {
    alias[op->result] = x;
  } else if (x == y && (code == ZX01_SUB || code == ZX01_XOR)) {
    op->op = ZX01_CONST;
    op->n = 1;
    op->a[0] = 0;
  } else if (left || right) {
    uint32_t k = (right ? right : left)->a[0];
    if ((!k && (code == ZX01_ADD || code == ZX01_BOR || code == ZX01_XOR ||
                (right && code == ZX01_SUB))) ||
        (k == 1 && code == ZX01_MUL) || (k == UINT32_MAX && code == ZX01_BAND) ||
        (right && !(k & 31) &&
         (code == ZX01_SHL || code == ZX01_LSHR || code == ZX01_ASHR))) {
      alias[op->result] = right ? x : y;
    } else if ((!k && (code == ZX01_BAND || code == ZX01_MUL)) ||
               (k == UINT32_MAX && code == ZX01_BOR)) {
      alias[op->result] = right ? y : x;
    }
  }
}

static void fold_binary(CleanOp *ops, CleanOp *op, const uint32_t *defs,
                        uint32_t *alias) {
  if (op->n != 2 || (op->type != ZX01_I32 && op->type != ZX01_F64)) {
    return;
  }
  uint32_t code = op->op;
  if (code == ZX01_CONVERT && op->type == ZX01_F64 &&
      (op->a[0] == 3 || op->a[0] == 4)) {
    const CleanOp *x =
        constant_input(ops, defs[clean_alias(alias, op->a[1])], ZX01_I32);
    if (x) {
      folded_double(op, op->a[0] == 3 ? zx_i32_signed(x->a[0]) : (int64_t)x->a[0]);
    }
    return;
  }
  if (code < ZX01_ADD || code > ZX01_ASHR) {
    return;
  }
  uint32_t lhs = alias[op->a[0]], rhs = alias[op->a[1]];
  if (alias[lhs] != lhs) {
    lhs = clean_alias(alias, lhs);
  }
  if (alias[rhs] != rhs) {
    rhs = clean_alias(alias, rhs);
  }
  const CleanOp *left = constant_input(ops, defs[lhs], op->type);
  const CleanOp *right = constant_input(ops, defs[rhs], op->type);
  if (!left || !right) {
    if (op->type == ZX01_I32) {
      simplify_word(op, left, right, alias, lhs, rhs);
    }
    return;
  }
  if (op->type == ZX01_I32) {
    if (code >= ZX01_SDIV && code <= ZX01_UREM && !right->a[0]) {
      return;
    }
    ZxValue x = {ZX_NUMBER, .number = left->a[0]};
    ZxValue y = {ZX_NUMBER, .number = right->a[0]};
    op->a[0] = (uint32_t)zx_i32(code, 0, x, y).number;
    op->op = ZX01_CONST;
    op->n = 1;
    return;
  }
  double x = constant_double(left), y = constant_double(right);
  if (!isfinite(x) || !isfinite(y) || (code == ZX01_DIV && y == 0)) {
    return;
  }
  double result;
  switch (code) {
  case ZX01_ADD:
    result = x + y;
    break;
  case ZX01_SUB:
    result = x - y;
    break;
  case ZX01_MUL:
    result = x * y;
    break;
  case ZX01_DIV:
    result = x / y;
    break;
  default:
    return;
  }
  folded_double(op, result);
}

static int exits_scope(const CleanOp *ops, const CleanBlock *block) {
  return ops[block->start + block->count - 1].op == ZX01_SCOPE_EXIT;
}

/* The blocks that make a value for a later block which can hold much memory. Null
 * without a scope exit, which would free it. */
static unsigned char *outlived_blocks(const CleanOp *ops, const CleanBlock *bs,
                                      uint32_t blocks, uint32_t *alias,
                                      const uint32_t *defs, const uint32_t *owner) {
  uint32_t b = 0;
  while (b < blocks && !exits_scope(ops, bs + b)) {
    b++;
  }
  if (b == blocks) {
    return NULL;
  }
  unsigned char *outlived = calloc(blocks, 1);
  if (!outlived) {
    zx_error("out of memory");
  }
  for (b = 0; b < blocks; b++) {
    for (uint32_t j = bs[b].start; j < bs[b].start + bs[b].count; j++) {
      const CleanOp *op = &ops[j];
      for (uint32_t k = 0; op->live && k < op->n; k++) {
        if (!CLEAN_VALUE(op, k)) {
          continue;
        }
        uint32_t v = alias[op->a[k]];
        if (owner[v] == b || defs[v] == UINT32_MAX || CLEAN_PURE(&ops[defs[v]])) {
          continue;
        }
        uint32_t type = ops[defs[v]].type;
        outlived[owner[v]] |=
            type == ZX01_DYN || type == ZX01_ARRAY || type == ZX01_OBJECT;
      }
    }
  }
  return outlived;
}

/* Whether BLOCK only returns. That frees every value, so nothing has to be freed
 * before. */
static int only_returns(const CleanOp *ops, const CleanBlock *block) {
  const CleanOp *op = ops + block->start, *last = op + block->count - 1;
  while (op < last && CLEAN_PURE(op)) {
    op++;
  }
  return op == last && op->op == ZX01_RETURN;
}

/* Validate every use before folding can remove its producer or consumer.
 * The straight-line case has only entry and an optional successor. */
static void check_uses(const IrIndex *index, const ZxSsaDominator *dom,
                       const IrDeclarations *decl) {
  for (uint32_t b = 0; b < index->block_count; ++b) {
    const IrBlock *block = index->blocks + b;
    uint32_t available = block->first + block->params;
    for (uint32_t j = 0; j < block->count; ++j) {
      const IrOp *op = index->ops + block->start + j;
      if (op->op == ZX01_LOAD || op->op == ZX01_STORE || op->op == ZX01_MEMORY) {
        ir_check_memory(index, op);
      } else if (decl && (op->op == ZX01_CALL || op->op == ZX01_CLOSURE)) {
        ir_check_call(index, decl, op);
      } else if (op->op == ZX01_INTRINSIC) {
        ir_check_intrinsic(index, op, decl);
      } else {
        ir_check_value(index, op);
      }
      for (uint32_t k = 0; k < op->n; ++k) {
        if (!CLEAN_VALUE(op, k)) {
          continue;
        }
        uint32_t id = op->a[k];
        if (id >= index->values ||
            (dom ? !zx_ssa_use(dom, index->block_count, index->owners[id], b, id,
                               available)
                 : id >= available)) {
          zx_error("unavailable IR value %u in block %u operation %u", id, b, j);
        }
      }
      available += op->type != ZX01_VOID;
    }
  }
}

/* Rebuild the definition index from the actual word stream on both passes.
 * Verification borrows the same workspace but never changes the body. */
static uint32_t ir_graph_pass(IrWords *body, IrWords *lines, IrWords *control,
                              IrWords *scratch, uint32_t values,
                              const IrDeclarations *decl, int verify_only) {
  if (!body->size || !body->words[0] || body->words[0] > (body->size - 1) / 3) {
    zx_error("invalid IR block count");
  }
  uint32_t blocks = body->words[0], value = 0, count = 0;
  /* Keep blocks first and grow the operation index by each block's actual
   * instruction count. Long operand lists need no extra index records.
   * The edge table occupies the tail only after the final growth. */
  uint64_t fixed = (uint64_t)blocks * (sizeof(CleanBlock) + sizeof(ZxSsaBlock));
  CleanBlock *bs = NULL;
  CleanOp *ops = NULL;
  /* Verification needs only definition and owner IDs. During optimization
   * the work queue and predecessor heads expire before final remapping. */
  uint64_t words =
      verify_only ? 2ULL * values
                  : 4ULL * values + 8ULL * blocks + ((uint64_t)values + blocks + 3) / 4;
  if (words > UINT32_MAX / 4) {
    zx_error("ZX01 cleanup graph too large");
  }
  scratch->size = 0;
  uint32_t *defs = ir_reserve(scratch, words ? words : 1), *owner = defs + values;
  uint32_t *alias = NULL, *queue = NULL, *incoming = NULL, *heads = NULL, *pred = NULL;
  uint32_t pred_count = 0;
  unsigned char *pinned = NULL, *live = NULL;
  if (!verify_only) {
    alias = owner + values;
    queue = alias + values;
    incoming = queue + values;
    heads = incoming + blocks;
    pred = heads + blocks;
    pinned = (unsigned char *)(pred + 6 * blocks);
    live = pinned + blocks;
    for (uint32_t v = 0; v < values; v++) {
      alias[v] = v;
    }
    memset(incoming, 0, blocks * sizeof *incoming);
    memset(heads, 0xff, blocks * sizeof *heads);
    memset(pinned, 0, (size_t)blocks + values);
  }
  /* Lowering numbers parameters and results in stream order. Initialize each
     definition here while its instruction and block are already in hand. */
  int debug = 0;
  IrCursor cursor = {body->words + 1, body->words + body->size};
  for (uint32_t b = 0; b < blocks; b++) {
    uint32_t params, instructions;
    const uint32_t *types = ir_read_block(&cursor, &params, &instructions);
    uint64_t bytes = fixed + ((uint64_t)count + instructions) * sizeof(CleanOp);
    if (bytes > (UINT32_MAX & ~3u)) {
      zx_error("ZX01 cleanup records too large");
    }
    control->size = 0;
    bs = (CleanBlock *)ir_reserve(control, (bytes + 3) / 4);
    ops = (CleanOp *)(bs + blocks);
    CleanBlock *block = &bs[b];
    *block = (CleanBlock){.types = types,
                          .params = params,
                          .count = instructions,
                          .first = value,
                          .start = count};
    if (block->params > values - value) {
      zx_error("ZX01 excess block parameters");
    }
    for (uint32_t k = 0; k < block->params; k++, value++) {
      if (!block->types[k] || !ir_type(block->types[k])) {
        zx_error("invalid IR type %u in block %u parameter %u", block->types[k], b, k);
      }
      defs[value] = UINT32_MAX;
      owner[value] = b;
    }
    for (uint32_t j = 0; j < block->count; j++) {
      CleanOp *op = &ops[count++];
      op->live = 0;
      uint32_t code, type;
      const uint32_t *args = ir_read_op(&cursor, &code, &type, &op->n);
      /* Only the optimizer owns a writable operand span for in-place rewrites. */
      op->a = body->words + (args - body->words);
      op->op = (uint8_t)code;
      op->type = (uint8_t)type;
      if (!ir_opcode(op->op) || !ir_type(op->type)) {
        zx_error("invalid IR instruction %u type %u in block %u operation %u", op->op,
                 op->type, b, j);
      }
      if (!op->n && (op->op == ZX01_CONVERT || op->op == ZX01_INTRINSIC)) {
        zx_error("missing IR selector");
      }
      if (op->op >= ZX01_JUMP && j + 1 != block->count) {
        zx_error("early IR terminator in block %u", b);
      }
      debug |= op->op == ZX01_DEBUG_INFO || op->op == ZX01_DEBUG_SCOPE;
      if (op->type) {
        if (value == values) {
          zx_error("ZX01 excess instruction results");
        }
        defs[value] = count - 1;
        owner[value] = b;
        op->result = value++;
      } else {
        op->result = UINT32_MAX;
      }
      op->line = count <= lines->size ? lines->words[count - 1] : 0;
    }
  }
  if (cursor.at != cursor.end || value != values) {
    zx_error("ZX01 incomplete value table");
  }
  if (verify_only && lines->size != count) {
    zx_error("IR line count does not match rewritten instructions");
  }
  ZxSsaBlock *cfg = (ZxSsaBlock *)(ops + count);
  IrIndex index = {bs, ops, defs, owner, blocks, values};
  if (decl) {
    ir_check_function(&index, decl);
  }
  for (uint32_t b = 0; b < blocks; b++) {
    CleanOp *term = &ops[bs[b].start + bs[b].count - 1];
    ir_check_terminator(&index, b, term);
    cfg[b].count = 0;
    if (!verify_only && term->op == ZX01_SCOPE_EXIT &&
        only_returns(ops, bs + term->a[0])) {
      term->op = ZX01_JUMP;
    }
    /* Both paths transfer the same immutable values. Evaluating the condition
     * has already happened; its effectful or trapping producers remain roots. */
    if (!verify_only && term->op == ZX01_BRANCH) {
      uint32_t n = term->a[2];
      if (term->n == 5 + 2 * n &&
          !memcmp(term->a + 1, term->a + 3 + n, (n + 2) * sizeof *term->a)) {
        term->op = ZX01_JUMP;
        term->a++;
        term->n = n + 2;
      }
    }
    if (term->op == ZX01_BRANCH) {
      cfg[b].count = 2;
      cfg[b].edges[0] = term->a[1];
      cfg[b].edges[1] = term->a[3 + term->a[2]];
    } else if (term->op == ZX01_JUMP || term->op == ZX01_SCOPE_EXIT) {
      cfg[b].count = 1;
      cfg[b].edges[0] = term->a[0];
    }
    if (verify_only) {
      continue;
    }
    uint32_t at = term->op == ZX01_BRANCH ? 1 : 0;
    for (uint32_t k = 0; k < cfg[b].count; k++) {
      uint32_t target = cfg[b].edges[k];
      incoming[target]++;
      pinned[target] |= term->op == ZX01_SCOPE_EXIT;
      pred[3 * pred_count] = heads[target];
      pred[3 * pred_count + 1] = bs[b].start + bs[b].count - 1;
      pred[3 * pred_count + 2] = at;
      heads[target] = pred_count++;
      at += 2 + term->a[at + 1];
    }
  }
  uint32_t next = 0, *map = queue, *block_map = heads;
  /* Lowering emits a separate entry even for straight-line functions. */
  if ((blocks == 1 && !cfg[0].count) ||
      (blocks == 2 && cfg[0].count == 1 && cfg[0].edges[0] == 1 && !bs[1].params &&
       !cfg[1].count)) {
    check_uses(&index, NULL, decl);
    if (verify_only) {
      return values;
    }
    /* Every operand precedes its use and folding only aliases an earlier
       representative. One reverse walk marks the complete dependency set,
       including inputs of trapping operations whose results are unused. */
    for (uint32_t j = 0; j < count; j++) {
      fold_binary(ops, &ops[j], defs, alias);
    }
    for (uint32_t j = count; j-- > 0;) {
      CleanOp *op = &ops[j];
      if ((!op->type || !live[op->result]) && CLEAN_PURE(op)) {
        continue;
      }
      op->live = 1;
      for (uint32_t k = 0; k < op->n; k++) {
        if (CLEAN_VALUE(op, k)) {
          live[alias[op->a[k]]] = 1;
        }
      }
    }
    goto remap;
  }
  const char *error;
  ZxSsaDominator *dom = zx_ssa_dominators(cfg, blocks, &error);
  if (!dom) {
    zx_error("cleanup graph: %s", error);
  }
  check_uses(&index, dom, decl);
  if (verify_only) {
    free(dom);
    return values;
  }
  /* Parameters have no defining operation. Reuse their empty definition
   * slots for alias candidates and restore them before folding or marking. */
  uint32_t changes;
  do {
    changes = 0;
    /* Only outstanding block parameters can acquire an alias. Walk their
       incoming edges until two distinct representatives disagree. Gather
       before applying so all edges see the same round of substitutions. */
    for (uint32_t b = 1; b < blocks; b++) {
      if (pinned[b]) {
        continue;
      }
      for (uint32_t k = 0; k < bs[b].params; k++) {
        uint32_t v = bs[b].first + k;
        if (alias[v] != v) {
          continue;
        }
        uint32_t common = UINT32_MAX;
        for (uint32_t e = heads[b]; e != UINT32_MAX; e = pred[3 * e]) {
          CleanOp *term = &ops[pred[3 * e + 1]];
          uint32_t a = alias[term->a[pred[3 * e + 2] + 2 + k]];
          if (alias[a] != a) {
            a = clean_alias(alias, a);
          }
          if (a == v) {
            continue;
          }
          if (common != UINT32_MAX && common != a) {
            common = UINT32_MAX;
            break;
          }
          common = a;
        }
        /* Ignore self backedges only with an external dominating definition.
         * Same-block instruction definitions cannot dominate block entry. */
        if (common != UINT32_MAX && owner[common] != b &&
            zx_ssa_dominates(dom, blocks, owner[common], b)) {
          defs[v] = common;
          queue[changes++] = v;
        }
      }
    }
    for (uint32_t i = 0; i < changes; i++) {
      uint32_t v = queue[i];
      uint32_t a = defs[v];
      defs[v] = UINT32_MAX;
      alias[v] = alias[a] == a ? a : clean_alias(alias, a);
    }
  } while (changes);
  free(dom);
  /* Resolve all aliases before seeding liveness, even across backward edges. */
  for (uint32_t j = 0; j < count; j++) {
    fold_binary(ops, &ops[j], defs, alias);
  }
  /* Folding can redirect an earlier alias. Freeze each chain once before
   * liveness, lifetime checks and emission read its final representative. */
  for (uint32_t v = 0; v < values; v++) {
    if (alias[alias[v]] != alias[v]) {
      clean_alias(alias, v);
    }
  }
  uint32_t head = 0, tail = 0;
#define CLEAN_ROOT(id)                                                                 \
  do {                                                                                 \
    uint32_t v_ = alias[(id)];                                                         \
    if (!live[v_]) {                                                                   \
      live[v_] = 1;                                                                    \
      queue[tail++] = v_;                                                              \
    }                                                                                  \
  } while (0)
  /* Scope-exit arity also controls lifetime clearing in the execution reader. */
  for (uint32_t b = 0; b < blocks; b++) {
    if (pinned[b]) {
      for (uint32_t k = 0; k < bs[b].params; k++) {
        CLEAN_ROOT(bs[b].first + k);
      }
    }
  }
  for (uint32_t j = 0; j < count; j++) {
    CleanOp *op = &ops[j];
    if (!CLEAN_PURE(op)) {
      op->live = 1;
      /* Edge arguments are visited only for live destination parameters. */
      if (op->op == ZX01_JUMP || op->op == ZX01_SCOPE_EXIT) {
        continue;
      }
      if (op->op == ZX01_BRANCH) {
        CLEAN_ROOT(op->a[0]);
        continue;
      }
      for (uint32_t k = 0; k < op->n; k++) {
        if (CLEAN_VALUE(op, k)) {
          CLEAN_ROOT(op->a[k]);
        }
      }
    }
  }
  while (head < tail) {
    uint32_t v = queue[head++];
    if (defs[v] != UINT32_MAX) {
      CleanOp *op = &ops[defs[v]];
      if (op->live) {
        continue; /* Already seeded all inputs of this effectful operation. */
      }
      op->live = 1;
      for (uint32_t k = 0; k < op->n; k++) {
        if (CLEAN_VALUE(op, k)) {
          CLEAN_ROOT(op->a[k]);
        }
      }
    } else if (owner[v]) {
      uint32_t target = owner[v], k = v - bs[target].first;
      for (uint32_t e = heads[target]; e != UINT32_MAX; e = pred[3 * e]) {
        CleanOp *term = &ops[pred[3 * e + 1]];
        CLEAN_ROOT(term->a[pred[3 * e + 2] + 2 + k]);
      }
    }
  }
#undef CLEAN_ROOT
remap:
  for (uint32_t b = 0; b < blocks; b++) {
    for (uint32_t k = 0; k < bs[b].params; k++) {
      uint32_t v = bs[b].first + k;
      if (!b || (alias[v] == v && live[v])) {
        map[v] = next++;
      }
    }
    for (uint32_t j = bs[b].start; j < bs[b].start + bs[b].count; j++) {
      if (ops[j].live && ops[j].type) {
        map[ops[j].result] = next++;
      }
    }
  }
  uint32_t kept = 0;
  unsigned char *outlived = outlived_blocks(ops, bs, blocks, alias, defs, owner);
  for (uint32_t b = 0; b < blocks; b++) {
    int merge = 0;
    if (b && !debug && incoming[b] == 1) {
      CleanOp *prev = &ops[bs[b - 1].start + bs[b - 1].count - 1];
      merge = prev->op == ZX01_JUMP && prev->a[0] == b;
      /* An entry block has no scope exit, and its values outlive all of them. */
      if (kept == 1 && outlived && (outlived[b] || exits_scope(ops, bs + b))) {
        merge = 0;
      }
      for (uint32_t k = 0; k < bs[b].params; k++) {
        uint32_t v = bs[b].first + k;
        if (alias[v] == v && live[v]) {
          merge = 0;
        }
      }
      if (merge) {
        prev->live = 0;
      }
    }
    block_map[b] = merge ? kept - 1 : kept++;
  }
  /* Every transformation preserves order and can only remove words. Compact
   * the graph in place, never writing past the record being consumed. */
  uint32_t *out = body->words;
  *out++ = kept;
  /* There is at most one output line per input instruction. Generated
   * accessors may have no input line table, so ensure space for them too. */
  if (lines->capacity < count) {
    ir_reserve(lines, count - lines->size);
  }
  lines->size = 0;
  uint32_t *instruction_count = NULL;
  for (uint32_t b = 0; b < blocks; b++) {
    if (!b || block_map[b] != block_map[b - 1]) {
      uint32_t *params = out++;
      *params = 0;
      for (uint32_t k = 0; k < bs[b].params; k++) {
        uint32_t v = bs[b].first + k;
        if (!b || (alias[v] == v && live[v])) {
          (*params)++;
          *out++ = bs[b].types[k];
        }
      }
      instruction_count = out++;
      *instruction_count = 0;
    }
    for (uint32_t j = bs[b].start; j < bs[b].start + bs[b].count; j++) {
      CleanOp *op = &ops[j];
      if (!op->live) {
        continue;
      }
      (*instruction_count)++;
      lines->words[lines->size++] = op->line && !clean_silent(op) ? op->line : 0;
      /* Remap before moving: later intrinsic roles still need operand zero.
       * For edges the write index never overtakes the next unread argument. */
      uint32_t n = op->n;
      if (j + 1 == bs[b].start + bs[b].count && cfg[b].count) {
        uint32_t at = op->op == ZX01_BRANCH ? 1 : 0;
        n = at;
        if (at) {
          op->a[0] = map[alias[op->a[0]]];
        }
        for (uint32_t e = 0; e < cfg[b].count; e++) {
          uint32_t target = op->a[at], arity = op->a[at + 1];
          op->a[n++] = block_map[target];
          uint32_t *kept_args = &op->a[n++];
          *kept_args = 0;
          for (uint32_t k = 0; k < arity; k++) {
            uint32_t v = bs[target].first + k;
            if (alias[v] == v && live[v]) {
              (*kept_args)++;
              op->a[n++] = map[alias[op->a[at + 2 + k]]];
            }
          }
          at += 2 + arity;
        }
      } else {
        /* Fixed layouts can write the final IDs straight to the compacted
           stream. The output header never overlaps the unread operands. */
        uint32_t prefix = clean_prefix[op->op];
        if (prefix != MIXED_OPERANDS) {
          *out++ = ir_header(op->op, op->type, n);
          if (n >= UINT16_MAX) {
            *out++ = n;
          }
          uint32_t k = 0;
          for (; k < prefix && k < n; k++) {
            *out++ = op->a[k];
          }
          for (; k < n; k++) {
            *out++ = map[alias[op->a[k]]];
          }
          continue;
        }
        for (uint32_t k = 0; k < n; k++) {
          if (clean_mixed_value(op, k)) {
            op->a[k] = map[alias[op->a[k]]];
          }
        }
      }
      *out++ = ir_header(op->op, op->type, n);
      if (n >= UINT16_MAX) {
        *out++ = n;
      }
      if (n && out != op->a) {
        memmove(out, op->a, n * sizeof *out);
      }
      out += n;
    }
  }
  body->size = out - body->words;
  free(outlived);
  return next;
}

static void ir_optimize(IrWords *body, IrWords *lines, IrWords *control,
                        IrWords *scratch, uint32_t values, const IrDeclarations *decl) {
  uint32_t kept = ir_graph_pass(body, lines, control, scratch, values, decl, 0);
  ir_graph_pass(body, lines, control, scratch, kept, decl, 1);
}

#undef CLEAN_VALUE
#undef CLEAN_PURE
#undef MIXED_OPERANDS

#endif
