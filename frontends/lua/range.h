/* A host can opt into counted calls on its own native objects. The provider
 * must reject unrecognized methods and inputs without observable effects.
 * The original ZX loop remains authoritative for dynamic Lua operations. */
#include "../../../zx/series.h"

typedef struct {
  unsigned op;
  LuaNode *offset, *operand;
  double modulus, subtract;
} RangeArg;

static LuaNode *range_value(LuaNode *n) {
  while (n && n->kind == LUA_PAREN) {
    n = n->a;
  }
  return n;
}

static int range_local(LuaNode *n, LuaVar *var) {
  return n && n->kind == LUA_LOCAL && n->var == var;
}

static int range_constant(LuaNode *n, LuaVar *index, LuaVar *temporary) {
  return n->kind == LUA_NUMBER || (n->kind == LUA_LOCAL && !n->var->captured &&
                                   n->var != index && n->var != temporary);
}

/* Admit only one integer induction variable, an optional integer offset
 * and remainder, and one final arithmetic operation. The provider checks the
 * dynamic types, finite values and exact integer span before it runs. */
static int range_argument(RangeArg *arg, LuaNode *node, LuaVar *index,
                          LuaVar *temporary, LuaNode *binding) {
  LuaNode *n = range_value(node);
  if (range_local(n, temporary)) {
    n = range_value(binding);
  }
  /* A binary operation on two number literals has no lookup or user
   * conversion. Emit the ordinary expression once, including its normal
   * rounding, and let the provider check the resulting scalar. */
  if (range_constant(n, index, temporary) ||
      (n->kind == LUA_BINARY && n->op >= ZX_LUA_ADD && n->op <= ZX_LUA_DIV &&
       n->a->kind == LUA_NUMBER && n->b->kind == LUA_NUMBER)) {
    arg->op = ZX_SERIES_CONSTANT;
    arg->operand = n;
    return 1;
  }
  arg->op = ZX_SERIES_LINEAR;
  if (n->kind == LUA_UNARY && n->op == ZX_LUA_UNM) {
    arg->op = ZX_SERIES_NEGATE;
    n = range_value(n->a);
  } else if (n->kind == LUA_BINARY && n->op >= ZX_LUA_ADD && n->op <= ZX_LUA_DIV) {
    static const unsigned ops[] = {ZX_SERIES_ADD, ZX_SERIES_SUBTRACT,
                                   ZX_SERIES_MULTIPLY, ZX_SERIES_DIVIDE};
    if (range_constant(n->b, index, temporary)) {
      arg->op = ops[n->op];
      arg->operand = n->b;
      n = range_value(n->a);
    } else if (n->op == ZX_LUA_SUB && range_constant(n->a, index, temporary)) {
      arg->op = ZX_SERIES_REVERSE;
      arg->operand = n->a;
      n = range_value(n->b);
    } else {
      return 0;
    }
  }
  if (range_local(n, temporary)) {
    n = range_value(binding);
  }
  if (n->kind == LUA_BINARY && n->op == ZX_LUA_MOD && n->b->kind == LUA_NUMBER &&
      n->b->number > 0) {
    arg->modulus = n->b->number;
    n = range_value(n->a);
  }
  if (n->kind == LUA_BINARY && n->op == ZX_LUA_ADD &&
      range_constant(n->b, index, temporary)) {
    arg->offset = n->b;
    n = range_value(n->a);
  } else if (n->kind == LUA_BINARY && n->op == ZX_LUA_SUB && n->b->kind == LUA_NUMBER) {
    arg->subtract = n->b->number;
    n = range_value(n->a);
  }
  return range_local(n, index);
}

static const char *range_provider(Emit *e, int map) {
  LuaModule *lua = e->module->lua;
  if (e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return NULL;
  }
  for (size_t i = 0; i < lua->global_count; i++) {
    LuaGlobal *global = &lua->globals[i];
    const char *name = map ? global->channel_map : global->method_range;
    if (name) {
      return name;
    }
  }
  return NULL;
}

static uint32_t range_scalar(Emit *e, LuaNode *value) {
  return value ? expression(e, value) : number(e, 0);
}

static void emit_series(Emit *e, Words *call, RangeArg *args, unsigned count) {
  for (unsigned i = 0; i < count; i++) {
    push(e, call, number(e, args[i].op));
    push(e, call,
         args[i].subtract ? number(e, -args[i].subtract)
                          : range_scalar(e, args[i].offset));
    push(e, call, number(e, args[i].modulus));
    push(e, call, range_scalar(e, args[i].operand));
  }
}

static uint32_t guard_math_entry(Emit *e, const char *name) {
  LuaModule *lua = e->module->lua;
  uint32_t guard = TEMP(e, GLOBAL_GET, (uint32_t)lua->library->index,
                        (uint32_t)lua->math_guard->slot);
  uint32_t valid = TEMP(e, CALL, guard, environment(e), string(e, name, strlen(name)));
  return EMIT(e, BRANCH, valid, 0);
}

/* The numerator and divisor are exact unsigned integers at execution time.
 * Their quotient is less than 2^32, and the distance to a different integer
 * exceeds the rounding error of a binary64 division. */
