#ifndef ZIRAN_C99_INLINE_H
#define ZIRAN_C99_INLINE_H

/* Included by lower.c. Small static functions that call nothing else are lowered
 * into their callers. Their records become registers there, and no call is left to
 * check for a jump. */

enum {
  INLINE_NEVER = -1,
  INLINE_PENDING = -2,
  /* The most nodes of a body, counting those of the functions in it. */
  INLINE_NODES = 40,
  INLINE_RECORDS = 160, /* with a record as the result or a parameter */
  INLINE_REFUSED = 1000,
  INLINE_CALLER = 12000 /* instructions after which a function takes no more */
};

/* A function that is being lowered into another one. */
struct CInline {
  CInline *outer;
  CFn *fn;
  uint32_t result, sret;
  CWords exits;
};

typedef struct {
  C99 *c;
  int nodes;
  /* For the jumps of a unit: the function that runs the visited code, and the ones
     found to jump. */
  CJumpFlow *flow, *jumping;
} CBody;

static void flow_jumps(CBody *b, CJumpFlow *flow) {
  if (!flow->may_jump) {
    flow->may_jump = 1;
    flow->next = b->jumping;
    b->jumping = flow;
  }
}

/* Only a call through a pointer, longjmp and what can run a callback leave a jump
 * pending. A function that is only named counts as called. */
static void visit_name(CBody *b, CVar *var) {
  if (!b->flow || b->flow->may_jump || var->type->kind != C_FUNCTION) {
    return;
  }
  CFn *fn = named_function(b->c, var);
  if (fn && fn->defined && fn->jump_flow) {
    CCaller *edge = source_alloc(&b->c->frontend->arena, sizeof *edge);
    *edge = (CCaller){b->flow, fn->jump_flow->callers};
    fn->jump_flow->callers = edge;
    return;
  }
  int special = builtin_special(var->name);
  if (fn || ((special < SPECIAL_FABS || special > SPECIAL_FREE) &&
             (special != SPECIAL_NONE || math_builtin(var->name) < 0))) {
    flow_jumps(b, b->flow);
  }
}

static int inline_cost(C99 *c, CFn *fn);

static int has_return(const CStmt *s) {
  for (; s; s = s->next) {
    if (s->kind == CS_RETURN ||
        (s->kind != CS_DECL && (has_return(s->list) || has_return(s->body) ||
                                (s->kind != CS_FOR && has_return(s->else_body))))) {
      return 1;
    }
  }
  return 0;
}

/* Whether FN ends in a jump or leaves the program, whatever its arguments are. */
static int never_returns(C99 *c, const CFn *fn, int depth) {
  const CStmt *last = fn->body && fn->body->kind == CS_BLOCK ? fn->body->list : NULL;
  while (last && last->next) {
    last = last->next;
  }
  const CExpr *x = last && last->kind == CS_EXPR ? last->expr : NULL;
  if (!x || x->kind != CX_CALL || x->a->kind != CX_NAME || has_return(fn->body->list)) {
    return 0;
  }
  CVar *var = (CVar *)x->a->cast;
  if (!strcmp(var->name, "__zxv_c_longjmp") ||
      !strcmp(var->name, "__zxv_c_terminate")) {
    return 1;
  }
  const CFn *next = named_function(c, var);
  return next && next != fn && depth && never_returns(c, next, depth - 1);
}

/* The body of a function that calls others gains little from losing its own call. */
static int call_cost(CBody *b, const CExpr *callee) {
  CVar *var = callee->kind == CX_NAME ? (CVar *)callee->cast : NULL;
  if (!var || var->type->kind != C_FUNCTION) {
    return INLINE_REFUSED;
  }
  CFn *fn = named_function(b->c, var);
  if (!fn || !fn->defined) {
    int special = builtin_special(var->name);
    return (special >= SPECIAL_FABS && special <= SPECIAL_FREE) ||
                   (special == SPECIAL_NONE && math_builtin(var->name) >= 0)
               ? 4
               : INLINE_REFUSED;
  }
  if (never_returns(b->c, fn, 4)) {
    return 2;
  }
  int cost = inline_cost(b->c, fn);
  return cost > 0 ? cost : INLINE_REFUSED;
}

