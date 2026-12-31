/* Included by modules.c only for builds that consume program trees. Source
 * discovery and diagnostics also serve compilers with only direct emitters. */
#include "tree_builtins.h"

static void declare_core(Frontend *f, Scope *scope) {
  static const struct {
    const char *name;
    int id;
  } names[] = {{"print", ZX_BUILTIN_PRINT},
               {"createRealm", ZX_BUILTIN_CREATE_REALM},
               {"runScript", FRONTEND_RUN_SCRIPT},
               {"signal", ZX_BUILTIN_SIGNAL},
               {"String", ZX_BUILTIN_STRING},
               {"today", ZX_BUILTIN_TODAY},
               {"readData", ZX_BUILTIN_READ_DATA},
               {"writeData", ZX_BUILTIN_WRITE_DATA},
               {"parseJson", -2},
               {"localTime", ZX_BUILTIN_LOCAL_TIME},
               {"randomId", ZX_BUILTIN_RANDOM_ID},
               {"viewport", ZX_BUILTIN_VIEWPORT},
               {"monitorBounds", ZX_BUILTIN_MONITOR_BOUNDS},
               {"setWindowBounds", ZX_BUILTIN_WINDOW_BOUNDS},
               {"requestClose", ZX_BUILTIN_REQUEST_CLOSE},
               {"close", ZX_BUILTIN_CLOSE},
               {"bounds", ZX_BUILTIN_BOUNDS},
               {"droppedFiles", ZX_BUILTIN_DROPPED},
               {"focus", ZX_BUILTIN_FOCUS},
               {"service", ZX_BUILTIN_COUNT},
               {"valueService", ZX_BUILTIN_VALUE_SERVICE_BINDING},
               {"native", ZX_BUILTIN_NATIVE_BINDING},
               {"console", -2},
               {"Math", -2},
               {"JSON", -2},
               /* Frontend-synthesized object operations: construct and apply. */
               {"[[Object]]", -2},

#define ZX_ERROR_GLOBAL(id, name) {#name, id},
               ZX_ERROR_CLASSES(ZX_ERROR_GLOBAL)
#undef ZX_ERROR_GLOBAL
                   {"Iterator", -2},
               {"ShadowRealm", -2},
               {"Symbol", -2},
               {"BigInt", -2},
               {"Date", -2},
               {"Promise", -2},
               {"document", -2},
               {"Document", -2},
               {"DOMParser", ZX_BUILTIN_DOM_PARSER},
               {"Array", -2},
               {"Map", -2},
               {"Set", -2},
               {"WeakMap", -2},
               {"WeakSet", -2},
               {"WeakRef", -2},
               {"FinalizationRegistry", -2},
               {"Boolean", ZX_BUILTIN_BOOLEAN},
               {"isNaN", -2},
               {"isFinite", -2},
               {"encodeURI", ZX_BUILTIN_ENCODE_URI},
               {"encodeURIComponent", ZX_BUILTIN_ENCODE_COMPONENT},
               {"decodeURI", ZX_BUILTIN_DECODE_URI},
               {"decodeURIComponent", ZX_BUILTIN_DECODE_COMPONENT},
               {"parseFloat", ZX_BUILTIN_PARSE_FLOAT},
               {"parseInt", ZX_BUILTIN_PARSE_INT},
               {"RegExp", FRONTEND_REGEXP},
               {"DisposableStack", FRONTEND_DISPOSABLE_STACK},
               {"AsyncDisposableStack", FRONTEND_ASYNC_DISPOSABLE_STACK},
               {"Atomics", -2},
               {"Intl", -2},
               {"Proxy", -2},
               {"Object", -2},
               {"NaN", FRONTEND_GLOBAL_CONSTANT},
               {"Infinity", FRONTEND_GLOBAL_CONSTANT},
               {"undefined", FRONTEND_GLOBAL_CONSTANT},
               {"Number", ZX_BUILTIN_NUMBER}};

  static Source source = {"ziran", "", 0, NULL};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    Node *n = source_node(&(Source){"ziran", "", 0, &f->arena}, N_NAME, 0);
    n->source = &source;
    if (f->exclude_dom &&
        (!strcmp(names[i].name, "document") || !strcmp(names[i].name, "console"))) {
      continue;
    }
    Symbol *s = frontend_declare(f, scope, names[i].name, n, 0);
    s->builtin = names[i].id;
  }
  frontend_web_globals(f, scope);
  for (int i = ZX_TA_BUFFER; i < ZX_TA_COUNT; i++) {
    Node *n = source_node(&(Source){"ziran", "", 0, &f->arena}, N_NAME, 0);
    n->source = &source;
    frontend_declare(f, scope, zx_view_names[i], n, 0)->builtin = -2;
  }
  static const char *types[] = {
      "Element",        "Signal",      "FormEvent",   "ClickEvent",       "PinchEvent",
      "PointerEvent",   "WheelEvent",  "ScrollEvent", "ScrollPhaseEvent", "KeyEvent",
      "SelectionEvent", "ToggleEvent", "Resource",    "ImageHandle"};
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    Node *n = source_node(&(Source){"ziran", "", 0, &f->arena}, N_TYPE, 0);
    n->source = &source;
    n->text = types[i];
    frontend_declare(f, scope, types[i], n, 1);
  }
}

