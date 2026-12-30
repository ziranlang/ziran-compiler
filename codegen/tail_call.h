/* Tail calls of a strict function to itself: they run in the same frame, as the
 * language requires. Every variable of a function has its own cell that the entry
 * makes, so the closures of the earlier call keep theirs. */

/* Whether a call can give FN's parameters by position alone. */
static int keeps_parameters(Function *f, Type *type, Symbol *arguments) {
  const Node *node = f->function;
  return !type->receiver && !type->rest && !type->takes_arguments && !arguments &&
         !(node->flags & (F_ASYNC | F_GENERATOR | F_CLASS)) &&
         function_mode(f) != F_DYNAMIC_FUNCTION &&
         javascript_namespace_source(f->module->path);
}

/* The function that S always is, or NULL. */
static const Node *constant_function(Symbol *s) {
  const Node *decl = s ? s->declaration : NULL;
  if (!decl || s->written) {
    return NULL;
  }
  if (decl->kind == N_BIND && (decl->flags & F_CONST)) {
    decl = decl->b;
  }
  return decl && decl->kind == N_FUNCTION ? decl : NULL;
}

static int calls_itself(Function *f, Node *n) {
  if (n->kind != N_CALL || (n->flags & (F_CONSTRUCT | F_OPTIONAL)) ||
      n->a->kind != N_NAME || !n->a->symbol ||
      constant_function(frontend_resolve(n->a->symbol)) != f->function) {
    return 0;
  }
  uint32_t i = 0;
  const ZxFunction *fn = output(f);
  for (Node *a = n->items; a; a = a->next, i++) {
    if ((a->flags & F_SPREAD) ||
        (i < fn->arity && fn->parameters[i] != TYPE_UNKNOWN &&
         fn->parameters[i] !=
             (uint8_t)frontend_kind(frontend_infer(f->frontend, a->scope, a)))) {
      return 0;
    }
  }
  return 1;
}

static int short_circuit(const Node *n) {
  return n->kind == N_BINARY &&
         (!strcmp(n->text, "&&") || !strcmp(n->text, "||") || !strcmp(n->text, "??"));
}

/* Whether the value of N can come from such a call. */
static int has_tail_call(Function *f, Node *n) {
  if (!n) {
    return 0;
  }
  if (n->kind == N_CONDITIONAL) {
    return has_tail_call(f, n->b) || has_tail_call(f, n->c);
  }
  if (short_circuit(n) || (n->kind == N_BINARY && !strcmp(n->text, ","))) {
    return has_tail_call(f, n->b);
  }
  return calls_itself(f, n);
}

/* Returns the value of N. */
static void tail_value(Function *f, Node *n) {
  if (!has_tail_call(f, n)) {
    uint32_t value = expression(f, n);
    EMIT(f, RETURN, value);
    return;
  }
  if (n->kind == N_CONDITIONAL) {
    uint32_t test = expression(f, n->a), skip = EMIT(f, BRANCH, test, 0);
    tail_value(f, n->b);
    output(f)->code[skip].args[1] = output(f)->length;
    tail_value(f, n->c);
    return;
  }
  if (n->kind == N_BINARY) {
    uint32_t first = expression(f, n->a);
    if (short_circuit(n)) {
      uint32_t test = !strcmp(n->text, "||") ? first
                      : !strcmp(n->text, "&&")
                          ? TEMP(f, UNARY, 0, first)
                          : TEMP(f, UNARY, 0, is_nothing(f, first));
      uint32_t skip = EMIT(f, BRANCH, test, 0);
      EMIT(f, RETURN, first);
      output(f)->code[skip].args[1] = output(f)->length;
    }
    tail_value(f, n->b);
    return;
  }
  uint32_t arity = output(f)->arity, count = 0;
  Words values = {0};
  for (Node *a = n->items; a; a = a->next, count++) {
    uint32_t value = expression(f, a);
    if (count < arity) {
      push(&values, value);
    }
  }
  for (uint32_t i = 0; i < arity; i++) {
    EMIT(f, LOCAL_NEW, i, i < values.count ? values.data[i] : undefined(f));
  }
  free(values.data);
  EMIT(f, JUMP, f->entry - 1);
}
