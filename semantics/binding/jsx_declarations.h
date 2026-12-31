/* Project declaration files can augment the global JSX namespace without a
 * runtime import. Keep module-private namespaces out of the consumer scope. */
static void jsx_project_declarations(Frontend *f) {
  SourceModule *entry = f->entry;
  if (!f->arena.jsx_preserve || !entry->tree || script_file(entry->path) != FILE_TSX) {
    return;
  }
  for (ProjectFile *file = f->import_cache->roots; file; file = file->next) {
    Source *s = &file->source;
    ScriptFile kind = script_file(s->path);
    if (!(plain_typed_file(kind) || ends(s->path, ".d.mts") ||
          ends(s->path, ".d.cts")) ||
        !package_exists(s->path)) {
      continue;
    }
    SourceModule *loaded = f->modules;
    while (loaded && strcmp(loaded->path, s->path)) {
      loaded = loaded->next;
    }
    if (loaded) {
      continue;
    }
    s->text = frontend_read_source(f, s->path, &s->length);
    if (!strstr(s->text, "JSX") ||
        (!strstr(s->text, "namespace") && !strstr(s->text, "module"))) {
      continue;
    }
    SourceModule *m = frontend_load_path(f, s->path, 0);
    if (!m || !m->tree) {
      continue;
    }
    /* A script contributes top-level declarations. External modules only
     * contribute declarations from explicit global augmentations. */
    int external = kind == FILE_MTS || kind == FILE_CTS;
    for (Node *n = m->tree->items; n; n = n->next) {
      if (n->kind == N_IMPORT || n->kind == N_EXPORT || (n->flags & F_EXPORT)) {
        external = 1;
      }
    }
    for (Node *n = m->tree->items; n; n = n->next) {
      int global = n->kind == N_BLOCK && (n->flags & F_AMBIENT) && !n->text;
      if (external && !global) {
        continue;
      }
      for (Node *d = global ? n->items : n; d; d = global ? d->next : NULL) {
        if ((d->kind != N_INTERFACE && d->kind != N_TYPE) ||
            strncmp(d->text, "JSX.", 4)) {
          continue;
        }
        if (entry->scope->parent == f->builtins) {
          entry->scope->parent = frontend_scope(f, f->builtins, entry->tree);
        }
        Symbol *type = frontend_declare(f, entry->scope->parent, d->text, d, 1);
        if (d->symbol) {
          type->alias = d->symbol;
        } else {
          d->scope = m->scope;
          d->symbol = type;
        }
      }
    }
  }
}