// Tarjan's algorithm over static JS imports. A cycle shares an evaluation
// failure, even when a member returned before another member threw. The
// lowest image index is the first initializer on standalone ZX runners.
static void javascript_cycles(SourceModule *m, SourceModule **stack, unsigned *visit) {
  m->ancestor = m->visit = ++*visit;
  m->stack_next = *stack;
  *stack = m;
  for (ModuleImport *edge = m->imports; edge; edge = edge->next) {
    if (edge->mixed) {
      continue;
    }
    SourceModule *dep = edge->target;
    unsigned low = dep->visit;
    if (!low) {
      javascript_cycles(dep, stack, visit);
      low = dep->ancestor;
    }
    if (dep->ancestor && low < m->ancestor) {
      m->ancestor = low;
    }
  }
  if (m->ancestor != m->visit) {
    return;
  }
  SourceModule *first = m;
  for (SourceModule *p = *stack; p != m; p = p->stack_next) {
    if (p->index < first->index) {
      first = p;
    }
  }
  int cyclic = *stack != m;
  for (ModuleImport *edge = m->imports; !cyclic && edge; edge = edge->next) {
    cyclic = edge->target == m;
  }
  while (*stack) {
    SourceModule *p = *stack;
    *stack = p->stack_next;
    p->ancestor = 0;
    p->cycle = cyclic ? first : NULL;
    if (p == m) {
      break;
    }
  }
}

static int awaits(const Node *n) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  if (n->kind == N_AWAIT || (n->kind == N_FOR_OF && (n->flags & F_ASYNC)) ||
      awaits(n->a) || awaits(n->b) || awaits(n->c) || awaits(n->d)) {
    return 1;
  }
  for (const Node *item = n->items; item; item = item->next) {
    if (awaits(item)) {
      return 1;
    }
  }
  return 0;
}

/* A module with a top-level await makes the ones that import it wait too. */
static void mark_waiting(Frontend *f) {
  for (SourceModule *m = f->modules; m; m = m->next) {
    m->has_tla = !m->script && m->index >= 0 && m->tree && awaits(m->tree);
    m->waits = m->has_tla;
  }
  for (int again = 1; again;) {
    again = 0;
    for (SourceModule *m = f->modules; m; m = m->next) {
      for (ModuleImport *e = m->imports; !m->script && e; e = e->next) {
        if (!m->waits && e->target->waits) {
          again = m->waits = 1;
        }
        /* Dynamic requests start separate graphs. Propagate link errors
         * across all static edges, including deferred ones, before pruning. */
        if (!m->missing_request && e->target->missing_request) {
          m->missing_request = e->target->missing_request;
          m->link_error = e->target->link_error;
          again = 1;
        }
      }
    }
  }
}

