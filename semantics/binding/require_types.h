static int literal_require(Node *call) {
  return call && call->kind == N_CALL && call->a->kind == N_NAME && !call->a->symbol &&
         !strcmp(call->a->text, "require") && call->items && !call->items->next &&
         call->items->kind == N_STRING;
}

/* A JavaScript variable initialized by require can qualify JSDoc types.
 * Resolve only referenced module bindings, using the same exported type
 * space as a namespace import. No runtime module edge is needed. */
static void import_require_types(Frontend *f, SourceModule *m) {
  for (Node *ref = m->tree->source->jsdoc_references; ref; ref = ref->next) {
    const char *dot = ref->kind == N_TYPE_NAME ? strchr(ref->text, '.') : NULL;
    if (!dot) {
      continue;
    }
    const char *name = source_text(&f->arena, ref->text, dot - ref->text);
    Symbol *s = frontend_find(m->scope, name, 0);
    Node *binding = s && s->scope == m->scope ? s->declaration : NULL;
    if (!binding || binding->kind != N_BIND || binding->a->kind != N_NAME ||
        frontend_find(m->scope, name, SYMBOL_NAMESPACE)) {
      continue;
    }
    Node *call = binding->b;
    if (!literal_require(call)) {
      continue;
    }
    SourceModule *dep = commonjs_dependency(f, m, call, call->items->text);
    if (dep) {
      import_module_types(f, m, binding, dep);
    }
  }
}