static int scaled_floor(RangeArg *arg, LuaNode *node, LuaVar *index) {
  LuaNode *fn = range_value(node);
  if (fn->kind != LUA_BINARY || fn->op != ZX_LUA_MUL ||
      !range_constant(fn->b, index, NULL)) {
    return 0;
  }
  LuaNode *scale = fn->b;
  fn = range_value(fn->a);
  if (fn->kind != LUA_CALL || fn->a->kind != LUA_INDEX ||
      fn->a->a->kind != LUA_GLOBAL || strcmp(fn->a->a->text, "math") ||
      fn->a->b->kind != LUA_STRING || fn->a->b->length != 5 ||
      memcmp(fn->a->b->text, "floor", 5) || !fn->list || fn->list->next) {
    return 0;
  }
  LuaNode *div = range_value(fn->list);
  if (div->kind != LUA_BINARY || div->op != ZX_LUA_DIV || div->b->kind != LUA_NUMBER ||
      !(div->b->number > 0)) {
    return 0;
  }
  LuaNode *input = range_value(div->a);
  double subtract = 0;
  if (input->kind == LUA_BINARY && input->op == ZX_LUA_SUB &&
      input->b->kind == LUA_NUMBER) {
    subtract = input->b->number;
    input = range_value(input->a);
  }
  if (!range_local(input, index)) {
    return 0;
  }
  *arg = (RangeArg){.op = ZX_SERIES_SCALED_QUOTIENT,
                    .modulus = div->b->number,
                    .operand = scale,
                    .subtract = subtract};
  return 1;
}

/* A reduction may consume one result directly, or two locals added in
 * source order. An optional read after a write must use the same prefix. */
static uint32_t method_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  const char *provider = range_provider(e, 0);
  LuaNode *body = loop->d->a;
  LuaVar *index = loop->vars, *temp = NULL, *acc = NULL;
  if (!provider || !body || index->captured ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1))) {
    return UINT32_MAX;
  }
  LuaNode *binding = NULL, *method = NULL, *read = NULL;
  unsigned width = 0, prefix = 0;
  if (body->kind == LUA_LOCAL_STATEMENT && body->list && !body->list->next &&
      body->list->kind != LUA_METHOD && !body->vars->next && !body->vars->captured) {
    temp = body->vars;
    binding = body->list;
    RangeArg checked = {0};
    if (!range_argument(&checked, binding, index, NULL, NULL)) {
      return UINT32_MAX;
    }
    body = body->next;
  }
  LuaVar *pair = NULL;
  if (body && body->kind == LUA_CALL_STATEMENT) {
    method = body->a;
    body = body->next;
  } else if (!temp && body && body->kind == LUA_LOCAL_STATEMENT && body->list &&
             !body->list->next && body->vars->next && !body->vars->next->next &&
             !body->vars->captured && !body->vars->next->captured) {
    pair = body->vars;
    method = body->list;
    body = body->next;
    if (!body) {
      return UINT32_MAX;
    }
  }
  if (body) {
    if (body->next || body->kind != LUA_ASSIGN || body->a->next ||
        body->a->kind != LUA_LOCAL || body->a->var->captured || !body->list ||
        body->list->next) {
      return UINT32_MAX;
    }
    acc = body->a->var;
    LuaNode *rhs = body->list;
    if (acc == index || acc == temp || acc == pair || (pair && acc == pair->next) ||
        rhs->kind != LUA_BINARY || rhs->op != ZX_LUA_ADD) {
      return UINT32_MAX;
    }
    if (pair) {
      if (rhs->a->kind != LUA_BINARY || rhs->a->op != ZX_LUA_ADD ||
          !range_local(rhs->a->a, acc) || !range_local(rhs->a->b, pair) ||
          !range_local(rhs->b, pair->next)) {
        return UINT32_MAX;
      }
      width = 2;
    } else {
      if (!range_local(rhs->a, acc) || rhs->b->kind != LUA_METHOD) {
        return UINT32_MAX;
      }
      width = 1;
      if (method) {
        read = rhs->b;
      } else {
        method = rhs->b;
      }
    }
  }
  /* A captured receiver must be read from its cell. Only a provider that
   * cannot invoke Lua may consume the span, so the cell stays unchanged. */
  if (!method || method->kind != LUA_METHOD ||
      (method->a->kind != LUA_LOCAL && method->a->kind != LUA_UPVALUE) ||
      method->a->var == index || method->a->var == temp || method->a->var == acc ||
      !method->list) {
    return UINT32_MAX;
  }
  if (read) {
    if (!range_local(read->a, method->a->var)) {
      return UINT32_MAX;
    }
    LuaNode *p = method->list;
    for (LuaNode *q = read->list; q; q = q->next, p = p->next) {
      if (!p || q->kind != LUA_LOCAL || !range_local(p, q->var)) {
        return UINT32_MAX;
      }
      prefix++;
    }
  }
  RangeArg args[8] = {0};
  unsigned count = 0;
  int used = !temp, floor_guard = 0;
  for (LuaNode *p = method->list; p; p = p->next) {
    if (count == 8) {
      return UINT32_MAX;
    }
    if (!temp && !width && ((LuaModule *)e->module->lua)->math_guard &&
        scaled_floor(&args[count], p, index)) {
      floor_guard = 1;
    } else if (!range_argument(&args[count], p, index, temp, binding) ||
               range_local(args[count].offset, acc) ||
               range_local(args[count].operand, acc)) {
      return UINT32_MAX;
    }
    used |= range_local(p, temp);
    count++;
  }
  if (!used) {
    return UINT32_MAX;
  }
  uint32_t dynamic = floor_guard ? guard_math_entry(e, "floor") : UINT32_MAX;
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, expression(e, method->a));
  push(e, &call, string(e, method->text, method->length));
  push(e, &call, read ? string(e, read->text, read->length) : nil(e));
  push(e, &call, number(e, prefix));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, acc ? acc->slot : number(e, 0));
  push(e, &call, number(e, width));
  emit_series(e, &call, args, count);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), result);
  uint32_t miss =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_NUMBER)), 0);
  if (acc) {
    move(e, acc->slot, result);
  }
  uint32_t done = jump(e);
  if (floor_guard) {
    patch(e, dynamic, 1, here(e));
  }
  patch(e, miss, 1, here(e));
  return done;
}