static void visit_expr(CBody *b, CExpr *x) {
  if (!x) {
    return;
  }
  switch (x->kind) {
  case CX_INT:
  case CX_FLOAT:
  case CX_SIZEOF_TYPE:
  case CX_ALIGNOF_TYPE:
    return;
  case CX_STRING:
    b->nodes++;
    return;
  case CX_NAME:
    b->nodes++;
    visit_name(b, (CVar *)x->cast);
    return;
  case CX_COMPOUND:
    visit_expr(b, x->b);
    return;
  case CX_DESIGNATED:
    visit_expr(b, x->c);
    return;
  case CX_INITIALIZER:
    for (CExpr *item = x->args; item; item = item->next) {
      visit_expr(b, item);
    }
    return;
  case CX_MEMBER:
    visit_expr(b, x->a);
    return;
  case CX_CAST:
    break;
  case CX_CALL:
    b->nodes += b->flow ? 0 : call_cost(b, x->a);
    if (b->flow &&
        (x->a->kind != CX_NAME || ((CVar *)x->a->cast)->type->kind != C_FUNCTION)) {
      flow_jumps(b, b->flow);
    }
    break;
  case CX_BINARY:
    /* A division can trap. Its error names the function that divides. */
    if ((x->op == '/' || x->op == '%') && c99_is_integer(x->type) &&
        (x->b->kind != CX_INT || !x->b->integer)) {
      b->nodes += INLINE_REFUSED;
    }
    b->nodes++;
    break;
  case CX_VA_ARG:
  case CX_FRAME_ADDRESS:
    b->nodes += INLINE_REFUSED;
    break;
  default:
    b->nodes++;
  }
  visit_expr(b, x->a);
  visit_expr(b, x->b);
  visit_expr(b, x->c);
  for (CExpr *arg = x->args; arg; arg = arg->next) {
    visit_expr(b, arg);
  }
}

static void visit_stmt(CBody *b, CStmt *s) {
  if (!s) {
    return;
  }
  switch (s->kind) {
  case CS_DECL:
    for (CStmt *n = s->list; n; n = n->next) {
      CVar *var = (CVar *)n->expr;
      if (var) {
        /* A snapshot of a method's receiver belongs to one activation. */
        b->nodes += var->bound_context ? INLINE_REFUSED : 0;
        visit_expr(b, var->init);
      }
    }
    return;
  case CS_FOR:
    b->nodes += INLINE_NODES;
    visit_stmt(b, s->list);
    if (s->else_body) {
      visit_expr(b, s->else_body->expr);
    }
    visit_expr(b, s->expr);
    visit_stmt(b, s->body);
    return;
  case CS_WHILE:
  case CS_DO:
  case CS_SWITCH:
    b->nodes += INLINE_NODES;
    break;
  case CS_GOTO:
  case CS_LABEL:
    b->nodes += INLINE_REFUSED;
    break;
  case CS_BLOCK:
    for (CStmt *n = s->list; n; n = n->next) {
      visit_stmt(b, n);
    }
    return;
  default:
    break;
  }
  visit_expr(b, s->expr);
  visit_stmt(b, s->body);
  visit_stmt(b, s->else_body);
}

/* Find the functions of a unit that can return with a jump pending. Calls out of the
 * unit count as such. A whole program has been searched already. */
