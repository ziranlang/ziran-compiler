/* Project declaration files can augment the global JSX namespace without a
 * runtime import. Keep module-private namespaces out of the consumer scope. */
static void jsx_project_declarations(Frontend *f) {
  SourceModule *entry = f->entry;
  if (!f->arena.jsx_preserve || !entry->tree || !ends(entry->path, ".tsx")) {
    return;
  }
  for (ProjectFile *file = f->import_cache->roots; file; file = file->next) {
    Source *s = &file->source;
    if (!(ends(s->path, ".d.ts") || ends(s->path, ".d.mts") || ends(s->path, ".d.cts")) ||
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
    if (!strstr(s->text, "JSX") || !strstr(s->text, "global")) {
      continue;
    }
    SourceModule *m = frontend_load_path(f, s->path, 0);
    if (!m || !m->tree) {
      continue;
    }
    /* Type-only loads predeclare top-level types. Augmentations are nested
     * blocks, so publish their JSX types in the consumer's global scope. */
    for (Node *n = m->tree->items; n; n = n->next) {
      if (n->kind != N_BLOCK || !(n->flags & F_AMBIENT) || n->text) {
        continue;
      }
      for (Node *d = n->items; d; d = d->next) {
        if ((d->kind != N_INTERFACE && d->kind != N_TYPE) ||
            strncmp(d->text, "JSX.", 4)) {
          continue;
        }
        if (entry->scope->parent == f->builtins) {
          entry->scope->parent = frontend_scope(f, f->builtins, entry->tree);
        }
        d->scope = m->scope;
        d->symbol = frontend_declare(f, entry->scope->parent, d->text, d, 1);
      }
    }
  }
}
