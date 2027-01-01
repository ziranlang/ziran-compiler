/* A checked project can refer to a CommonJS export assignment without
 * executing the producer or introducing a runtime import. */
static int commonjs_receiver(Node *n) {
  return n && n->kind == N_GET && !strcmp(n->text, "exports") && n->a->kind == N_NAME &&
         !strcmp(n->a->text, "module") && !n->a->symbol;
}

static Node *commonjs_assignment(SourceModule *m) {
  Node *result = NULL;
  for (Node *n = m->tree->items; n; n = n->next) {
    Node *part = n->kind == N_VARIABLES ? n->items : n->kind == N_EXPR ? n : NULL;
    for (; part; part = n->kind == N_VARIABLES ? part->next : NULL) {
      Node *expr = part == n ? n->a : part->b;
      while (expr && expr->kind == N_BINARY && !strcmp(expr->text, "=")) {
        Node *left = expr->a;
        if (commonjs_receiver(left)) {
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
  Scope *scope = m->scope->queries ? m->scope->queries : m->scope;
  Symbol *s = frontend_find(scope, name->text, 0);
  return s && (s->scope == scope || s->scope == m->scope) && s->declaration &&
                 s->declaration->kind == N_BIND
             ? parse_class_factory(s->declaration->b)
             : NULL;
}

/* An object literal assigns values, including constructor values. Only
 * declarations such as a JSDoc typedef introduce an exported type. */
static void publish_commonjs(Frontend *f, SourceModule *m) {
  Node *value = commonjs_assignment(m);
  if (!value || value->kind != N_OBJECT) {
    return;
  }
  Scope *scope = m->scope->queries;
  if (!m->type_exports) {
    m->type_exports = frontend_scope(f, NULL, NULL);
  }
  for (Node *doc = m->tree->source->jsdoc_types; doc; doc = doc->next) {
    if (!doc->annotation) {
      continue;
    }
    Node *alias = class_node(doc, N_TYPE, doc->text);
    alias->flags = F_EXPORT;
    alias->scope = scope;
    alias->annotation = doc->annotation;
    alias->type_parameters = doc->type_parameters;
    alias->symbol = frontend_declare(f, m->type_exports, alias->text, alias, 1);
  }
  for (Node *p = value->items; p; p = p->next) {
    if (p->kind != N_PROPERTY || !p->text || !p->a || p->b) {
      continue;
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
    }
  }
}

#ifndef ZIRAN_WITHOUT_TYPESCRIPT
static const char *require_package(Frontend *f, const char *name) {
  const char *path = project_module(f, name);
  if (path || !package_subpath(name)) {
    return path;
  }
  char *dir = package_path(&f->arena, f->entry_dir, "node_modules");
  char *base = package_path(&f->arena, dir, name);
  char *resolved = frontend_script_kind(name) == SCRIPT_JS ? regular_file(base) : NULL;
  if (!resolved) {
    resolved = regular_file(package_path(&f->arena, base, "index.js"));
  }
  if (!resolved) {
    return NULL;
  }
  path = source_text(&f->arena, resolved, strlen(resolved));
  free(resolved);
  return path;
}
#endif

static SourceModule *commonjs_dependency(Frontend *f, SourceModule *m, Node *at,
                                         const char *name) {
  const char *path = NULL;
  if (name[0] == '.' || host_absolute(name)) {
    path = resolve_request(f, m, at, name, 1, 1);
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  } else if (f->arena.diagnostic_root && !package_has_mapping(f, name)) {
    path = require_package(f, name);
#endif
  }
  if (!path || (frontend_script_kind(path) != SCRIPT_JS &&
                frontend_script_kind(path) != SCRIPT_TYPED)) {
    return NULL;
  }
  const char *previous = f->import_cache->js_query_path;
  if (at->kind == N_CALL) {
    f->import_cache->js_query_path = path;
  }
  SourceModule *dep = load_module(f, path, f->builtins, 0, NULL);
  f->import_cache->js_query_path = previous;
  return dep->state == 2 && dep->scope->queries ? dep : NULL;
}

#include "commonjs_exports.h"
#include "require_types.h"

static void check_commonjs_member(Frontend *f, SourceModule *m, Node *access) {
  Node *base = access->a;
  if (base->kind == N_NAME && base->symbol && base->symbol->declaration &&
      base->symbol->declaration->kind == N_BIND) {
    Node *binding = base->symbol->declaration;
    if (!binding->a || binding->a->kind != N_NAME) {
      return;
    }
    base = binding->b;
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
  if (exports_object(base)) {
    if (missing_export_property(m, access->text)) {
      source_diagnostic(access->source, access->name_start,
                        "TS2339: Property '%s' does not exist on module exports.",
                        access->text);
    }
    return;
  }
  if (base && base->kind == N_GET && literal_require(base->a)) {
    Node *call = base->a;
    SourceModule *module = commonjs_dependency(f, m, call, call->items->text);
    Node *object = module ? export_object_literal(module, base->text) : NULL;
    check_export_object(object, access, base->text);
    return;
  }
  SourceModule *dep = m;
  if (literal_require(base)) {
    dep = commonjs_dependency(f, m, base, base->items->text);
  } else if (!commonjs_receiver(base) &&
             !(base && base->kind == N_BINARY && !strcmp(base->text, "=") &&
               commonjs_receiver(base->a))) {
    return;
  }
  Node *value = dep ? commonjs_assignment(dep) : NULL;
  if (dep != m && value && value->kind == N_OBJECT && !extended_exports(dep)) {
    check_export_object(value, access, base->items->text);
    return;
  }
  if (!value || value->kind != N_CALL || !(value->flags & F_CONSTRUCT)) {
    return;
  }
  Node *factory = commonjs_class(dep, value->a);
  Node *shape = factory ? factory->annotation : NULL;
  if (!shape || shape->c || (shape->flags & F_CONSTRUCT)) {
    return;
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

/* Resolve each literal call once for diagnostics, including unused results.
 * Member checks may later follow several different reads of the same call. */
static void check_require_target(Frontend *f, SourceModule *m, Node *call) {
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  Node *arg = call->items;
  if (!literal_require(call) || !f->arena.diagnostic_root) {
    return;
  }
  const char *name = arg->text;
  if (*name == '.' || host_absolute(name)) {
    if (resolve_request(f, m, call, name, 1, 1)) {
      return;
    }
  } else if (package_has_mapping(f, name) || require_package(f, name)) {
    return;
  }
  source_diagnostic(
      arg->source, arg->start,
      "TS2307: Cannot find module '%s' or its corresponding type declarations.", name);
#else
  (void)f;
  (void)m;
  (void)call;
#endif
}

static void check_commonjs_members(Frontend *f, SourceModule *m, Node *n) {
  if (!n) {
    return;
  }
  switch (n->kind) {
  case N_GET:
    check_commonjs_member(f, m, n);
    check_commonjs_members(f, m, n->a);
    break;
  case N_CALL:
  case N_ARRAY:
  case N_BLOCK:
  case N_VARIABLES:
    if (n->kind == N_CALL) {
      check_require_target(f, m, n);
      check_commonjs_members(f, m, n->a);
    }
    for (Node *item = n->items; item; item = item->next) {
      check_commonjs_members(f, m, item);
    }
    break;
  case N_EXPR:
  case N_RETURN:
  case N_FUNCTION:
  case N_UNARY:
    check_commonjs_members(f, m, n->a);
    break;
  case N_BINARY:
    check_commonjs_members(f, m, n->a);
    check_commonjs_members(f, m, n->b);
    break;
  case N_BIND:
    check_commonjs_members(f, m, n->b);
    break;
  }
}

/* A bare write to exports does not establish a CommonJS module by itself.
 * Resolve it only after checking the rest of the file for an unshadowed
 * module indicator. Keep the wrapper binding out of executable scopes. */
static Node *commonjs_indicator(SourceModule *m) {
  for (Node *n = m->tree->items; n; n = n->next) {
    Node *part = n->kind == N_VARIABLES ? n->items : n->kind == N_EXPR ? n : NULL;
    for (; part; part = part == n ? NULL : part->next) {
      Node *expr = part == n ? n->a : part->b;
      while (expr && expr->kind == N_BINARY && !strcmp(expr->text, "=")) {
        Node *lhs = expr->a;
        if (commonjs_receiver(lhs) ||
            ((lhs->kind == N_GET || lhs->kind == N_INDEX) &&
             (exports_object(lhs->a) || commonjs_receiver(lhs->a)))) {
          return lhs;
        }
        expr = expr->b;
      }
      while (expr && (expr->kind == N_GET || expr->kind == N_INDEX)) {
        expr = expr->a;
      }
      if (literal_require(expr)) {
        return expr;
      }
    }
  }
  return NULL;
}

/* Property keys in require patterns and CommonJS exports do not introduce
 * locals. Collect bare reads before indexing sibling scripts, then use the
 * same lexical and project lookup as checked assignment targets. */
static void collect_commonjs_reads(SourceModule *m) {
  Source *source = m->tree->source;
  Lexer first = {.source = source, .js_mode = JS_CHECKED};
  lex_next(&first);
  if (first.js_mode != JS_CHECKED || !commonjs_indicator(m)) {
    return;
  }
  for (Node *stmt = m->tree->items; stmt; stmt = stmt->next) {
    Node *name = stmt->kind == N_EXPR ? stmt->a : NULL;
    if (name && name->kind == N_CALL) {
      name = name->a;
    }
    if (!name || name->kind != N_NAME || !strcmp(name->text, "require") ||
        !strcmp(name->text, "exports") || !strcmp(name->text, "module") ||
        !strcmp(name->text, "this") || !strcmp(name->text, "globalThis")) {
      continue;
    }
    Node *ref = class_node(name, N_NAME, name->text);
    ref->a = name;
    ref->next = source->jsdoc_references;
    source->jsdoc_references = ref;
  }
}

static void bind_commonjs_exports(Frontend *f, SourceModule *m) {
  Symbol *binding = NULL;
  for (Node *ref = m->tree->source->jsdoc_references; ref; ref = ref->next) {
    if (ref->kind != N_NAME || ref->a->symbol || strcmp(ref->text, "exports")) {
      continue;
    }
    if (!binding) {
      Node *indicator = commonjs_indicator(m);
      if (!indicator) {
        return;
      }
      binding =
          frontend_declare(f, frontend_scope(f, NULL, NULL), "exports", indicator, 0);
    }
    ref->symbol = binding;
  }
}

static void check_commonjs_queries(Frontend *f, SourceModule *m) {
  Lexer first = {.source = &m->source, .js_mode = JS_CHECKED};
  lex_next(&first);
  if (first.js_mode != JS_CHECKED) {
    return;
  }
  bind_commonjs_exports(f, m);
  import_require_types(f, m);
  for (Node *request = m->tree->source->jsdoc_imports; request;
       request = request->next) {
    SourceModule *dep = commonjs_dependency(f, m, request, request->text);
    if (!dep) {
      continue;
    }
    for (Node *member = request->items; member; member = member->next) {
      Symbol *exported =
          member->b ? query_export(dep, member->text) : type_export(dep, member->text);
      if (!exported && !member->b && frontend_script_kind(dep->path) == SCRIPT_JS &&
          !dep->type_exports && query_export(dep, member->text)) {
        source_diagnostic(member->source, member->start,
                          "TS2694: Namespace '\"%s\"' has no exported member '%s'.",
                          request->text, member->text);
      } else if (!exported && dep->type_exports) {
        missing_commonjs_member(member->source, member->start, dep, member->text);
      }
    }
  }
  if (strstr(m->source.text, "require") || strstr(m->source.text, "exports")) {
    check_commonjs_members(f, m, m->tree);
  }
}
