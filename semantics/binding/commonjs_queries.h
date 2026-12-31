/* A checked project can refer to a CommonJS export assignment without
 * executing the producer or introducing a runtime import. */
static Node *commonjs_assignment(SourceModule *m) {
  Node *result = NULL;
  for (Node *n = m->tree->items; n; n = n->next) {
    Node *part = n->kind == N_VARIABLES ? n->items : n->kind == N_EXPR ? n : NULL;
    for (; part; part = n->kind == N_VARIABLES ? part->next : NULL) {
      Node *expr = part == n ? n->a : part->b;
      while (expr && expr->kind == N_BINARY && !strcmp(expr->text, "=")) {
        Node *left = expr->a;
        if (left->kind == N_GET && !strcmp(left->text, "exports") &&
            left->a->kind == N_NAME && !strcmp(left->a->text, "module")) {
          if (result) {
            return NULL;
          }
          result = expr->b;
        }
        expr = expr->b;
      }
    }
  }
  return result;
}

static Node *commonjs_class(SourceModule *m, Node *name) {
  if (!name || name->kind != N_NAME) {
    return NULL;
  }
  Symbol *s = frontend_find(m->scope->queries, name->text, 0);
  return s && s->scope == m->scope->queries && s->declaration->kind == N_BIND
             ? parse_class_factory(s->declaration->b)
             : NULL;
}

/* An exported constructor has an instance type. Methods and other values
 * belong only to the value namespace, accessible with typeof import(). */
static void publish_commonjs(Frontend *f, SourceModule *m) {
  Node *value = commonjs_assignment(m);
  if (!value || value->kind != N_OBJECT) {
    return;
  }
  Scope *scope = m->scope->queries;
  for (Node *p = value->items; p; p = p->next) {
    if (p->kind != N_PROPERTY || !p->text || !p->a || p->b) {
      continue;
    }
    if (!m->type_exports) {
      m->type_exports = frontend_scope(f, NULL, NULL);
    }
    Node *decl = class_node(p, N_BIND, p->text);
    decl->flags = F_EXPORT | F_CONST;
    decl->scope = scope;
    decl->a = class_node(p, N_NAME, p->text);
    decl->b = p->a;
    Symbol *s = frontend_declare(f, m->type_exports, p->text, decl, 0);
    if (p->a->kind == N_NAME) {
      Symbol *local = frontend_find(scope, p->a->text, 0);
      if (local && local->scope == scope) {
        s->alias = local;
      }
      Symbol *type = frontend_find(scope, p->a->text, 1);
      if (type && type->scope == scope) {
        frontend_declare(f, m->type_exports, p->text, decl, 1)->alias = type;
      }
    }
  }
}

static SourceModule *commonjs_dependency(Frontend *f, SourceModule *m, Node *at,
                                         const char *name) {
  if (name[0] != '.') {
    return NULL;
  }
  const char *path = resolve_request(f, m, at, name, 1, 1);
  if (!path || !ends(path, ".js")) {
    return NULL;
  }
  const char *previous = f->import_cache->js_query_path;
  f->import_cache->js_query_path = path;
  SourceModule *dep = load_module(f, path, f->builtins, 0, NULL);
  f->import_cache->js_query_path = previous;
  return dep->state == 2 && dep->scope->queries ? dep : NULL;
}

static void check_require_member(Frontend *f, SourceModule *m, Node *access) {
  Node *base = access->a;
  if (base->kind == N_NAME && base->symbol && base->symbol->declaration &&
      base->symbol->declaration->kind == N_BIND) {
    base = base->symbol->declaration->b;
  }
  if (!base || base->kind != N_CALL || base->a->kind != N_NAME ||
      strcmp(base->a->text, "require") || base->a->symbol || !base->items ||
      base->items->kind != N_STRING) {
    return;
  }
  SourceModule *dep = commonjs_dependency(f, m, base, base->items->text);
  Node *value = dep ? commonjs_assignment(dep) : NULL;
  if (!value || value->kind != N_CALL || !(value->flags & F_CONSTRUCT)) {
    return;
  }
  Node *factory = commonjs_class(dep, value->a);
  Node *shape = factory ? factory->annotation : NULL;
  if (!shape || shape->c || (shape->flags & F_CONSTRUCT)) {
    return;
  }
  static const char *const inherited[] = {"constructor",
                                          "toString",
                                          "valueOf",
                                          "toLocaleString",
                                          "hasOwnProperty",
                                          "isPrototypeOf",
                                          "propertyIsEnumerable",
                                          NULL};
  for (int i = 0; inherited[i]; i++) {
    if (!strcmp(access->text, inherited[i])) {
      return;
    }
  }
  for (Node *p = shape->items; p; p = p->next) {
    if (!p->text || !strcmp(p->text, access->text)) {
      return;
    }
  }
  source_diagnostic(access->source, access->name_start,
                    "TS2339: Property '%s' does not exist on type '%s'.", access->text,
                    value->a->text);
}