/* A single return of independent affine channels has no observable callback
 * state. Pass input positions and scalar operators to the host. It alone
 * knows the method identity, channel layout and quantization rules. */
static uint32_t channel_map(Emit *e, LuaNode *method) {
  if (method->kind != LUA_METHOD || method->a->kind != LUA_LOCAL ||
      method->a->var->captured || !method->list || method->list->next ||
      method->list->kind != LUA_FUNCTION) {
    return UINT32_MAX;
  }
  const char *provider = range_provider(e, 1);
  LuaFunction *fn = method->list->function;
  if (!provider || fn->vararg || fn->nupvalues || !fn->body || fn->body->next ||
      fn->body->kind != LUA_RETURN) {
    return UINT32_MAX;
  }
  unsigned source[8], op[8], count = 0;
  double operand[8];
  for (LuaNode *p = fn->body->list; p; p = p->next) {
    if (count == 8) {
      return UINT32_MAX;
    }
    LuaNode *n = range_value(p);
    op[count] = ZX_SERIES_LINEAR;
    operand[count] = 0;
    if (n->kind == LUA_BINARY && n->op >= ZX_LUA_ADD && n->op <= ZX_LUA_DIV) {
      static const unsigned operations[] = {ZX_SERIES_ADD, ZX_SERIES_SUBTRACT,
                                            ZX_SERIES_MULTIPLY, ZX_SERIES_DIVIDE};
      if (n->b->kind == LUA_NUMBER) {
        op[count] = operations[n->op];
        operand[count] = n->b->number;
        n = range_value(n->a);
      } else if (n->op == ZX_LUA_SUB && n->a->kind == LUA_NUMBER) {
        op[count] = ZX_SERIES_REVERSE;
        operand[count] = n->a->number;
        n = range_value(n->b);
      }
    }
    unsigned index = 0;
    for (LuaVar *param = fn->params; param; param = param->next) {
      if (range_local(n, param)) {
        break;
      }
      index++;
    }
    if (index >= (unsigned)fn->nparams) {
      return UINT32_MAX;
    }
    source[count++] = index;
  }
  if (!count) {
    return UINT32_MAX;
  }
  Words args = {0};
  push(e, &args, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &args, method->a->var->slot);
  push(e, &args, string(e, method->text, method->length));
  for (unsigned i = 0; i < count; i++) {
    push(e, &args, number(e, source[i]));
    push(e, &args, number(e, op[i]));
    push(e, &args, number(e, operand[i]));
  }
  uint32_t result = temporary(e, ZX_OP_CALL, args.data, args.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  return done;
}

static int range_literal(LuaNode *n, uint32_t *out) {
  n = range_value(n);
  if (!n || n->kind != LUA_NUMBER || !(n->number >= 0 && n->number <= UINT32_MAX) ||
      (uint32_t)n->number != n->number) {
    return 0;
  }
  *out = (uint32_t)n->number;
  return 1;
}

/* Fold a bounded period of exact nonnegative integer remainders. Restrict
 * the numerator to 32 bits and the period to 4096, so neither division nor
 * addition can lose a unit, and compiler work is independent of trip count.
 * A dynamic or fractional accumulator still observes every ordinary addition. */
static uint32_t periodic_sum(Emit *e, LuaNode *loop) {
  LuaNode *stmt = loop->d->a;
  uint32_t first, last, step = 1, modulus, factor = 1, offset = 0;
  LuaModule *lua = e->module->lua;
  if (e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG] || !stmt || stmt->next ||
      stmt->kind != LUA_ASSIGN || stmt->a->next || stmt->a->kind != LUA_LOCAL ||
      stmt->a->var->captured || loop->vars->captured || stmt->a->var == loop->vars ||
      !stmt->list || stmt->list->next || !range_literal(loop->a, &first) ||
      !range_literal(loop->b, &last) || first > last ||
      (loop->c && !range_literal(loop->c, &step)) || !step) {
    return UINT32_MAX;
  }
  LuaNode *add = range_value(stmt->list);
  if (add->kind != LUA_BINARY || add->op != ZX_LUA_ADD ||
      !range_local(add->a, stmt->a->var)) {
    return UINT32_MAX;
  }
  LuaNode *rem = range_value(add->b);
  if (rem->kind != LUA_BINARY || rem->op != ZX_LUA_MOD ||
      !range_literal(rem->b, &modulus) || !modulus || modulus > 4096) {
    return UINT32_MAX;
  }
  LuaNode *term = range_value(rem->a);
  if (term->kind == LUA_BINARY && term->op == ZX_LUA_ADD &&
      range_literal(term->b, &offset)) {
    term = range_value(term->a);
  }
  if (term->kind == LUA_BINARY && term->op == ZX_LUA_MUL) {
    if (range_literal(term->a, &factor)) {
      term = range_value(term->b);
    } else if (range_literal(term->b, &factor)) {
      term = range_value(term->a);
    }
  }
  if (!range_local(term, loop->vars) || (uint64_t)factor * last + offset > UINT32_MAX) {
    return UINT32_MAX;
  }
  uint64_t count = ((uint64_t)last - first) / step + 1, total = 0;
  for (uint32_t i = 0; i < modulus && i < count; i++) {
    uint32_t residue = ((first + step * i) * factor + offset) % modulus;
    total += residue * (count / modulus + (i < count % modulus));
  }
  uint32_t acc = stmt->a->var->slot;
  Words other = {0};
  guard_number(e, &other, acc);
  uint32_t zero = compare_numbers(e, ZX_LUA_EQ, acc, number(e, 0));
  uint32_t nonzero = EMIT(e, BRANCH, zero, 0);
  move(e, acc, number(e, (double)total));
  uint32_t done = jump(e);
  patch(e, nonzero, 1, here(e));
  patch(e, other.data[0], 1, here(e));
  return done;
}

