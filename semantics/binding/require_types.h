static int literal_require(Node *call) {
  return call && call->kind == N_CALL && call->a->kind == N_NAME && !call->a->symbol &&
         !strcmp(call->a->text, "require") && call->items && !call->items->next &&
         call->items->kind == N_STRING;
}

/* Only direct class exports contribute an instance type to a destructured
 * require. A later assignment can replace the class with an ordinary value. */
static Node *required_class(SourceModule *dep, const char *key) {
  Node *value = NULL;
  for (Node *n = dep->tree->items; n; n = n->next) {
    Node *expr = n->kind == N_EXPR ? n->a : NULL;
    if (!expr || expr->kind != N_BINARY || strcmp(expr->text, "=")) {
      continue;
    }
    Node *left = expr->a;
    if (commonjs_receiver(left) || exports_object(left)) {
      return NULL;
    }
    if ((left->kind == N_GET || left->kind == N_INDEX) &&
        (exports_object(left->a) || commonjs_receiver(left->a))) {
      if (left->kind == N_INDEX && left->b->kind != N_STRING) {
        return NULL;
      }
      if (!strcmp(left->kind == N_GET ? left->text : left->b->text, key)) {
        value = expr->b;
      }
    }
  }
  return value && value->kind == N_NAME ? commonjs_class(dep, value)
                                        : parse_class_factory(value);
}

/* A JavaScript variable initialized by require can qualify JSDoc types.
 * Resolve only referenced module bindings, using the same exported type
 * space as a namespace import. No runtime module edge is needed. */
static void import_require_types(Frontend *f, SourceModule *m) {
  for (Node *ref = m->tree->source->jsdoc_references; ref; ref = ref->next) {
    const char *dot = ref->kind == N_TYPE_NAME ? strchr(ref->text, '.') : NULL;
    if (ref->kind != N_TYPE_NAME) {
      continue;
    }
    const char *name =
        dot ? source_text(&f->arena, ref->text, dot - ref->text) : ref->text;
    Symbol *s = frontend_find(m->scope, name, 0);
    Node *binding = s && s->scope == m->scope ? s->declaration : NULL;
    if (!binding || binding->kind != N_BIND ||
        binding->a->kind != (dot ? N_NAME : N_OBJECT) ||
        frontend_find(m->scope, name, dot ? SYMBOL_NAMESPACE : 1)) {
      continue;
    }
    Node *call = binding->b;
    if (!literal_require(call)) {
      continue;
    }
    SourceModule *dep = commonjs_dependency(f, m, call, call->items->text);
    if (!dep) {
      continue;
    }
    if (dot) {
      import_module_types(f, m, binding, dep);
      continue;
    }
    for (Node *p = binding->a->items; p; p = p->next) {
      if (!p->text || !p->a || p->a->symbol != s || (p->flags & F_SPREAD)) {
        continue;
      }
      Node *factory = required_class(dep, p->text);
      if (factory && factory->annotation) {
        Node *type = class_node(p, N_TYPE, name);
        type->scope = dep->scope->queries;
        type->annotation = factory->annotation;
        type->type_parameters = factory->type_parameters;
        type->flags = F_TEMPLATE;
        type->symbol = frontend_declare(f, m->scope, name, type, 1);
      }
      break;
    }
  }
}