/* JSDoc's type parser has its own temporary import list. Resolve qualified
 * import types from the declaration's leading tags in the owning file, so
 * relative paths and diagnostics both refer to the JavaScript consumer. */
static void check_doc_imports(Frontend *f, SourceModule *m, Node *statement) {
  Source *s = &m->source;
  size_t end = statement->start;
  while (end && strchr(" \t\r\n", s->text[end - 1])) {
    end--;
  }
  if (end < 5 || strncmp(s->text + end - 2, "*/", 2)) {
    return;
  }
  size_t at = end - 3;
  while (at && strncmp(s->text + at, "/*", 2)) {
    at--;
  }
  if (strncmp(s->text + at, "/**", 3)) {
    return;
  }
  const char *limit = s->text + end - 2;
  for (const char *tag = s->text + at + 3; tag < limit; tag++) {
    if (*tag != '@' || (tag > s->text + at + 3 && !strchr(" \t\n\r*", tag[-1]))) {
      continue;
    }
    if (strncmp(tag, "@param", 6) && strncmp(tag, "@type", 5) &&
        strncmp(tag, "@return", 7)) {
      continue;
    }
    Lexer l = {.source = s, .at = (size_t)(tag - s->text) + 1};
    lex_next(&l);
    if (!token_take(&l, "param") && !token_take(&l, "type") &&
        !token_take(&l, "returns") && !token_take(&l, "return")) {
      continue;
    }
    if (!token_take(&l, "{") || !token_take(&l, "import") || !token_take(&l, "(") ||
        l.token.kind != TOK_STRING) {
      continue;
    }
    const char *path = l.token.text;
    lex_next(&l);
    if (!token_take(&l, ")") || !token_take(&l, ".") || l.token.kind != TOK_NAME ||
        l.token.end > end - 2) {
      continue;
    }
    SourceModule *dep = commonjs_dependency(f, m, statement, path);
    if (dep && dep->type_exports && !type_export(dep, l.token.text)) {
      source_diagnostic(s, l.token.start,
                        "TS2694: Namespace '%s' has no exported member '%s'.", path,
                        l.token.text);
    }
  }
}

static void check_require_reads(Frontend *f, SourceModule *m, Node *n) {
  if (!n) {
    return;
  }
  switch (n->kind) {
  case N_GET:
    check_require_member(f, m, n);
    check_require_reads(f, m, n->a);
    break;
  case N_CALL:
  case N_ARRAY:
  case N_BLOCK:
  case N_VARIABLES:
    if (n->kind == N_CALL) {
      check_require_reads(f, m, n->a);
    }
    for (Node *item = n->items; item; item = item->next) {
      check_require_reads(f, m, item);
    }
    break;
  case N_EXPR:
  case N_RETURN:
  case N_FUNCTION:
  case N_UNARY:
    check_require_reads(f, m, n->a);
    break;
  case N_BINARY:
    if (strcmp(n->text, "=")) {
      check_require_reads(f, m, n->a);
    }
    check_require_reads(f, m, n->b);
    break;
  case N_BIND:
    check_require_reads(f, m, n->b);
    break;
  }
}

static void check_commonjs_queries(Frontend *f, SourceModule *m) {
  Lexer first = {.source = &m->source, .js_mode = JS_CHECKED};
  lex_next(&first);
  if (first.js_mode != JS_CHECKED) {
    return;
  }
  if (strstr(m->source.text, "import")) {
    for (Node *stmt = m->tree->items; stmt; stmt = stmt->next) {
      if (stmt->kind == N_FUNCTION || stmt->kind == N_VARIABLES) {
        check_doc_imports(f, m, stmt);
      }
    }
  }
  if (strstr(m->source.text, "require")) {
    check_require_reads(f, m, m->tree);
  }
}