static LuaNode *range_difference(LuaNode *test, LuaVar *index) {
  if (test->kind != LUA_BINARY || test->op != LUA_COMPARE_BASE + ZX_LUA_GT ||
      !range_constant(test->b, index, NULL)) {
    return NULL;
  }
  LuaNode *abs = range_value(test->a);
  if (abs->kind != LUA_CALL || abs->a->kind != LUA_INDEX ||
      abs->a->a->kind != LUA_GLOBAL || strcmp(abs->a->a->text, "math") ||
      abs->a->b->kind != LUA_STRING || abs->a->b->length != 3 ||
      memcmp(abs->a->b->text, "abs", 3) || !abs->list || abs->list->next) {
    return NULL;
  }
  LuaNode *delta = range_value(abs->list);
  if (delta->kind != LUA_BINARY || delta->op != ZX_LUA_SUB) {
    return NULL;
  }
  return delta;
}

/* Two results from an indexed method may feed a short-circuit tolerance
 * check. Neither expected series may read the locals created in the loop.
 * Older providers reject this 14-argument form before reading the array. */
static uint32_t checked_pair(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit,
                             const char *provider) {
  LuaNode *decl = loop->d->a, *stmt = decl->next, *read = decl->list;
  LuaVar *first = decl->vars, *index = loop->vars;
  if (!first || !first->next || first->next->next || first->captured ||
      first->next->captured || !read || read->next || read->kind != LUA_METHOD ||
      read->list || read->a->kind != LUA_INDEX || read->a->a->kind != LUA_LOCAL ||
      read->a->a->var->captured || read->a->a->var == index ||
      !range_local(read->a->b, index) || !stmt || stmt->next || stmt->kind != LUA_IF ||
      stmt->c || stmt->a->kind != LUA_OR) {
    return UINT32_MAX;
  }
  LuaNode *test[] = {range_value(stmt->a->a), range_value(stmt->a->b)};
  RangeArg expected[2] = {0};
  for (unsigned i = 0; i < 2; i++) {
    LuaNode *delta = range_difference(test[i], index);
    if (!delta || !range_local(delta->a, i ? first->next : first) ||
        test[i]->b->kind != LUA_NUMBER) {
      return UINT32_MAX;
    }
    LuaNode *value = range_value(delta->b);
    if (value->kind == LUA_BINARY && value->op == ZX_LUA_MUL &&
        value->a->kind == LUA_NUMBER && range_local(value->b, index)) {
      expected[i] = (RangeArg){.op = ZX_SERIES_MULTIPLY, .operand = value->a};
    } else if (!range_argument(expected + i, value, index, NULL, NULL)) {
      return UINT32_MAX;
    }
    for (LuaVar *var = first; var; var = var->next) {
      if (range_local(expected[i].operand, var) ||
          range_local(expected[i].offset, var)) {
        return UINT32_MAX;
      }
    }
  }
  uint32_t dynamic = guard_math_entry(e, "abs");
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, read->a->a->var->slot);
  push(e, &call, string(e, read->text, read->length));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, number(e, test[0]->b->number));
  push(e, &call, number(e, test[1]->b->number));
  emit_series(e, &call, expected, 2);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  patch(e, dynamic, 1, here(e));
  return done;
}