static void mark_evaluation(SourceModule *module, int eager) {
  /* C units can have a synthetic import tree for compatibility libraries.
   * Their initializer owns the globals and never creates a script evaluator. */
  if (module->c99 || module->eager || (!eager && module->deferred)) {
    return;
  }
  module->eager = eager;
  module->deferred = !eager;
  for (ModuleImport *edge = module->imports; edge; edge = edge->next) {
    if (!edge->mixed || edge->target->waits) {
      mark_evaluation(edge->target, eager);
    }
  }
}

/* A deferred edge starts only the transitive modules with top-level await.
 * Keep their order at the original request site. The synchronous ancestors
 * run on the first namespace access, after those awaits have completed. */
static void gather_async(Frontend *f, SourceModule *module, ModuleImport ***tail,
                         unsigned visit) {
  if (module->visit == visit || module->c99) {
    return;
  }
  module->visit = visit;
  if (module->has_tla) {
    ModuleImport *edge = source_alloc(&f->arena, sizeof *edge);
    edge->target = module;
    **tail = edge;
    *tail = &edge->next;
    return;
  }
  module->sync_evaluation = 1;
  for (ModuleImport *e = module->imports; e; e = e->next) {
    if (!e->mixed || e->target->waits) {
      gather_async(f, e->target, tail, visit);
    }
  }
}

static void deferred_dependencies(Frontend *f) {
  unsigned visit = 0;
  /* Gather before replacing any edge, including cycles and dynamic-only
   * targets. A dynamic request starts its list when the expression runs. */
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->defer_target) {
      ModuleImport **end = &m->defer_waits;
      gather_async(f, m, &end, ++visit);
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    m->visit = 0;
    ModuleImport **tail = &m->imports;
    while (*tail) {
      ModuleImport *edge = *tail;
      if (!edge->defer) {
        tail = &edge->next;
        continue;
      }
      for (ModuleImport *e = edge->target->defer_waits; e; e = e->next) {
        *tail = source_alloc(&f->arena, sizeof **tail);
        (*tail)->target = e->target;
        tail = &(*tail)->next;
      }
      *tail = edge->next;
    }
  }
}

/* The function that the declaration DECL alone gives a name. */
static Node *declared_function(Node *decl) {
  if (decl->kind == N_BIND && (decl->flags & F_CONST) && decl->a->kind == N_NAME) {
    decl = decl->b;
  }
  return decl && decl->kind == N_FUNCTION && !(decl->flags & F_CLASS) ? decl : NULL;
}

/* Notes in read_early the first position in M at which code can read each variable of
 * the module. The body of a function that a declaration names runs from the first
 * position that reads this name: FROM is that position, or SIZE_MAX for other code. */
static int first_reads(SourceModule *m, Node *n, size_t from) {
  int changed = 0;
  for (; n; n = n->next) {
    Symbol *named = n->kind == N_FUNCTION                       ? n->symbol
                    : n->kind == N_BIND && n->a->kind == N_NAME ? n->a->symbol
                                                                : NULL;
    Node *fn = named && named->module == m && named->declaration == n
                   ? declared_function(n)
                   : NULL;
    if (fn) {
      if (named->read_early) {
        changed |= first_reads(m, fn->a, named->read_early - 1) |
                   first_reads(m, fn->items, named->read_early - 1);
      }
      continue;
    }
    Symbol *s = n->kind == N_NAME && n->symbol ? frontend_resolve(n->symbol) : NULL;
    size_t at = from == SIZE_MAX ? n->start : from;
    if (s && s->module == m && s->declaration && n != s->declaration->a &&
        (!s->read_early || at + 1 < s->read_early)) {
      s->read_early = at + 1;
      changed = 1;
    }
    changed |= first_reads(m, n->a, from) | first_reads(m, n->b, from) |
               first_reads(m, n->c, from) | first_reads(m, n->d, from) |
               first_reads(m, n->items, from);
  }
  return changed;
}

