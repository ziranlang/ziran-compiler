/* Source-only projects list their roots explicitly. Quoted declarations are
 * separate module scopes, even when several share a declaration file. */
static int quoted_module(Node *n) {
  return (n->kind == N_BLOCK ||
          (n->kind == N_EMPTY && !(n->flags & F_FUNCTION_SIGNATURE))) &&
         n->text && n->name_start;
}

#ifndef ZIRAN_WITHOUT_TYPESCRIPT
static int pattern_matches(const char *, const char *);

/* Collect declarations once. An external file contributes augmentations,
 * which cannot establish the existence of a module on their own. */
static void index_ambient_modules(Frontend *f) {
  ImportCache *cache = f->import_cache;
  Node **tail = &cache->quoted_modules;
  for (ProjectFile *file = cache->roots; file; file = file->next) {
    Source *s = &file->source;
    if (!package_exists(s->path)) {
      continue;
    }
    s->text = frontend_read_source(f, s->path, &s->length);
    if (!strstr(s->text, "module") || !strstr(s->text, "declare")) {
      continue;
    }
    Node *root = parse_script_source(s, 0, 0);
    int external = script_file(s->path) == FILE_MTS;
    for (Node *n = root->items; n; n = n->next) {
      if (n->kind == N_IMPORT || n->kind == N_EXPORT || (n->flags & F_EXPORT)) {
        external = 1;
      }
    }
    for (Node *n = root->items; n;) {
      Node *next = n->next;
      if (quoted_module(n)) {
        if (external) {
          n->flags |= F_EXPORT;
        }
        *tail = n;
        tail = &n->next;
        *tail = NULL;
      }
      n = next;
    }
  }
  cache->roots = NULL;
}

static AmbientModule *ambient_module(Frontend *f, const char *name) {
  ImportCache *cache = f->import_cache;
  for (AmbientModule *a = cache->ambient; a; a = a->next) {
    if (!strcmp(a->name, name)) {
      return a;
    }
  }
  if (cache->roots) {
    index_ambient_modules(f);
  }
  /* Exact declarations win, otherwise use the longest matching prefix. */
  Node *best = NULL;
  size_t prefix = 0;
  for (Node *n = cache->quoted_modules; n; n = n->next) {
    if ((n->flags & F_EXPORT) || !pattern_matches(n->text, name)) {
      continue;
    }
    const char *star = strchr(n->text, '*');
    if (!star) {
      best = n;
      break;
    }
    if (!best || (size_t)(star - n->text) > prefix) {
      best = n;
      prefix = star - n->text;
    }
  }
  if (!best) {
    return NULL;
  }
  AmbientModule *a = source_alloc(&f->arena, sizeof *a);
  a->name = name;
  a->path = source_alloc(&f->arena,
                         strlen(f->entry_dir) + strlen(name) + sizeof "/<ambient:>.ts");
  sprintf(a->path, "%s/<ambient:%s>.ts", f->entry_dir, name);
  a->tree = source_node(best->source, N_BLOCK, 0);
  Node **tail = &a->tree->items;
  for (Node *n = cache->quoted_modules; n; n = n->next) {
    if (strcmp(n->text, (n->flags & F_EXPORT) ? name : best->text)) {
      continue;
    }
    if (n->kind == N_EMPTY) {
      a->shorthand = n;
    }
    /* Binding mutates nodes. Never share a wildcard body across names. */
    *tail = frontend_copy_type_syntax(&f->arena, n->items);
    while (*tail) {
      Node *item = *tail;
      /* An ambient export assignment forwards its entity through the
       * synthetic default import, retaining the original binding. */
      if (item->kind == N_EXPR && item->a && item->a->kind == N_NAME) {
        item->kind = N_EXPORT;
        item->text = NULL;
        item->flags |= F_EXPORT | F_DEFAULT;
      }
      if (item->kind == N_VARIABLES || item->kind == N_FUNCTION ||
          item->kind == N_TYPE || item->kind == N_INTERFACE) {
        item->flags |= F_EXPORT | F_AMBIENT;
      }
      tail = &item->next;
    }
  }
  a->next = cache->ambient;
  cache->ambient = a;
  return a;
}