/* Skip a read-only loop only after the provider proves every comparison
 * succeeded. If any comparison fails, execute the original branch at its
 * original iteration. The Lua module checks math.abs without invoking any
 * user lookup, so replacement functions and __index retain their effects. */
static uint32_t checked_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  if (!stmt || loop->vars->captured ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1)) ||
      !lua->math_guard || e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].check_range;
  }
  if (!provider) {
    return UINT32_MAX;
  }
  if (stmt->kind == LUA_LOCAL_STATEMENT) {
    return checked_pair(e, loop, start, limit, provider);
  }
  if (stmt->next || stmt->kind != LUA_IF || stmt->c) {
    return UINT32_MAX;
  }
  LuaNode *test = range_value(stmt->a);
  LuaNode *delta = range_difference(test, loop->vars);
  if (!delta) {
    return UINT32_MAX;
  }
  LuaNode *read = range_value(delta->a);
  if (read->kind != LUA_METHOD || read->a->kind != LUA_LOCAL ||
      read->a->var->captured || read->a->var == loop->vars || !read->list) {
    return UINT32_MAX;
  }
  RangeArg args[9] = {0};
  if (!range_argument(args, delta->b, loop->vars, NULL, NULL)) {
    return UINT32_MAX;
  }
  unsigned count = 1;
  for (LuaNode *p = read->list; p; p = p->next) {
    if (count == 9 || !range_argument(args + count, p, loop->vars, NULL, NULL)) {
      return UINT32_MAX;
    }
    count++;
  }
  uint32_t dynamic = guard_math_entry(e, "abs");
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, read->a->var->slot);
  push(e, &call, string(e, read->text, read->length));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, range_scalar(e, test->b));
  emit_series(e, &call, args, count);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  patch(e, dynamic, 1, here(e));
  return done;
}

/* The host sees the raw table path. Evaluating a field here could trigger
 * __index even when the host declines the range. */
static int range_binding(LuaNode *n, LuaVar *index) {
  return n->kind == LUA_UPVALUE || (n->kind == LUA_LOCAL && n->var != index);
}

static uint32_t range_bytes(Emit *e, LuaNode *n) {
  uint32_t value = expression(e, n);
  return TEMP(e, CALL, entry(e, LUA_LIB_LITERAL), value);
}

static int same_index(LuaNode *node, LuaNode *array, LuaVar *index) {
  return node->kind == LUA_INDEX && node->a->kind == array->kind &&
         node->a->var == array->var && range_local(node->b, index);
}

static uint32_t call_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  LuaVar *index = loop->vars;
  /* A native writer may consume an array element just incremented in
   * this iteration. No key, lookup or expression here can call Lua. */
  LuaNode *array = NULL, *delta = NULL;
  if (stmt && stmt->kind == LUA_ASSIGN && !stmt->a->next &&
      stmt->a->kind == LUA_INDEX && range_binding(stmt->a->a, index) &&
      range_local(stmt->a->b, index) && stmt->list && !stmt->list->next &&
      stmt->list->kind == LUA_BINARY && stmt->list->op == ZX_LUA_ADD &&
      same_index(stmt->list->a, stmt->a->a, index) &&
      range_constant(stmt->list->b, index, NULL)) {
    array = stmt->a->a;
    delta = stmt->list->b;
    stmt = stmt->next;
  }
  if (!stmt || stmt->next || stmt->kind != LUA_CALL_STATEMENT ||
      stmt->a->kind != LUA_CALL || stmt->a->a->kind != LUA_INDEX || !stmt->a->list ||
      !stmt->a->list->next || index->captured ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1)) ||
      e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].call_range;
  }
  LuaNode *target = stmt->a->a, *receiver = stmt->a->list;
  if (!provider || target->b->kind != LUA_STRING ||
      (receiver->kind != LUA_STRING && !range_binding(receiver, index))) {
    return UINT32_MAX;
  }
  LuaNode *root = target->a, *path[2] = {NULL, NULL};
  unsigned depth = 0;
  while (depth < 2 && root->kind == LUA_INDEX && root->b->kind == LUA_STRING) {
    path[1 - depth++] = root->b;
    root = root->a;
  }
  if (root->kind == LUA_GLOBAL && depth < 2) {
    path[1 - depth] = root;
  } else if (!range_binding(root, index)) {
    return UINT32_MAX;
  }
  RangeArg args[8] = {0};
  unsigned count = 0;
  int floor_guard = 0;
  LuaNode *first = receiver->next;
  if (array) {
    if (!same_index(first, array, index) || !first->next || first->next->next) {
      return UINT32_MAX;
    }
    first = first->next;
  }
  for (LuaNode *p = first; p; p = p->next) {
    if (count == 8) {
      return UINT32_MAX;
    }
    if (lua->math_guard && scaled_floor(args + count, p, index)) {
      floor_guard = 1;
    } else if (!range_argument(args + count, p, index, NULL, NULL)) {
      return UINT32_MAX;
    }
    count++;
  }
  uint32_t dynamic = floor_guard ? guard_math_entry(e, "floor") : UINT32_MAX;
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, root->kind == LUA_GLOBAL ? environment(e) : expression(e, root));
  for (unsigned i = 0; i < 2; i++) {
    LuaNode *key = path[i];
    push(e, &call, key ? string(e, key->text, key->length) : nil(e));
  }
  push(e, &call, expression(e, target->b));
  push(e, &call,
       receiver->kind == LUA_STRING ? range_bytes(e, receiver)
                                    : expression(e, receiver));
  push(e, &call, start);
  push(e, &call, limit);
  if (array) {
    push(e, &call, number(e, ZX_SERIES_INVALID));
    push(e, &call, expression(e, array));
    push(e, &call, expression(e, delta));
    push(e, &call, nil(e));
  }
  emit_series(e, &call, args, count);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  if (floor_guard) {
    patch(e, dynamic, 1, here(e));
  }
  return done;
}

