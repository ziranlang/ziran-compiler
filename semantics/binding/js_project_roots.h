/* In a checked project, script declarations share the global scope even
 * without an import. Module declarations remain private to their file. */
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
static SourceModule *load_sources(Frontend *f, const char *path, Scope *builtins,
                                  int runtime, const char *inline_source,
                                  const char **files, size_t count, const char *c_input,
                                  Node *declarations);

static int js_project_module(Node *tree) {
  for (Node *n = tree->items; n; n = n->next) {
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

/* Parse declarations without checking the sibling's body as part of this
 * root. A syntax error belongs to the sibling's own check. */
static Node *js_project_tree(Source *s) {
  Arena *arena = s->arena;
  jmp_buf trial, *outer = arena->trial;
  int silent = arena->trial_silent, checked = arena->check_js;
  size_t count = arena->diagnostic_count;
  arena->trial = &trial;
  arena->trial_silent = 1;
  arena->check_js = 0;
  Node *tree;
  if (setjmp(trial)) {
    tree = NULL;
  } else {
    tree = source_parse(s, 0);
  }
  arena->trial = outer;
  arena->trial_silent = silent;
  arena->check_js = checked;
  if (arena->diagnostic_count != count) {
    source_discard_diagnostics(arena, count);
  }
  return tree;
}
#endif

static void import_js_project_roots(Frontend *f, SourceModule *m) {
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  if (!f->arena.check_js || !f->import_cache->no_emit || m->next ||
      frontend_script_kind(m->path) != SCRIPT_TYPED) {
    return;
  }
  Scope *globals = NULL;
  size_t len = strlen(f->entry_dir);
  for (ProjectFile *file = f->import_cache->js_roots; file; file = file->next) {
    char *path = regular_file(file->source.path);
    if (!path) {
      continue;
    }
    if (strncmp(path, f->entry_dir, len) || path[len] != '/' || !ends(path, ".js")) {
      free(path);
      continue;
    }
    Source *source = &file->source;
    source->path = source_text(&f->arena, path, strlen(path));
    free(path);
    source->text = frontend_read_source(f, source->path, &source->length);
    Node *tree = js_project_tree(source);
    if (!tree || js_project_module(tree)) {
      continue;
    }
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
#else
  (void)f;
  (void)m;
#endif
}
