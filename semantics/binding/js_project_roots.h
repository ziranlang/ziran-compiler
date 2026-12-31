/* In a checked project, script declarations share the global scope even
 * without an import. Module declarations remain private to their file. */
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
static SourceModule *load_sources(Frontend *f, const char *path, Scope *builtins,
                                  int runtime, const char *inline_source,
                                  const char **files, size_t count, const char *c_input,
                                  Node *declarations);

static int js_project_module(Node *tree) {
  for (Node *n = tree->items; n; n = n->next) {
    /* Synthetic JSDoc @imports do not turn a script into a module. */
    if (n->kind == N_IMPORT && (n->flags & F_TYPE_ONLY) &&
        frontend_script_kind(tree->source->path) == SCRIPT_JS) {
      continue;
    }
    if (n->kind == N_IMPORT || n->kind == N_EXPORT || (n->flags & F_EXPORT)) {
      return 1;
    }
    Node *part = n->kind == N_VARIABLES ? n->items : n->kind == N_EXPR ? n : NULL;
    for (; part; part = part == n ? NULL : part->next) {
      Node *expr = part == n ? n->a : part->b;
      while (expr && expr->kind == N_BINARY && !strcmp(expr->text, "=")) {
        for (Node *lhs = expr->a; lhs && lhs->kind == N_GET; lhs = lhs->a) {
          if (commonjs_receiver(lhs) ||
              (lhs->a->kind == N_NAME && !strcmp(lhs->a->text, "exports"))) {
            return 1;
          }
        }
        expr = expr->b;
      }
      while (expr && expr->kind == N_GET) {
        expr = expr->a;
      }
      if (expr && expr->kind == N_CALL && expr->a->kind == N_NAME &&
          !strcmp(expr->a->text, "require")) {
        return 1;
      }
    }
  }
  return 0;
}

/* A qualified typedef belongs to the object exported under that name.
 * Follow local aliases on both sides of an ES or CommonJS binding. */
static const char *jsdoc_export_name(Node *tree, const char *name) {
  for (Node *n = tree->items; n; n = n->next) {
    if (n->kind == N_EXPORT && !n->text && !(n->flags & F_DEFAULT)) {
      for (Node *e = n->items; e; e = e->next) {
        if (e->a && e->a->text && !strcmp(e->a->text, name)) {
          return e->text;
        }
      }
    }
    if (n->kind == N_VARIABLES && (n->flags & F_EXPORT)) {
      for (Node *b = n->items; b; b = b->next) {
        if (b->a && b->a->kind == N_NAME && !strcmp(b->a->text, name)) {
          return name;
        }
      }
    }
    Node *expr = n->kind == N_EXPR ? n->a : NULL;
    if (!expr || expr->kind != N_BINARY || strcmp(expr->text, "=") ||
        expr->b->kind != N_NAME) {
      continue;
    }
    Node *left = expr->a;
    if (left->kind == N_GET && !strcmp(left->text, name) &&
        (commonjs_receiver(left->a) ||
         (left->a->kind == N_NAME && !strcmp(left->a->text, "exports")))) {
      return expr->b->text;
    }
  }
  return NULL;
}

static void jsdoc_root_types(Frontend *f, Scope *scope, Node *tree, Node *binding) {
  const char *prefix = NULL;
  if (binding) {
    if (!binding->text || !binding->a || binding->a->kind != N_NAME) {
      return;
    }
    prefix = jsdoc_export_name(tree, binding->text);
    if (!prefix) {
      return;
    }
  }
  for (Node *doc = tree->source->jsdoc_types; doc; doc = doc->next) {
    const char *name = doc->text;
    if (prefix) {
      size_t len = strlen(prefix);
      if (strncmp(name, prefix, len) || name[len] != '.') {
        continue;
      }
      size_t size = strlen(binding->a->text) + strlen(name + len) + 1;
      char *qualified = source_alloc(&f->arena, size);
      snprintf(qualified, size, "%s%s", binding->a->text, name + len);
      name = qualified;
    }
    const char *dot = strchr(name, '.');
    if (dot) {
      const char *root = source_text(&f->arena, name, dot - name);
      Symbol *space = frontend_find(scope, root, SYMBOL_NAMESPACE);
      if (!space || space->scope != scope) {
        frontend_declare(f, scope, root, doc, SYMBOL_NAMESPACE);
      }
    }
    Node *alias = class_node(doc, N_TYPE, name);
    alias->scope = scope;
    alias->annotation = doc->annotation;
    alias->type_parameters = doc->type_parameters;
    alias->symbol = frontend_declare(f, scope, name, alias, 1);
  }
}