/* Whether code can read the variable S before its declaration gives it a value. */
static int reads_before_declaration(const Symbol *s) {
  const Node *decl = s->declaration;
  size_t end = decl->b && decl->b->end > decl->end ? decl->b->end : decl->end;
  return s->read_early && s->read_early <= (end > decl->start ? end : decl->start);
}

#ifndef ZIRAN_WITHOUT_TYPESCRIPT
#include "jsx_declarations.h"
#endif

static void link_javascript(Frontend *f) {
#ifndef ZIRAN_WITHOUT_TYPESCRIPT
  jsx_project_declarations(f);
#endif
  mark_waiting(f);
  Node *missing = f->entry->missing_request;
  if (missing && f->entry->link_error) {
    source_error(missing->source, missing->start, "%s", f->entry->link_error);
  }
  if (missing) {
    source_error(missing->source, missing->start,
                 "module or resource does not exist: %s", missing->text);
  }
  /* A waiting entry and what it imports run when the program starts, in the order of
   * the imports, and not with the initializers. */
  int has_defer = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (f->computed_defer && m->tree && m->index >= 0 && !m->script &&
        frontend_javascript(m)) {
      m->defer_target = 1;
    }
    if (m->defer_target) {
      has_defer = 1;
      m->defer_slot = f->runtime->program.modules[m->index].slots++;
    }
  }
  /* The first request for a module can be deferred and a later one eager.
   * Evaluate this graph in request order, independently of image order. */
  if (has_defer) {
    deferred_dependencies(f);
  }
  mark_evaluation(f->entry, !f->entry->waits && !has_defer);
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->object_maker) {
      m->object_maker = ++f->runtime->program.modules[m->index].slots;
    }
    if (m->dynamic_target || m->namespace_used) {
      m->namespace_slot = f->runtime->program.modules[m->index].slots++;
    }
    if ((m->dynamic_target || m->linked_target || m->defer_target) && m->tree) {
      mark_evaluation(m, 0);
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->deferred) {
      if (has_defer) {
        m->sync_evaluation |= !m->waits;
        m->evaluating_slot = ++f->runtime->program.modules[m->index].slots;
      }
      m->evaluator = f->runtime->program.modules[m->index].slots++;
    }
  }
  SourceModule *stack = NULL;
  unsigned visit = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->index < 0 || !m->tree || !frontend_javascript(m)) {
      continue;
    }
    if (!m->visit) {
      javascript_cycles(m, &stack, &visit);
    }
    ZxModule *out = &f->runtime->program.modules[m->index];
    if (m->script) {
      m->evaluator = out->slots++;
    }
    if ((m->script || m->deferred) && m->cycle == m) {
      m->failure_slot = out->slots++;
      if (m->waits) {
        m->cycle_task = ++out->slots;
      }
    }
    if (!m->script && !m->cycle && javascript_namespace_source(m->path)) {
      while (first_reads(m, m->tree->items, SIZE_MAX)) {
      }
    }
    if (!m->script) {
      for (Symbol *s = m->scope->symbols; s; s = s->next) {
        Node *n = s->declaration;
        if (s->module == m && !s->is_type && !(n->flags & F_VAR) &&
            (m->cycle || reads_before_declaration(s)) &&
            (n->kind == N_BIND || n->kind == N_EXPORT)) {
          s->lexical_ready = out->slots++;
          m->reads_early = 1;
        }
      }
    }
  }
}

/* Whether code below N may replace a function of Math: it writes a member of
 * Math, or passes Math on. PARENT and OUTER are the nodes around N. */