static char *package_source_file(Frontend *f, const char *directory, const char *name) {
  char *base = package_path(&f->arena, directory, name);
  const char *suffixes[] = {"",
                            script_files[FILE_TS].extension,
                            script_files[FILE_TSX].extension,
                            ".d.ts",
                            "/index.ts",
                            "/index.tsx",
                            "/index.d.ts"};
  char *candidate = source_alloc(&f->arena, strlen(base) + sizeof "/index.d.ts");
  for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; i++) {
    if (!i && frontend_script_kind(name) != SCRIPT_TYPED) {
      continue;
    }
    sprintf(candidate, "%s%s", base, suffixes[i]);
    char *resolved = regular_file(candidate);
    if (!resolved) {
      continue;
    }
    char *path = source_text(&f->arena, resolved, strlen(resolved));
    free(resolved);
    return path;
  }
  return NULL;
}

static char *project_module(Frontend *f, const char *name) {
  if (package_subpath(name)) {
    char *dir = package_path(&f->arena, f->entry_dir, "node_modules");
    char *path = package_source_file(f, dir, name);
    if (path) {
      return path;
    }
    /* DefinitelyTyped represents @scope/pkg as @types/scope__pkg. */
    const char *typed_name = name;
    const char *slash = strchr(name, '/');
    if (name[0] == '@' && slash && slash > name + 1) {
      char *scoped = source_alloc(&f->arena, strlen(name) + 1);
      sprintf(scoped, "%.*s__%s", (int)(slash - name - 1), name + 1, slash + 1);
      typed_name = scoped;
    }
    path = package_source_file(f, package_path(&f->arena, dir, "@types"), typed_name);
    if (path) {
      return path;
    }
  }
  AmbientModule *a = ambient_module(f, name);
  if (a) {
    return a->path;
  }
  return NULL;
}

/* A const enum re-export declares the same enum shape locally.
 * Reading the enum itself to initialize a snapshot would violate TS2475. */
static void forward_const_enum(Frontend *f, Node *request, const char *alias,
                               Node *decl) {
  if (strncmp(alias, "[[Reexport", 10) || decl->kind != N_BIND || !decl->a ||
      !(decl->a->flags & F_CONST_ENUM_NAME)) {
    return;
  }
  for (Node *n = request->next; n && n->kind == N_VARIABLES; n = n->next) {
    Node *binding = n->items;
    if (binding && binding->b && binding->b->kind == N_NAME &&
        !strcmp(binding->b->text, alias)) {
      n->flags |= F_AMBIENT | F_CONST;
      binding->a->flags |= F_CONST_ENUM_NAME;
      binding->annotation = decl->annotation
                                ? frontend_copy_type_syntax(&f->arena, decl->annotation)
                                : class_node(binding, N_TYPE_QUERY, alias);
      binding->b = NULL;
      return;
    }
  }
}

#endif

/* Shorthand declarations give each requested named export type any. Like
 * other ambient bindings, values need a module slot for forwarded imports. */
static Symbol *shorthand_export(Frontend *f, SourceModule *dependency,
                                const char *target, const char *name, int is_type) {
  for (AmbientModule *a = f->import_cache->ambient; a; a = a->next) {
    if (a->path != target || !a->shorthand) {
      continue;
    }
    Node *decl = source_node(a->shorthand->source, N_BIND, a->shorthand->start);
    decl->flags = F_EXPORT | F_AMBIENT;
    decl->a = source_node(decl->source, N_NAME, decl->start);
    decl->a->text = name;
    Symbol *s = frontend_declare(f, dependency->scope, name, decl, is_type);
    s->type = frontend_primitive(f, TYPE_ANY);
    decl->a->symbol = s;
    s->module = dependency;
    if (!is_type) {
      s->slot = dependency->index < 0
                    ? dependency->pending_slots++
                    : f->runtime->program.modules[dependency->index].slots++;
    }
    return s;
  }
  return NULL;
}

/* Resolution is cached by path, but the legality of a TypeScript extension
 * belongs to each import. A missing target must still report TS2307. */
static void check_import_extension(Frontend *f, Node *request, const char *name) {
  if (!f->import_cache->no_emit || (request->flags & F_TYPE_ONLY) ||
      frontend_script_kind(name) != SCRIPT_TYPED ||
      frontend_script_kind(request->source->path) != SCRIPT_TYPED) {
    return;
  }
  if (ends(name, ".d.ts") || ends(name, ".d.mts") || ends(name, ".d.cts")) {
    source_error(
        request->source, request->start,
        "TS2846: A declaration file cannot be imported without 'import type'.");
  }
  if (!f->import_cache->allow_ts_extensions) {
    source_error(request->source, request->start,
                 "TS5097: An import path can only end with a '%s' extension when "
                 "'allowImportingTsExtensions' is enabled.",
                 strrchr(name, '.'));
  }
}