static void jsdoc_imported_types(Frontend *f, SourceModule *m, Node *tree) {
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind == N_IMPORT && n->a && n->a->text &&
        !strcmp(n->a->text, tree->source->path)) {
      for (Node *b = n->items; b; b = b->next) {
        jsdoc_root_types(f, m->scope, tree, b);
      }
    }
    if (n->kind != N_VARIABLES) {
      continue;
    }
    for (Node *decl = n->items; decl; decl = decl->next) {
      Node *call = decl->b;
      if (!decl->a || decl->a->kind != N_OBJECT || !call || call->kind != N_CALL ||
          !call->a || call->a->kind != N_NAME || strcmp(call->a->text, "require") ||
          frontend_find(m->scope, "require", 0) || !call->items ||
          call->items->kind != N_STRING || call->items->next ||
          call->items->text[0] != '.') {
        continue;
      }
      const char *path = resolve_request(f, m, call, call->items->text, 1, 1);
      if (path && !strcmp(path, tree->source->path)) {
        for (Node *b = decl->a->items; b; b = b->next) {
          jsdoc_root_types(f, m->scope, tree, b);
        }
      }
    }
  }
}

/* A script root can supply the target of an assignment in a second script.
 * Index names independently of executable scopes: the sibling is not emitted. */
static void jsdoc_script_values(Frontend *f, Scope *values, Node *tree) {
  for (Node *n = tree->items; n; n = n->next) {
    if (n->kind == N_FUNCTION && n->text && !frontend_find(values, n->text, 0)) {
      frontend_declare(f, values, n->text, n, 0);
    }
    if (n->kind != N_VARIABLES) {
      continue;
    }
    for (Node *binding = n->items; binding; binding = binding->next) {
      Node *name = binding->a;
      if (name && name->kind == N_NAME && !frontend_find(values, name->text, 0)) {
        frontend_declare(f, values, name->text, binding, 0);
      }
    }
  }
}

/* JS primitive spellings in JSDoc denote primitive types even when capitalized.
 * Object and object retain their separate TypeScript meanings. */
static const char *jsdoc_var_type(Node *type, int js) {
  if (!type || type->kind != N_TYPE_NAME || type->items) {
    return NULL;
  }
  const char *name = type->text;
  if (typescript_predefined_type(name) || !strcmp(name, "Object")) {
    return name;
  }
  static const char *const boxed[] = {"String", "Number",    "Boolean", "BigInt",
                                      "Void",   "Undefined", "Null"};
  static const char *const primitive[] = {"string", "number",    "boolean", "bigint",
                                          "void",   "undefined", "null"};
  for (size_t i = 0; i < sizeof boxed / sizeof *boxed; i++) {
    if (!strcmp(name, boxed[i])) {
      return js ? primitive[i] : name;
    }
  }
  return NULL;
}

static void jsdoc_var_redeclarations(Node *entry, Node *script) {
  if (js_project_module(entry)) {
    return;
  }
  Source *docs = NULL;
  for (Node *vars = entry->items; vars; vars = vars->next) {
    if (vars->kind != N_VARIABLES || !(vars->flags & F_VAR)) {
      continue;
    }
    for (Node *b = vars->items; b; b = b->next) {
      const char *current = jsdoc_var_type(b->annotation, 0);
      if (!current || !b->a || b->a->kind != N_NAME) {
        continue;
      }
      /* The executable script must stay free of synthetic type imports.
       * Collect annotations separately only for a typed var declaration. */
      if (!docs) {
        Source *src = script->source;
        docs = source_alloc(src->arena, sizeof *docs);
        *docs = (Source){.path = src->path,
                         .text = src->text,
                         .length = src->length,
                         .arena = src->arena};
        if (!parse_script_source(docs, 0, 2)) {
          return;
        }
      }
      for (Node *ref = docs->jsdoc_references; ref; ref = ref->next) {
        if (ref->kind != N_BIND || strcmp(ref->text, b->a->text)) {
          continue;
        }
        const char *prior = jsdoc_var_type(ref->annotation, 1);
        if (!prior || !strcmp(prior, current)) {
          continue;
        }
        source_diagnostic(
            b->source, b->a->start,
            "TS2403: Subsequent variable declarations must have the same type. "
            "Variable '%s' must be of type '%s', but here has type '%s'.",
            ref->text, prior, current);
        break;
      }
    }
  }
}