/* Match a sequence of result comparisons in their original order. A
 * mismatch can run arbitrary Lua, so only the all-equal case is elided. */
static int row_checks(LuaNode *n, LuaVar *index, LuaVar *packet, LuaVar *outputs,
                      LuaVar **next, RangeArg *args, unsigned *count, unsigned depth) {
  if (depth > ZX_ROW_FIELDS || !*next) {
    return 0;
  }
  n = range_value(n);
  if (n->kind == LUA_OR) {
    return row_checks(n->a, index, packet, outputs, next, args, count, depth + 1) &&
           row_checks(n->b, index, packet, outputs, next, args, count, depth + 1);
  }
  if (n->kind != LUA_BINARY || n->op != LUA_COMPARE_BASE + ZX_LUA_NE ||
      !range_local(range_value(n->a), *next) || *count == ZX_ROW_FIELDS) {
    return 0;
  }
  RangeArg *arg = args + *count;
  if (!packet && n->b->kind == LUA_STRING) {
    arg->op = ZX_SERIES_INVALID;
    arg->operand = n->b;
  } else if (!range_argument(arg, n->b, index, NULL, NULL) ||
             range_local(arg->offset, packet) || range_local(arg->operand, packet)) {
    return 0;
  }
  for (LuaVar *v = outputs; v; v = v->next) {
    if (v->captured || range_local(arg->offset, v) || range_local(arg->operand, v)) {
      return 0;
    }
  }
  *next = (*next)->next;
  (*count)++;
  return 1;
}

static LuaNode *row_call(LuaNode *stmt, LuaVar *index) {
  if (!stmt || stmt->kind != LUA_LOCAL_STATEMENT || !stmt->list || stmt->list->next ||
      stmt->list->kind != LUA_CALL || stmt->list->a->kind != LUA_INDEX ||
      stmt->list->a->b->kind != LUA_STRING || !range_binding(stmt->list->a->a, index)) {
    return NULL;
  }
  return stmt->list;
}

/* Only native providers that explicitly register a pure row codec may
 * exchange the first call's temporary with the second. Both calls must
 * resolve through the same lexical table and use literal format strings. */
static uint32_t checked_rows(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaVar *index = loop->vars;
  LuaNode *first = loop->d->a;
  LuaNode *write = row_call(first, index);
  if (!write || first->vars->next || first->vars->captured || index->captured ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1)) ||
      e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return UINT32_MAX;
  }
  LuaNode *second = first->next, *read = row_call(second, index);
  if (!read || write->a->a->var != read->a->a->var || !second->next ||
      second->next->kind != LUA_IF || second->next->next || second->next->c) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].check_rows;
  }
  LuaNode *mode = write->list, *format = read->list;
  if (!provider || !mode || mode->kind != LUA_STRING || !mode->next ||
      mode->next->kind != LUA_STRING || !mode->next->next || !format ||
      format->kind != LUA_STRING || !range_local(format->next, first->vars) ||
      format->next->next) {
    return UINT32_MAX;
  }
  RangeArg args[8 + ZX_ROW_FIELDS] = {0};
  unsigned inputs = 0, expected = 0;
  for (LuaNode *p = mode->next->next; p; p = p->next) {
    if (inputs == 8 || !range_argument(args + inputs, p, index, NULL, NULL)) {
      return UINT32_MAX;
    }
    inputs++;
  }
  LuaVar *next = second->vars;
  if (!row_checks(second->next->a, index, first->vars, second->vars, &next,
                  args + inputs, &expected, 0) ||
      next) {
    return UINT32_MAX;
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, expression(e, write->a->a));
  push(e, &call, expression(e, write->a->b));
  push(e, &call, expression(e, read->a->b));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, range_bytes(e, mode));
  push(e, &call, range_bytes(e, mode->next));
  push(e, &call, range_bytes(e, format));
  push(e, &call, number(e, inputs));
  emit_series(e, &call, args, inputs + expected);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  return done;
}

static LuaNode *record_field(LuaNode *node, LuaVar *record) {
  LuaNode *n = range_value(node);
  return n->kind == LUA_INDEX && range_local(n->a, record) && n->b->kind == LUA_STRING
             ? n->b
             : NULL;
}