static int changes_math(Node *n, Node *parent, Node *outer) {
  if (!n) {
    return 0;
  }
  Symbol *symbol = n->kind == N_NAME ? frontend_resolve(n->symbol) : NULL;
  if (symbol && symbol->builtin == -2 && !strcmp(symbol->name, "Math")) {
    if (!parent || parent->kind != N_GET || !outer) {
      return 1;
    }
    switch (outer->kind) {
    case N_CALL:
    case N_GET:
    case N_BIND:
    case N_EXPR:
    case N_RETURN:
    case N_CONDITIONAL:
      return 0;
    case N_BINARY:
      return outer->a == parent && parse_assignment_operator(outer->text);
    case N_UNARY:
      return !strcmp(outer->text, "delete") || !strcmp(outer->text, "++") ||
             !strcmp(outer->text, "--");
    default:
      return 1;
    }
  }
  if (changes_math(n->a, n, parent) || changes_math(n->b, n, parent) ||
      changes_math(n->c, n, parent) || changes_math(n->d, n, parent)) {
    return 1;
  }
  for (Node *item = n->items; item; item = item->next) {
    if (changes_math(item, n, parent)) {
      return 1;
    }
  }
  return 0;
}

/* The declared and inferred types say which operators need ECMAScript's rules. */
static void link_operator_rules(Frontend *f) {
  int math = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    math |= m->inlines_math;
    f->changes_math |= m->changes_math;
  }
  for (SourceModule *m = f->modules; math && m && !f->changes_math; m = m->next) {
    f->changes_math = (m->inlines_math || m->required_libraries[LIBRARY_MATH]) &&
                      changes_math(m->tree, NULL, NULL);
  }
  unsigned rules = frontend_operand_rules(f);
  for (SourceModule *m = f->modules; f->changes_math && m; m = m->next) {
    if (m->inlines_math && !m->javascript_math) {
      require_javascript_library(f, m, f->builtins, &m->javascript_math,
                                 "javascript/math");
    }
  }
  /* Where a static method of Object can be replaced or read as a value, every
   * module reads them at run time, and ziran/javascript/object-statics defines
   * them. */
  int replaceable = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    replaceable |= m->escapes_object_statics;
  }
  for (SourceModule *m = f->modules; replaceable && m; m = m->next) {
    if (m->reads_object_statics && !m->escapes_object_statics) {
      m->escapes_object_statics = 1;
      require_javascript_library(f, m, f->builtins, &m->javascript_object_statics,
                                 "javascript/object-statics");
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (m->console_text_only && !frontend_console_text_only(m)) {
      m->console_text_only = 0;
      /* This module's log, info and debug calls are the program's only uses of
       * console. */
      f->console_without_json = !frontend_console_json(m);
      require_javascript_library(f, m, f->builtins, &m->javascript_console,
                                 "javascript/console");
    }
  }
  static const char *const names[] = {"operands", "operators"};
  SourceModule **modules[] = {&f->operand_rules, &f->operator_rules};
  for (int i = 0; i < 2; i++) {
    if (!(rules & (1u << i))) {
      continue;
    }
    const char *root =
        f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
    if (!root || !*root) {
      source_error(&f->entry->source, 0, "ECMAScript operators require ZIRAN_ROOT");
    }
    char *path = source_alloc(&f->arena, strlen(root) + 64);
    sprintf(path, "%s/modules/javascript/%s.c", root, names[i]);
    *modules[i] = load_module(f, path, f->builtins, 1, NULL);
  }
}

static void check_trees(Frontend *f, const char *input) {
  CompilerProfile analysis;
  compiler_profile_enter(&analysis, "types.accessors", input);
  frontend_find_accessors(f);
  compiler_profile_leave(&analysis);
  for (ModuleEntry *e = f->import_cache->first_source; e; e = e->next_source) {
    SourceModule *m = &e->module;
    if (m->tree) {
      CompilerProfile checking;
      compiler_profile_enter(&checking, "frontend.check", m->path);
      frontend_check(f, m);
      compiler_profile_leave(&checking);
    }
  }
}

static void resolve_tree_libraries(Frontend *f, const char *input) {
  CompilerProfile analysis;
  compiler_profile_enter(&analysis, "types.held", input);
  frontend_held_types(f);
  compiler_profile_leave(&analysis);
  compiler_profile_enter(&analysis, "types.operators", input);
  link_operator_rules(f);
  compiler_profile_leave(&analysis);
}