#endif

static void import_js_project_roots(Frontend *f, SourceModule *m) {
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  int js = frontend_script_kind(m->path) == SCRIPT_JS;
  if (!f->arena.check_js || !f->import_cache->no_emit || m->next ||
      (js ? !m->tree->source->jsdoc_references
          : frontend_script_kind(m->path) != SCRIPT_TYPED)) {
    return;
  }
  Scope *globals = NULL;
  Scope *values = js ? frontend_scope(f, NULL, NULL) : NULL;
  size_t len = strlen(f->entry_dir);
  /* Script type declarations are visible to checked JS. Keep the ambient
   * module index intact and never create runtime slots for ambient classes. */
  for (ProjectFile *file = js ? f->import_cache->roots : NULL; file;
       file = file->next) {
    char *path = regular_file(file->source.path);
    if (!path) {
      continue;
    }
    if (strncmp(path, f->entry_dir, len) || path[len] != '/' ||
        !plain_typed_file(script_file(path))) {
      free(path);
      continue;
    }
    Source *source = source_alloc(&f->arena, sizeof *source);
    source->arena = &f->arena;
    source->path = source_text(&f->arena, path, strlen(path));
    free(path);
    source->text = frontend_read_source(f, source->path, &source->length);
    Node *tree = parse_script_source(source, 0, 1);
    if (!tree || js_project_module(tree)) {
      continue;
    }
    jsdoc_script_values(f, values, tree);
    for (Node *n = tree->items; n; n = n->next) {
      if ((n->kind == N_TYPE || n->kind == N_INTERFACE) && n->text) {
        if (!globals) {
          globals = frontend_scope(f, m->scope->parent, NULL);
          m->scope->parent = globals;
        }
        n->scope = globals;
        n->symbol = frontend_declare(f, globals, n->text, n, 1);
      }
    }
  }
  for (ProjectFile *file = f->import_cache->js_roots; file; file = file->next) {
    char *path = regular_file(file->source.path);
    if (!path) {
      continue;
    }
    if (!strcmp(path, m->path) || strncmp(path, f->entry_dir, len) ||
        path[len] != '/' || frontend_script_kind(path) != SCRIPT_JS) {
      free(path);
      continue;
    }
    Source *source = &file->source;
    source->path = source_text(&f->arena, path, strlen(path));
    free(path);
    source->text = frontend_read_source(f, source->path, &source->length);
    Node *tree = parse_script_source(source, 0, js ? 2 : 1);
    if (js) {
      if (tree) {
        if (js_project_module(tree)) {
          if (source->jsdoc_types) {
            jsdoc_imported_types(f, m, tree);
          }
        } else {
          if (!globals) {
            globals = frontend_scope(f, m->scope->parent, NULL);
            m->scope->parent = globals;
          }
          jsdoc_script_values(f, values, tree);
          jsdoc_root_types(f, globals, tree, NULL);
        }
      }
      continue;
    }
    if (!tree || js_project_module(tree)) {
      continue;
    }
    jsdoc_var_redeclarations(m->tree, tree);
    /* A value use still needs the original script's storage during lowering.
     * Reuse its parsed tree and the ordinary module cache and binder. */
    SourceModule *script = load_sources(f, source->path, f->builtins, 1, source->text,
                                        NULL, 0, NULL, tree);
    if (!globals) {
      globals = frontend_scope(f, m->scope->parent, NULL);
      m->scope->parent = globals;
    }
    for (Symbol *sym = script->scope->symbols; sym; sym = sym->next) {
      if (sym->declaration && sym->declaration->source == script->tree->source) {
        Symbol *existing = frontend_find(globals, sym->name, sym->is_type);
        if (!existing || existing->scope != globals || existing->alias != sym) {
          frontend_declare(f, globals, sym->name, sym->declaration, sym->is_type)
              ->alias = sym;
        }
      }
    }
  }
  if (values) {
    for (Node *ref = m->tree->source->jsdoc_references; ref; ref = ref->next) {
      if (ref->kind == N_NAME || ref->kind == N_CALL) {
        ref->symbol = frontend_find(values, ref->text, 0);
      }
    }
  }
#else
  (void)f;
  (void)m;
#endif
}