/* A record constructor with numeric columns, or a left-associated sum of
 * fields read from the same indexed row. Neither form can run user code
 * when the provider accepts all of its runtime guards. */
static uint32_t record_assignment(Emit *e, const char *provider, LuaNode *stmt,
                                  LuaVar *index, uint32_t start, uint32_t limit) {
  if (stmt->a->next || !stmt->list || stmt->list->next) {
    return UINT32_MAX;
  }
  LuaNode *dst = stmt->a, *value = range_value(stmt->list), *source = NULL;
  LuaNode *keys[8];
  RangeArg args[8] = {0};
  unsigned count = 0;
  int fill = dst->kind == LUA_INDEX;
  if (fill) {
    if (!range_binding(dst->a, index) || !range_local(dst->b, index) ||
        value->kind != LUA_TABLE || !is_record(value)) {
      return UINT32_MAX;
    }
    source = dst->a;
    for (LuaNode *field = value->list; field; field = field->next) {
      if (count == 8 || !range_argument(args + count, field->b, index, NULL, NULL)) {
        return UINT32_MAX;
      }
      keys[count++] = field->a;
    }
  } else {
    if (dst->kind != LUA_LOCAL || dst->var == index || dst->var->captured) {
      return UINT32_MAX;
    }
    while (value->kind == LUA_BINARY && value->op == ZX_LUA_ADD) {
      LuaNode *field = range_value(value->b);
      if (count == 8 || field->kind != LUA_INDEX || field->b->kind != LUA_STRING ||
          field->a->kind != LUA_INDEX || !range_local(field->a->b, index)) {
        return UINT32_MAX;
      }
      LuaNode *base = field->a->a;
      if (!range_binding(base, index) || base->var == dst->var ||
          (source && (source->kind != base->kind || source->var != base->var))) {
        return UINT32_MAX;
      }
      source = base;
      keys[count++] = field->b;
      value = range_value(value->a);
    }
    if (!count || !range_local(value, dst->var)) {
      return UINT32_MAX;
    }
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, fill ? string(e, "fill", 4) : string(e, "sum", 3));
  push(e, &call, expression(e, source));
  push(e, &call, start);
  push(e, &call, limit);
  if (fill) {
    Words shape = {0};
    push(e, &shape, entry(e, LUA_LIB_RECORD));
    for (unsigned i = 0; i < count; i++) {
      push(e, &shape, string(e, keys[i]->text, keys[i]->length));
      push(e, &shape, number(e, text_hash(keys[i]->text, keys[i]->length)));
      push(e, &shape, number(e, i + 1));
    }
    push(e, &call, temporary(e, ZX_OP_CALL, shape.data, shape.count));
    emit_series(e, &call, args, count);
  } else {
    push(e, &call, dst->var->slot);
    while (count) {
      push(e, &call, expression(e, keys[--count]));
    }
  }
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t valid = result;
  if (!fill) {
    uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), result);
    valid = compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_NUMBER));
  }
  uint32_t miss = EMIT(e, BRANCH, valid, 0);
  if (!fill) {
    move(e, dst->var->slot, result);
  }
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  return done;
}

/* A loop over a dense sequence can update several fields in order. Accept
 * an enclosing repetition only when it has no other statements and its
 * induction variable never participates in the inner loop. */
static uint32_t record_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaNode *inner = loop->d->a;
  if (!inner || inner->next || loop->vars->captured || e->runtime_chunk ||
      lua->families[LUA_FAMILY_DEBUG] ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1))) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].record_range;
  }
  if (!provider) {
    return UINT32_MAX;
  }
  if (inner->kind == LUA_ASSIGN) {
    return record_assignment(e, provider, inner, loop->vars, start, limit);
  }
  if (inner->kind != LUA_NUMERIC_FOR || inner->vars->captured ||
      (inner->c && (inner->c->kind != LUA_NUMBER || inner->c->number != 1)) ||
      inner->a->kind != LUA_NUMBER || inner->a->number != 1 ||
      inner->b->kind != LUA_UNARY || inner->b->op != ZX_LUA_LEN ||
      !range_binding(inner->b->a, loop->vars)) {
    return UINT32_MAX;
  }
  LuaNode *source = inner->b->a, *item = inner->d->a;
  if (!item || item->kind != LUA_LOCAL_STATEMENT || !item->next || item->vars->next ||
      item->vars->captured || !item->list || item->list->next ||
      item->list->kind != LUA_INDEX || item->list->a->kind != source->kind ||
      item->list->a->var != source->var || !range_local(item->list->b, inner->vars)) {
    return UINT32_MAX;
  }
  unsigned count = 0;
  LuaNode *keys[16];
  for (LuaNode *stmt = item->next; stmt; stmt = stmt->next) {
    if (count == 16 || stmt->kind != LUA_ASSIGN || stmt->a->next || !stmt->list ||
        stmt->list->next || stmt->list->kind != LUA_BINARY ||
        stmt->list->op != ZX_LUA_ADD) {
      return UINT32_MAX;
    }
    LuaNode *dst = record_field(stmt->a, item->vars);
    LuaNode *left = record_field(stmt->list->a, item->vars);
    LuaNode *right = record_field(stmt->list->b, item->vars);
    if (!dst || !left || !right || dst->length != left->length ||
        memcmp(dst->text, left->text, dst->length)) {
      return UINT32_MAX;
    }
    keys[count++] = dst;
    keys[count++] = right;
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, expression(e, source));
  push(e, &call, start);
  push(e, &call, limit);
  for (unsigned i = 0; i < count; i++) {
    push(e, &call, expression(e, keys[i]));
  }
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  return done;
}

