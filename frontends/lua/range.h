/* A host can opt into counted calls on its own native objects. The provider
 * must reject unrecognized methods and inputs without observable effects.
 * The original ZX loop remains authoritative for dynamic Lua operations. */
#include "../../../zx/series.h"

typedef struct {
  unsigned op;
  LuaNode *offset, *operand;
  double modulus;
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

/* Admit only one integer induction variable, an optional nonnegative offset
 * and remainder, and one final arithmetic operation. The provider checks the
 * dynamic types, finite values and exact integer span before it runs. */
static int range_argument(RangeArg *arg, LuaNode *node, LuaVar *index,
                          LuaVar *temporary, LuaNode *binding) {
  LuaNode *n = range_value(node);
  if (range_local(n, temporary)) {
    n = range_value(binding);
  }
  if (range_constant(n, index, temporary)) {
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
  if (!method || method->kind != LUA_METHOD || method->a->kind != LUA_LOCAL ||
      method->a->var->captured || method->a->var == index || method->a->var == temp ||
      method->a->var == acc || !method->list) {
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
  int used = !temp;
  for (LuaNode *p = method->list; p; p = p->next) {
    if (count == 8 || !range_argument(&args[count], p, index, temp, binding) ||
        range_local(args[count].offset, acc) || range_local(args[count].operand, acc)) {
      return UINT32_MAX;
    }
    used |= range_local(p, temp);
    count++;
  }
  if (!used) {
    return UINT32_MAX;
  }
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, method->a->var->slot);
  push(e, &call, string(e, method->text, method->length));
  push(e, &call, read ? string(e, read->text, read->length) : nil(e));
  push(e, &call, number(e, prefix));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, acc ? acc->slot : number(e, 0));
  push(e, &call, number(e, width));
  for (unsigned i = 0; i < count; i++) {
    push(e, &call, number(e, args[i].op));
    push(e, &call, range_scalar(e, args[i].offset));
    push(e, &call, number(e, args[i].modulus));
    push(e, &call, range_scalar(e, args[i].operand));
  }
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t tag = TEMP(e, CALL, TEMP(e, BUILTIN, ZX_BUILTIN_VALUE_TYPE), result);
  uint32_t miss =
      EMIT(e, BRANCH, compare_numbers(e, ZX_LUA_EQ, tag, number(e, ZX_NUMBER)), 0);
  if (acc) {
    move(e, acc->slot, result);
  }
  uint32_t done = jump(e);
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

/* Skip a read-only loop only after the provider proves every comparison
 * succeeded. If any comparison fails, execute the original branch at its
 * original iteration. The Lua module checks math.abs without invoking any
 * user lookup, so replacement functions and __index retain their effects. */
static uint32_t checked_range(Emit *e, LuaNode *loop, uint32_t start, uint32_t limit) {
  LuaModule *lua = e->module->lua;
  LuaNode *stmt = loop->d->a;
  if (!stmt || stmt->next || stmt->kind != LUA_IF || stmt->c || loop->vars->captured ||
      (loop->c && (loop->c->kind != LUA_NUMBER || loop->c->number != 1)) ||
      !lua->math_guard || e->runtime_chunk || lua->families[LUA_FAMILY_DEBUG]) {
    return UINT32_MAX;
  }
  const char *provider = NULL;
  for (size_t i = 0; i < lua->global_count && !provider; i++) {
    provider = lua->globals[i].check_range;
  }
  LuaNode *test = range_value(stmt->a);
  if (!provider || test->kind != LUA_BINARY ||
      test->op != LUA_COMPARE_BASE + ZX_LUA_GT ||
      !range_constant(test->b, loop->vars, NULL)) {
    return UINT32_MAX;
  }
  LuaNode *abs = range_value(test->a);
  if (abs->kind != LUA_CALL || abs->a->kind != LUA_INDEX ||
      abs->a->a->kind != LUA_GLOBAL || strcmp(abs->a->a->text, "math") ||
      abs->a->b->kind != LUA_STRING || abs->a->b->length != 3 ||
      memcmp(abs->a->b->text, "abs", 3) || !abs->list || abs->list->next) {
    return UINT32_MAX;
  }
  LuaNode *delta = range_value(abs->list);
  if (delta->kind != LUA_BINARY || delta->op != ZX_LUA_SUB) {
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
  uint32_t guard = TEMP(e, GLOBAL_GET, (uint32_t)lua->library->index,
                        (uint32_t)lua->math_guard->slot);
  uint32_t valid = TEMP(e, CALL, guard, environment(e), string(e, "abs", 3));
  uint32_t dynamic = EMIT(e, BRANCH, valid, 0);
  Words call = {0};
  push(e, &call, TEMP(e, NATIVE, name_index(e, provider)));
  push(e, &call, read->a->var->slot);
  push(e, &call, string(e, read->text, read->length));
  push(e, &call, start);
  push(e, &call, limit);
  push(e, &call, range_scalar(e, test->b));
  for (unsigned i = 0; i < count; i++) {
    push(e, &call, number(e, args[i].op));
    push(e, &call, range_scalar(e, args[i].offset));
    push(e, &call, number(e, args[i].modulus));
    push(e, &call, range_scalar(e, args[i].operand));
  }
  uint32_t result = temporary(e, ZX_OP_CALL, call.data, call.count);
  uint32_t miss = EMIT(e, BRANCH, result, 0);
  uint32_t done = jump(e);
  patch(e, miss, 1, here(e));
  patch(e, dynamic, 1, here(e));
  return done;
}