/* Name binding deliberately excludes erased imports from the value scope.
 * Retain the reason for each unresolved read, following renamed aliases.
 * A shadowing value already has a symbol. Type syntax and export clauses do
 * not perform a read. */
static void check_erased_imports(SourceModule *m, Node *list) {
  for (Node *n = list; n; n = n->next) {
    if (n->kind == N_IMPORT || n->kind == N_TYPE || n->kind == N_INTERFACE ||
        (n->kind == N_EXPORT && !n->a)) {
      continue;
    }
    if (n->kind == N_NAME && !n->symbol && n->scope && n->text) {
      Symbol *query = frontend_find(m->scope->queries, n->text, 0);
      if (query && query->scope == m->scope->queries && query->alias) {
        for (Symbol *s = query; s; s = s->alias) {
          Node *decl = s->declaration;
          if (decl && (decl->flags & F_TYPE_ONLY) &&
              (decl->kind == N_BIND || decl->kind == N_EXPORT)) {
            source_diagnostic(n->source, n->start,
                              decl->kind == N_BIND
                                  ? "TS1361: '%s' cannot be used as a value because it "
                                    "was imported using 'import type'."
                                  : "TS1362: '%s' cannot be used as a value because it "
                                    "was exported using 'export type'.",
                              n->text);
            /* The name did resolve. Keep its query symbol for subsequent
             * checking so it isn't reported again as an unknown binding. */
            n->symbol = query;
            break;
          }
        }
      }
    }
    check_erased_imports(m, n->a);
    check_erased_imports(m, n->b);
    check_erased_imports(m, n->c);
    check_erased_imports(m, n->d);
    check_erased_imports(m, n->items);
  }
}

static void missing_commonjs_member(Source *source, size_t start,
                                    SourceModule *dependency, const char *name) {
  const char *path = dependency->path;
  size_t length = strlen(path);
  if (frontend_script_kind(path) == SCRIPT_JS) {
    length -= strlen(script_files[FILE_JS].extension);
  }
  source_diagnostic(source, start,
                    "TS2694: Namespace '\"%.*s\".export=' has no exported member '%s'.",
                    (int)length, path, name);
}

/* A qualified typeof can name a type-only export, but typeof on the
 * namespace itself must describe just its runtime properties. Resolve the
 * qualified name against the query scope after lexical shadowing is known. */
static void bind_namespace_queries(SourceModule *m, Scope *outer, Node *list) {
  for (Node *n = list; n; n = n->next) {
    if (n->kind == N_IMPORT) {
      continue;
    }
    Scope *scope = n->scope ? n->scope : outer;
    if (n->kind == N_TYPE_QUERY && n->a && n->a->kind == N_TYPE_QUERY && !n->a->a &&
        n->a->text && n->text) {
      /* typeof import() selects a value export, even when an identically
       * named JSDoc type exists. Diagnose at the queried member. */
      Symbol *space = frontend_find(m->scope->queries, n->a->text, 0);
      if (space && space->scope == m->scope->queries && space->namespace_module &&
          space->namespace_module->type_exports &&
          !strncmp(space->name, "[[TypeImport", 12) &&
          !frontend_find(space->namespace_module->type_exports, n->text, 0)) {
        missing_commonjs_member(n->source, n->start, space->namespace_module, n->text);
        n->kind = N_TYPE_INTRINSIC;
        continue;
      }
      Symbol *base = frontend_find(scope, n->a->text, 0);
      if (!base || (base->scope == m->scope && base->declaration)) {
        size_t size = strlen(n->a->text) + strlen(n->text) + 2;
        char *name = source_alloc(m->source.arena, size);
        snprintf(name, size, "%s.%s", n->a->text, n->text);
        Symbol *query = frontend_find(m->scope->queries, name, 0);
        Node *binding =
            query && query->scope == m->scope->queries ? query->declaration : NULL;
        if (binding && binding->kind == N_BIND && binding->text &&
            !strcmp(binding->text, "*") &&
            (!base || base->declaration->b == binding->b)) {
          n->text = query->name;
          n->a = NULL;
        }
      }
    }
    bind_namespace_queries(m, scope, n->annotation);
    bind_namespace_queries(m, scope, n->items);
    bind_namespace_queries(m, scope, n->a);
    bind_namespace_queries(m, scope, n->b);
    bind_namespace_queries(m, scope, n->c);
    bind_namespace_queries(m, scope, n->d);
  }
}
