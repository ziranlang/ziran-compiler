/* Inspect only explicit property assignments. Dynamic keys or a replacement
 * of the export object prevent us from enumerating the complete set. */
static int exports_object(Node *n) {
  return n && n->kind == N_NAME && !n->symbol && !strcmp(n->text, "exports");
}

static int missing_export_property(SourceModule *m, const char *name) {
  int assigned = 0;
  for (Node *n = m->tree->items; n; n = n->next) {
    Node *expr = n->kind == N_EXPR ? n->a : NULL;
    if (!expr || expr->kind != N_BINARY || strcmp(expr->text, "=")) {
      continue;
    }
    Node *left = expr->a;
    if (commonjs_receiver(left) || exports_object(left)) {
      return 0;
    }
    if ((left->kind != N_GET && left->kind != N_INDEX) ||
        (!exports_object(left->a) && !commonjs_receiver(left->a))) {
      continue;
    }
    if (left->kind == N_INDEX && left->b->kind != N_STRING) {
      return 0;
    }
    const char *key = left->kind == N_GET ? left->text : left->b->text;
    if (!strcmp(key, name)) {
      return 0;
    }
    assigned = 1;
  }
  return assigned;
}

/* A declaration-only visit binds the locals behind an ES export list.
 * Follow the public spelling back to the original object initializer. */
static Node *export_object_literal(SourceModule *dep, const char *name) {
  Symbol *value = query_export(dep, name);
  for (Node *n = dep->tree->items; !value && n; n = n->next) {
    if (n->kind != N_EXPORT || n->text || (n->flags & (F_DEFAULT | F_TYPE_ONLY))) {
      continue;
    }
    for (Node *e = n->items; e; e = e->next) {
      if (!strcmp(e->a->text, name)) {
        value = frontend_find(dep->scope->queries, e->text, 0);
        break;
      }
    }
  }
  Node *decl = value ? frontend_resolve(value)->declaration : NULL;
  Node *init = decl && decl->kind == N_BIND && (decl->flags & F_CONST) ? decl->b : NULL;
  return init && init->kind == N_OBJECT ? init : NULL;
}

/* Separate writes can extend or alias an initially empty export object. */
static int extended_exports(SourceModule *dep) {
  for (Node *n = dep->tree->items; n; n = n->next) {
    Node *expr = n->kind == N_EXPR ? n->a : NULL;
    if (!expr || expr->kind != N_BINARY || strcmp(expr->text, "=")) {
      continue;
    }
    Node *left = expr->a;
    if (exports_object(left) ||
        ((left->kind == N_GET || left->kind == N_INDEX) &&
         (exports_object(left->a) || commonjs_receiver(left->a)))) {
      return 1;
    }
  }
  return 0;
}

static void check_export_object(Node *object, Node *access, const char *name) {
  if (!object) {
    return;
  }
  for (Node *p = object->items; p; p = p->next) {
    if (!p->text || p->kind != N_PROPERTY || p->b || (p->flags & F_SPREAD) ||
        !strcmp(p->text, access->text)) {
      return;
    }
  }
  source_diagnostic(access->source, access->name_start,
                    "TS2339: Property '%s' does not exist on the exported object '%s'.",
                    access->text, name);
}