static void unit_jumps(C99 *c) {
  CBody b = {.c = c};
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->jump_flow) {
      return;
    }
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->defined && fn->body) {
      fn->jump_flow = source_alloc(&c->frontend->arena, sizeof *fn->jump_flow);
      *fn->jump_flow = (CJumpFlow){0};
    }
  }
  for (CFn *fn = c->functions; fn; fn = fn->next) {
    if (fn->jump_flow) {
      b.flow = fn->jump_flow;
      visit_stmt(&b, fn->body);
    }
  }
  while (b.jumping) {
    CJumpFlow *flow = b.jumping;
    b.jumping = flow->next;
    for (CCaller *edge = flow->callers; edge; edge = edge->next) {
      flow_jumps(&b, edge->flow);
    }
  }
}

static int inline_cost(C99 *c, CFn *fn) {
  if (!fn->inline_cost) {
    int records = fn->type->base->kind == C_RECORD;
    size_t count = 0;
    for (CVar *p = fn->params; p; p = p->next) {
      records |= p->type->kind == C_RECORD;
      count += !(p->type->qualifiers & C_QUAL_VOLATILE);
    }
    CBody b = {.c = c};
    fn->inline_cost = INLINE_PENDING;
    if (fn->is_static && fn->body && fn->body->kind == CS_BLOCK && fn->body->list &&
        !fn->type->variadic && !fn->saves_context && !fn->reads_arguments &&
        count == fn->type->param_count) {
      visit_stmt(&b, fn->body);
    } else {
      b.nodes = INLINE_REFUSED;
    }
    int most = records ? INLINE_RECORDS : INLINE_NODES;
    fn->inline_cost = b.nodes < most ? b.nodes + 1 : INLINE_NEVER;
  }
  return fn->inline_cost;
}

/* Whether this call can take the body of FN instead. A function that saves a jump keeps
 * its objects at fixed places, and a hook may replace the frame. */
static int inlines(Emit *e, CFn *fn) {
  if (!fn || !e->fn->body || !e->frame_reg || here(e) > INLINE_CALLER ||
      e->m->alt_unit || e->m->page_unit || e->m->view_unit) {
    return 0;
  }
  CFn *outer = e->fn;
  for (CInline *in = e->inlined; in; in = in->outer) {
    outer = in->fn;
  }
  /* A body that takes others has no cycle, so FN is not among them. */
  return outer != fn && !outer->saves_context && inline_cost(e->m->c, fn) > 0;
}

/* Lower the body of FN here. Its arguments are the values of WORDS, of its parameter
 * types, and records are written to SRET. */
static uint32_t inline_call(Emit *e, CFn *fn, const uint32_t *words, uint32_t sret) {
  CInline in = {.outer = e->inlined, .fn = e->fn, .sret = sret};
  uint32_t reserved = e->reserved, line = e->code.line;
  CLoopCtx *loops = e->loops, *cases = e->switch_ctx;
  if (!sret) {
    in.result = fresh(e);
  }
  for (CVar *p = fn->params; p; p = p->next) {
    uint32_t v = *words++;
    p->reg = fresh(e);
    if (p->type->kind != C_RECORD && variable_memory(p)) {
      move(e, p->reg, linear_frame(e, p->type));
      linear_store(e, p->reg, v, p->type);
    } else {
      move(e, p->reg, v);
    }
  }
  e->inlined = &in;
  e->fn = fn;
  e->loops = e->switch_ctx = NULL;
  e->forward_at = 0;
  e->reserved = e->registers;
  uint32_t watermark = e->registers;
  CStmt *last = fn->body->list;
  while (last->next) {
    last = last->next;
  }
  statement(e, fn->body);
  if (last->kind != CS_RETURN) {
    linear_return(e, NULL);
  }
  for (size_t i = 0; i < in.exits.count; i++) {
    patch(e, in.exits.data[i], 0, here(e));
  }
  words_free(&in.exits);
  clear_above(e, watermark);
  e->inlined = in.outer;
  e->fn = in.fn;
  e->loops = loops;
  e->switch_ctx = cases;
  e->reserved = reserved;
  e->forward_at = e->scalar_call = e->number_call = 0;
  e->code.line = line;
  return sret ? sret : in.result;
}

#endif