/* A counted assignment can build an array from an arithmetic progression,
 * including an optional remainder or selection of two strings. A check
 * skips the original loop only if every comparison would succeed. */
static uint32_t array_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  LuaVar *index = loop->vars;
  if (!stmt || stmt->next || index->captured || e->runtime_chunk ||
      lua->families[LUA_FAMILY_DEBUG] ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1))) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].array_range;
  }
  if (!provider) {
    return UINT32_MAX;
  }
  LuaNode *item, *value, *test = NULL, *yes = NULL, *no = NULL;
  if (stmt->kind == LUA_ASSIGN && !stmt->a->next && stmt->list && !stmt->list->next) {
    item = stmt->a;
    value = range_value(stmt->list);
    if (value->kind == LUA_OR) {
      LuaNode *both = range_value(value->a);
      if (both->kind != LUA_AND) {
        return UINT32_MAX;
      }
      LuaNode *eq = range_value(both->a);
      yes = range_value(both->b);
      no = range_value(value->b);
      if (eq->kind != LUA_BINARY || eq->op != LUA_COMPARE_BASE + ZX_LUA_EQ ||
          eq->b->kind != LUA_NUMBER || yes->kind != LUA_STRING ||
          no->kind != LUA_STRING) {
        return UINT32_MAX;
      }
      test = eq->b;
      value = range_value(eq->a);
    }
  } else if (stmt->kind == LUA_IF && !stmt->c) {
    LuaNode *ne = range_value(stmt->a);
    if (ne->kind != LUA_BINARY || ne->op != LUA_COMPARE_BASE + ZX_LUA_NE) {
      return UINT32_MAX;
    }
    item = range_value(ne->a);
    value = range_value(ne->b);
  } else {
    return UINT32_MAX;
  }
  if (item->kind != LUA_INDEX || !range_binding(item->a, index) ||
      !range_local(item->b, index)) {
    return UINT32_MAX;
  }
  RangeArg series = {0};
  uint32_t modulus = 0;
  if (!range_argument(&series, value, index, NULL, NULL)) {
    series = (RangeArg){0};
    if (stmt->kind != LUA_ASSIGN || value->kind != LUA_BINARY ||
        value->op != ZX_LUA_MOD || !range_literal(value->b, &modulus) || !modulus ||
        !range_argument(&series, value->a, index, NULL, NULL) ||
        series.op != ZX_SERIES_MULTIPLY || series.modulus) {
      return UINT32_MAX;
    }
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, expression(e, item->a));
  push(e, &call, start);
  push(e, &call, limit);
  emit_series(e, &call, &series, 1);
  if (stmt->kind == LUA_ASSIGN) {
    push(e, &call, number(e, modulus));
    push(e, &call, test ? expression(e, test) : nil(e));
    push(e, &call, yes ? expression(e, yes) : nil(e));
    push(e, &call, no ? expression(e, no) : nil(e));
  }
  uint32_t valid = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, valid, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  return done;
}

/* A stateless iterator may expose a span of packed rows. Commit a prefix
 * of successful checks and resume the ordinary loop for any remainder.
 * This includes the terminal call, so even empty iterators run normally. */
static void count_rows(Emit *e, LuaNode *loop, uint32_t iterator) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  if (!stmt || e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].count_rows;
  }
  LuaNode *check = stmt->kind == LUA_IF && !stmt->c ? stmt : NULL;
  if (check) {
    stmt = stmt->next;
  }
  if (!provider || !stmt || stmt->next || stmt->kind != LUA_ASSIGN || stmt->a->next ||
      stmt->a->kind != LUA_LOCAL || stmt->a->var->captured || !stmt->list ||
      stmt->list->next) {
    return;
  }
  LuaVar *counter = stmt->a->var;
  LuaNode *sum = range_value(stmt->list);
  if (sum->kind != LUA_BINARY || sum->op != ZX_LUA_ADD ||
      !range_local(sum->a, counter) || sum->b->kind != LUA_NUMBER ||
      sum->b->number != 1) {
    return;
  }
  for (LuaVar *v = loop->vars; v; v = v->next) {
    if (v == counter || v->captured) {
      return;
    }
  }
  LuaVar *next = loop->vars;
  RangeArg args[ZX_ROW_FIELDS] = {0};
  unsigned count = 0;
  if (check &&
      !row_checks(check->a, counter, NULL, loop->vars, &next, args, &count, 0)) {
    return;
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, iterator);
  push(e, &call, counter->slot);
  emit_series(e, &call, args, count);
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), result);
  uint32_t miss =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_NUMBER)), 0);
  move(e, counter->slot, result);
  patch(e, miss, 1, here(e));
}
