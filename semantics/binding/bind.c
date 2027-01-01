#include "../../core/language.h"
#include "tree_builtins.h"
#include "namespace.h"
#include "../../../ui/html/document.h"
#include "../../core/methods.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void bind_node(Frontend *, SourceModule *, Scope *, Node *);
static Symbol *find_name(Scope *, Node *);
static int eval_variable(Symbol *);

#include "bind_literal.h"

/* Base TypeScript constructors allocate their receiver before evaluating
 * parameter defaults. Derived constructors initialize it at super() instead. */
Node *parse_class_receiver(Node *factory) {
  if (!(factory->flags & F_CLASS) || !factory->a || factory->a->kind != N_BLOCK ||
      frontend_javascript_source(factory->source)) {
    return NULL;
  }
  Node *first = factory->a->items;
  Node *binding = first && first->kind == N_VARIABLES ? first->items : NULL;
  if (!binding || binding->next || binding->a->kind != N_NAME ||
      strcmp(binding->a->text, "this") || !binding->b || binding->b->kind != N_CAST ||
      !binding->b->a) {
    return NULL;
  }
  /* Base-class allocation precedes parameter defaults. Optimized instance
   * layouts and shared prototypes still allocate the same receiver here.
   * A derived constructor must wait for its explicit super call. */
  Node *value = binding->b->a;
  if (value->kind == N_CAST) {
    value = value->a;
  }
  if (value->kind != N_OBJECT &&
      !(value->kind == N_UNARY && !strcmp(value->text, "[[ClassInstance]]")) &&
      !(value->kind == N_CALL && value->a->kind == N_GET &&
        !strcmp(value->a->text, "create") && value->a->a->kind == N_NAME &&
        !strcmp(value->a->a->text, "Object"))) {
    return NULL;
  }
  return first;
}

/* Bind once before registering the module, so selected compatibility
 * dependencies keep their ordinary position before the importing module. */
static uint32_t module_slot(Frontend *f, SourceModule *m) {
  return m->index < 0 ? m->pending_slots++
                      : f->runtime->program.modules[m->index].slots++;
}

static void declare_global(Frontend *f, SourceModule *m, Symbol *s) {
  s->module = m;
  s->slot = module_slot(f, m);
}

void frontend_declare_default(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  n->symbol = frontend_declare(f, scope, "default", n, 0);
  declare_global(f, m, n->symbol);
}

const char *const frontend_console_names[CONSOLE_METHODS] = {
    "log",    "info",    "debug",          "warn",       "error",
    "assert", "clear",   "count",          "countReset", "dir",
    "dirxml", "group",   "groupCollapsed", "groupEnd",   "table",
    "time",   "timeEnd", "timeLog",        "timeStamp",  "trace"};

static int literal_member(Node *, const char *);

static int console_method(Node *member) {
  for (int i = 0; i < CONSOLE_METHODS; i++) {
    if (literal_member(member, frontend_console_names[i])) {
      return i;
    }
  }
  return -1;
}

/* A call of console.log, info or debug that names the method directly. After
 * the operand kinds are known, frontend_console_direct says whether it can
 * print by itself. */
int frontend_console_call(Node *call) {
  if (!call || call->kind != N_CALL || (call->flags & (F_CONSTRUCT | F_OPTIONAL))) {
    return 0;
  }
  for (Node *item = call->items; item; item = item->next) {
    if (item->flags & F_SPREAD) {
      return 0;
    }
  }
  Node *member = frontend_reference(call->a);
  int method = console_method(member);
  if ((method != CONSOLE_LOG && method != CONSOLE_INFO && method != CONSOLE_DEBUG) ||
      (member->flags & F_OPTIONAL)) {
    return 0;
  }
  Node *base = frontend_reference(member->a);
  Symbol *s = base && base->kind == N_NAME ? frontend_resolve(base->symbol) : NULL;
  return s && s->builtin == -2 && !strcmp(s->name, "console");
}

/* A computed key or reflection can reach any method of the wrapper and
 * function prototypes. Lowering keeps each installer only where a computed
 * key may name one of its methods; reflection keeps all of them. */
static void reach_prototype_methods(SourceModule *m, int reflects) {
  m->required_libraries[LIBRARY_PRIMITIVE] = 1;
  m->required_libraries[LIBRARY_FUNCTION] |= 1;
  m->reflects_prototypes |= reflects;
}

/* What every script of a page has under NAME. */
static Node *realm_name(Node *at, Scope *scope, const char *name) {
  Node *n = source_node(at->source, N_NAME, at->start);
  n->text = name;
  n->scope = scope;
  n->symbol = frontend_find(scope, name, 0);
  return n;
}

/* The object that has the name AT, which a page's script does not declare: another
 * script can have declared it, or the page or a script can have given it to the window.
 */
static Node *script_owner(Node *at, Scope *scope) {
  /* No script can declare these. */
  static const char *const fixed[] = {"document", "import.meta", "location", "top",
                                      "window"};
  Node *window = realm_name(at, scope, "[[GlobalObject]]");
  for (size_t i = 0; i < sizeof fixed / sizeof *fixed; i++) {
    if (!strcmp(fixed[i], at->text)) {
      return window;
    }
  }
  if (at->text[0] == '[') {
    return window;
  }
  Node *owner = source_node(at->source, N_CONDITIONAL, at->start);
  Node *known = owner->a = source_node(at->source, N_BINARY, at->start);
  known->text = "in";
  known->a = source_node(at->source, N_STRING, at->start);
  known->a->text = at->text;
  known->a->text_length = strlen(at->text);
  known->b = realm_name(at, scope, "[[Names]]");
  owner->b = realm_name(at, scope, "[[Names]]");
  owner->c = window;
  owner->scope = known->scope = known->a->scope = scope;
  return owner;
}

/* The global object is a record, so these are names too. */
static int inherited_global(const char *name) {
  static const char *const names[] = {
      "hasOwnProperty", "isPrototypeOf", "propertyIsEnumerable",
      "toLocaleString", "toString",      "valueOf"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(name, names[i])) {
      return 1;
    }
  }
  return 0;
}

static int prototype_method_name(const char *name) {
  static const char *const names[] = {
      "hasOwnProperty", "isPrototypeOf", "propertyIsEnumerable", "toLocaleString",
      "toString",       "valueOf",       "description",          "call",
      "apply",          "bind"};
  for (size_t i = 0; name && i < sizeof names / sizeof *names; i++) {
    if (!strcmp(name, names[i])) {
      return 1;
    }
  }
  return 0;
}

/* The Boolean, Symbol, BigInt or Object function used other than as a
 * callee or a static member's base, so code can make wrapper objects with it
 * or read the Symbol function's own properties. */
/* A read of an export needs no object. Another use of the name N of a module needs it,
 * as does a function that can have it as `this`. */
static void note_module_object(SourceModule *m, Node *n, Node *parent, Node *outer) {
  Symbol *s = n->symbol ? frontend_resolve(n->symbol) : NULL;
  Node *object = s ? frontend_module_object(s->declaration) : NULL;
  if (!object) {
    return;
  }
  Node *alias = parent && parent->a == n ? frontend_module_member(parent) : NULL;
  if (alias && outer && outer->a == parent) {
    int called = outer->kind == N_CALL && !(outer->flags & F_CONSTRUCT);
    int written = outer->kind == N_BIND || outer->kind == N_POSTFIX ||
                  (outer->kind == N_UNARY &&
                   (!strcmp(outer->text, "++") || !strcmp(outer->text, "--") ||
                    !strcmp(outer->text, "delete"))) ||
                  (outer->kind == N_BINARY && parse_assignment_operator(outer->text));
    if (written ||
        (called && !frontend_ignores_receiver(frontend_resolve(alias->symbol)))) {
      alias = NULL;
    }
  }
  if (!alias) {
    frontend_use_module(m, object);
  }
}

static void note_prototype_escape(SourceModule *m, Node *n, Node *parent, Node *outer) {
  Symbol *s = n->symbol ? frontend_resolve(n->symbol) : NULL;
  if (!s || s->builtin == -1) {
    return;
  }
  int symbol = !strcmp(s->name, "Symbol");
  if (!symbol && strcmp(s->name, "Boolean") && strcmp(s->name, "BigInt") &&
      strcmp(s->name, "Object")) {
    return;
  }
  int object = !strcmp(s->name, "Object");
  int member = object && parent && parent->kind == N_GET && parent->a == n &&
               parent->text && strcmp(parent->text, "prototype");
  m->reads_object_statics |= member;
  if (member && language_reflects_prototypes(m) &&
      !(outer && outer->kind == N_CALL && outer->a == parent)) {
    /* A static method read other than to call it is a function value with its
     * name and length. */
    m->escapes_object_statics = 1;
  }
  if (parent && ((parent->kind == N_GET && parent->a == n) ||
                 (parent->kind == N_CALL && parent->a == n) ||
                 (parent->kind == N_BINARY && parent->b == n &&
                  !strcmp(parent->text, "instanceof")))) {
    return;
  }
  m->escapes_wrappers = 1;
  m->escapes_symbol |= symbol;
  m->escapes_big |= !strcmp(s->name, "BigInt");
  m->escapes_object_statics |= object;
  m->escapes_object |= object;
}

static unsigned object_part(const char *name) {
  static const struct {
    const char *name;
    unsigned part;
  } parts[] = {{"fromEntries", OBJECT_ENTRIES},
               {"is", OBJECT_SAME},
               {"hasOwn", OBJECT_OWN},
               {"groupBy", OBJECT_GROUP},
               {"getOwnPropertyDescriptors", OBJECT_DESCRIPTORS | OBJECT_ANY},
               {"defineProperties", OBJECT_DEFINE},
               {"seal", OBJECT_SEAL},
               {"isFrozen", OBJECT_CLOSED},
               {"isSealed", OBJECT_CLOSED},
               {"getOwnPropertyNames", OBJECT_NAMES | OBJECT_ANY},
               {"getOwnPropertySymbols", OBJECT_NAMES | OBJECT_ANY}};

  for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
    if (!strcmp(name, parts[i].name)) {
      return parts[i].part;
    }
  }
  return 0;
}

/* Prototype methods can be read through member expressions, destructuring,
 * membership tests and reflection. A successful numeric conversion can never
 * spell one of these property keys. */
static void require_object_key(SourceModule *m, const char *name, const Node *key) {
  if (key) {
    if (key->kind == N_NUMBER || (key->kind == N_UNARY && !strcmp(key->text, "+"))) {
      return;
    }
    if (key->kind != N_STRING) {
      m->required_libraries[LIBRARY_OBJECT] |= OBJECT_ACCESSORS;
      reach_prototype_methods(m, 0);
      return;
    }
    name = key->text;
  }
  if (name && (!strcmp(name, "valueOf") || !strcmp(name, "toString") ||
               !strcmp(name, "description") || !strcmp(name, "__proto__"))) {
    m->required_libraries[LIBRARY_PRIMITIVE] = 1;
  }
  if (name && (!strcmp(name, "call") || !strcmp(name, "apply") ||
               !strcmp(name, "bind") || !strcmp(name, "toString"))) {
    m->required_libraries[LIBRARY_FUNCTION] |=
        !strcmp(name, "call") || !strcmp(name, "bind") ? 1 | FUNCTION_RECEIVER : 1;
  }
  if (name) {
    m->required_libraries[LIBRARY_OBJECT] |= object_part(name) << OBJECT_NAMED;
  }
  if (name && (!strcmp(name, "constructor") || !strcmp(name, "__defineGetter__") ||
               !strcmp(name, "__defineSetter__") || !strcmp(name, "__lookupGetter__") ||
               !strcmp(name, "__lookupSetter__"))) {
    m->required_libraries[LIBRARY_OBJECT] |=
        !strcmp(name, "constructor") ? OBJECT_ANY : OBJECT_ACCESSORS;
  }
  if (name && (!strcmp(name, "toLocaleString") || !strcmp(name, "localeCompare") ||
               !strcmp(name, "normalize"))) {
    m->required_libraries[LIBRARY_LOCALE] = 1;
  }
  /* This method of a Date returns an object of the other class. */
  if (name && !strcmp(name, "toTemporalInstant")) {
    m->required_libraries[LIBRARY_TEMPORAL] = 1;
  }
}

/* The parts of the library that this use of Object reaches. The engine has the other
 * functions itself, and only some of those lead to a method of all objects. */
static unsigned object_parts(const Node *use) {
  static const char *const engine[] = {
      "assign",       "create", "defineProperty",    "entries",        "freeze",
      "isExtensible", "keys",   "preventExtensions", "setPrototypeOf", "values"};
  const char *name = use && use->kind == N_GET ? use->text : "";
  for (size_t i = 0; i < sizeof engine / sizeof *engine; i++) {
    if (!strcmp(name, engine[i])) {
      return 0;
    }
  }
  unsigned part = object_part(name);
  return part ? part : OBJECT_ANY;
}

/* Whether S names a part of a page, which a program without one lacks. */
int frontend_page_name(const Symbol *s) {
  static const char others[] =
      " eval import performance WebAssembly Temporal atob btoa fetch Reflect "
      "globalThis AbortSignal crypto structuredClone setTimeout clearTimeout "
      "setInterval clearInterval queueMicrotask navigator "
      "requestAnimationFrame Function cancelAnimationFrame AbortController "
      "BroadcastChannel Request Response Headers URL MessageChannel WebSocket Event "
      "MessageEvent CloseEvent CustomEvent EventTarget Blob FormData URLSearchParams "
      "TextEncoder TextDecoder escape unescape Crypto CryptoKey SubtleCrypto ";
  if (!s || (s->builtin != FRONTEND_WINDOW_MEMBER &&
             s->builtin != FRONTEND_WINDOW_CONSTRUCTOR &&
             (s->builtin != -2 || strcmp(s->name, "document")))) {
    return 0;
  }
  size_t length = strlen(s->name);
  for (const char *at = others; (at = strstr(at, s->name)); at += length) {
    if (at[-1] == ' ' && at[length] == ' ') {
      return 0;
    }
  }
  return 1;
}

static void note_page_name(Frontend *f, SourceModule *m, const Symbol *s, int asked) {
  if (!frontend_page_name(s)) {
    return;
  }
  if (asked && (!strcmp(s->name, "window") || !strcmp(s->name, "document") ||
                !strcmp(s->name, "self"))) {
    m->asks_page = 1;
  }
  struct PageName *at = m->page_names;
  while (at && strcmp(at->name, s->name)) {
    at = at->next;
  }
  if (!at) {
    at = source_alloc(&f->arena, sizeof *at);
    *at = (struct PageName){.name = s->name, .next = m->page_names};
    m->page_names = at;
  }
  at->asked |= asked;
  at->used |= !asked;
}

static void require_namespace(SourceModule *m, Symbol *symbol, Node *parent,
                              Node *outer) {
  Symbol *resolved = frontend_resolve(symbol);
  if (resolved && resolved->builtin == -2 &&
      (!strcmp(resolved->name, "isFinite") || !strcmp(resolved->name, "isNaN"))) {
    m->required_libraries[LIBRARY_PREDICATES] = 1;
  } else if (resolved && resolved->builtin == -2 && !strcmp(resolved->name, "Math")) {
    double constant;
    if (parent && parent->kind == N_GET && !(m->tree->flags & F_WEB_SCRIPT) &&
        (frontend_math_constant(parent, &constant) ||
         (outer && outer->a == parent && frontend_math_operation(outer)))) {
      m->inlines_math = 1;
    } else {
      m->required_libraries[LIBRARY_MATH] = 1;
      m->changes_math |= !parent;
    }
  } else if (resolved && resolved->builtin == -2 &&
             !strcmp(resolved->name, "console")) {
    m->required_libraries[LIBRARY_CONSOLE] = 1;
    if (parent && (parent->kind == N_GET ||
                   (parent->kind == N_INDEX && parent->b->kind == N_STRING))) {
      /* A missing literal key observes undefined without claiming any export. */
      int method = console_method(parent);
      if (method >= 0) {
        m->console_members |= 1u << method;
      }
      if (!frontend_console_call(outer)) {
        m->console_requires_object = 1;
      }
    } else {
      /* A first-class value or dynamic index exposes the declared interface. */
      m->console_members = (1u << CONSOLE_METHODS) - 1;
      m->console_requires_object = 1;
    }
  } else if (resolved && resolved->builtin == -2 && !strcmp(resolved->name, "Object")) {
    m->required_libraries[LIBRARY_OBJECT] |= object_parts(parent);
    /* Object(value) makes wrapper objects, and these members list the
     * non-enumerable methods of a prototype. Other members never reach them. */
    if (!parent || parent->kind != N_GET || !strcmp(parent->text, "getPrototypeOf") ||
        !strncmp(parent->text, "getOwnProperty", 14)) {
      reach_prototype_methods(m, 1);
    }
  } else if (resolved && resolved->builtin == -2 &&
             (!strcmp(resolved->name, "JSON") ||
              !strcmp(resolved->name, "parseJson"))) {
    m->required_libraries[LIBRARY_JSON] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_WINDOW_MEMBER &&
             !strcmp(resolved->name, "Reflect")) {
    if (python_receiver_call(m, parent, outer)) {
      return;
    }
    m->required_libraries[LIBRARY_REFLECT] = 1;
    /* An escaped Reflect namespace can inspect all inherited properties. */
    if (!parent || parent->kind != N_GET || !outer || outer->kind != N_CALL ||
        outer->a != parent) {
      m->required_libraries[LIBRARY_OBJECT] |= OBJECT_ANY;
      reach_prototype_methods(m, 1);
    } else if (!strcmp(parent->text, "get") || !strcmp(parent->text, "has") ||
               !strcmp(parent->text, "getOwnPropertyDescriptor")) {
      require_object_key(m, NULL, outer->items ? outer->items->next : NULL);
    } else if (!strcmp(parent->text, "ownKeys")) {
      m->required_libraries[LIBRARY_OBJECT] |= OBJECT_ANY;
      reach_prototype_methods(m, 1);
    }
  } else if (resolved && resolved->builtin == -2 && !strcmp(resolved->name, "Proxy")) {
    m->required_libraries[LIBRARY_PROXY] |= PROXY_ALL;
  } else if (resolved && resolved->builtin == -2 &&
             !strcmp(resolved->name, "Promise")) {
    m->required_libraries[LIBRARY_PROMISE] = 1;
  } else if (resolved && resolved->builtin == -2 &&
             !strcmp(resolved->name, "Iterator")) {
    /* "#open" and "#call" are the engine's own functions, for generated code. */
    m->required_libraries[LIBRARY_ITERATOR] |=
        !parent ||
        (!literal_member(parent, "#open") && !literal_member(parent, "#call"));
  } else if (resolved &&
             ((resolved->builtin == ZX_BUILTIN_BOOLEAN &&
               !strcmp(resolved->name, "Boolean")) ||
              (resolved->builtin == -2 && (!strcmp(resolved->name, "Symbol") ||
                                           !strcmp(resolved->name, "BigInt"))))) {
    m->required_libraries[LIBRARY_PRIMITIVE] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_DISPOSABLE_STACK) {
    m->required_libraries[LIBRARY_DISPOSABLE] = 1;
    m->iterators |= ITERATOR_METHODS;
  } else if (resolved && resolved->builtin == FRONTEND_ASYNC_DISPOSABLE_STACK) {
    m->required_libraries[LIBRARY_PROMISE] =
        m->required_libraries[LIBRARY_ASYNC_DISPOSABLE] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_REGEXP) {
    m->required_libraries[LIBRARY_REGEXP] = 1;
    m->changes_regexp |=
        !parent || parent->kind != N_CALL || !(parent->flags & F_CONSTRUCT);
  } else if (resolved && resolved->builtin == -2 && !strcmp(resolved->name, "Date")) {
    /* Direct Date.now() uses the clock operation. A method value needs its
     * identity and descriptors from the Date adapter. */
    m->required_libraries[LIBRARY_DATE] |= !parent || parent->kind != N_GET ||
                                           strcmp(parent->text, "now") || !outer ||
                                           outer->kind != N_CALL || outer->a != parent;
  } else if (resolved && resolved->builtin == FRONTEND_WINDOW_MEMBER &&
             !strcmp(resolved->name, "Temporal")) {
    m->required_libraries[LIBRARY_TEMPORAL] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_WINDOW_MEMBER &&
             !strcmp(resolved->name, "structuredClone")) {
    m->required_libraries[LIBRARY_CLONE] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_WINDOW_MEMBER &&
             (!strcmp(resolved->name, "escape") ||
              !strcmp(resolved->name, "unescape"))) {
    m->required_libraries[LIBRARY_ESCAPE] = 1;
  } else if (resolved && resolved->builtin == FRONTEND_WINDOW_CONSTRUCTOR &&
             (!strcmp(resolved->name, "TextEncoder") ||
              !strcmp(resolved->name, "TextDecoder"))) {
    m->required_libraries[LIBRARY_ENCODING] = 1;
  } else if (resolved && resolved->builtin == -2 &&
             !strcmp(resolved->name, "Atomics")) {
    m->needs_atomics_tag = 1;
  } else if (resolved && resolved->builtin == -2 && !strcmp(resolved->name, "Intl")) {
    m->required_libraries[LIBRARY_INTL] = 1;
  }
}

/* Whether this call can write a date for a certain locale or with options. The Date
 * library knows the common texts; others need the locale data. */
static int locale_date_call(Node *n) {
  static const char *const names[] = {"toLocaleString", "toLocaleDateString",
                                      "toLocaleTimeString"};
  const Node *locale = n->items;
  for (size_t i = 0; locale && i < sizeof names / sizeof *names; i++) {
    if (literal_member(n->a, names[i])) {
      return locale->next || locale->kind != N_STRING ||
             (strcmp(locale->text, "en-US") && strcmp(locale->text, "en-GB") &&
              strcmp(locale->text, "de-DE"));
    }
  }
  return 0;
}

/* Code that makes, awaits or looks at a promise without naming Promise. */
static int uses_promises(Node *n) {
  switch (n->kind) {
  case N_AWAIT:
    return 1;
  case N_FUNCTION:
  case N_FOR_OF:
    return (n->flags & F_ASYNC) != 0;
  case N_CALL:
    return n->a->kind == N_NAME && !strcmp(n->a->text, "import");
  case N_GET:
  case N_INDEX:
    return literal_member(n, "then") || literal_member(n, "catch") ||
           literal_member(n, "finally");
  default:
    return 0;
  }
}

#include "bind_iterators.h"

/* Every runner has a clock, performance.now and performance.timeOrigin. The rest of
 * performance belongs to a document, so another member takes it from the window. */
static void document_clock(Scope *scope, Node *clock) {
  if (clock->kind != N_NAME || strcmp(clock->text, "performance")) {
    return;
  }
  Symbol *global = frontend_resolve(frontend_find(scope, "performance", 0));
  Symbol *window = frontend_resolve(frontend_find(scope, "window", 0));
  if (global && global->builtin == FRONTEND_WINDOW_MEMBER && window &&
      window->builtin == FRONTEND_WINDOW_MEMBER) {
    Node *owner = source_node(clock->source, N_NAME, clock->start);
    owner->text = "window";
    clock->kind = N_GET;
    clock->a = owner;
  }
}

/* Whether SCOPE is in the script of an indirect eval, which is written as an arrow. */
static int global_script(Frontend *f, SourceModule *m, Scope *scope) {
  for (; scope && scope != m->scope; scope = scope->parent) {
    Node *fn = scope->owner;
    if (fn && fn->kind == N_FUNCTION && (fn->flags & F_ARROW) &&
        (scope->parent == f->builtins || scope->parent == m->scope->parent ||
         (scope->parent != m->scope && scope->parent->owner == m->tree &&
          scope->parent->parent == f->builtins))) {
      return 1;
    }
  }
  return 0;
}

/* An assignment to an undeclared name in sloppy code adds it to the global object. */
static void note_new_global(Frontend *f, SourceModule *m, Scope *scope, Node *target) {
  if (target->kind == N_ARRAY || target->kind == N_OBJECT) {
    for (Node *b = target->items; b; b = b->next) {
      if (b->kind == N_BIND) {
        note_new_global(f, m, scope, b->a);
      }
    }
    return;
  }
  size_t length = strlen(m->source.path);
  if (target->kind == N_NAME && frontend_javascript(m) && !m->script &&
      (target->source != &m->source || length < 4 ||
       strcmp(m->source.path + length - 4, ".mjs")) &&
      !find_name(scope, target)) {
    f->global_names = 1;
  }
}

/* The intrinsic property still resolves through the global binding. A local
 * name must not shadow globalThis.Math, Object, Reflect, Proxy, Promise, Iterator,
 * Date, Temporal, Intl or the disposable stacks, and a local globalThis must not select
 * the compatibility module. Resolve before web-script name rewriting.
 */
static int bind_global_namespace(Frontend *f, SourceModule *m, Scope *scope, Node *n,
                                 Node *parent, Node *outer) {
  Node *base = frontend_reference(n->a);
  const char *key =
      n->kind == N_GET ? n->text
      : n->b && n->b->kind == N_STRING && n->b->text_length == strlen(n->b->text)
          ? n->b->text
          : NULL;
  Symbol *global = base && base->kind == N_NAME
                       ? frontend_resolve(frontend_find(scope, base->text, 0))
                       : NULL;
  int window =
      global && (!strcmp(global->name, "window") || !strcmp(global->name, "self"));
  if (!global || global->builtin != FRONTEND_WINDOW_MEMBER || !key ||
      (strcmp(global->name, "globalThis") &&
       (!window || (strcmp(key, "Temporal") && strcmp(key, "structuredClone") &&
                    strcmp(key, "TextEncoder") && strcmp(key, "TextDecoder") &&
                    strcmp(key, "escape") && strcmp(key, "unescape")))) ||
      (strcmp(key, "Map") && strcmp(key, "Math") && strcmp(key, "Object") &&
       strcmp(key, "JSON") && strcmp(key, "console") && strcmp(key, "Reflect") &&
       strcmp(key, "Proxy") && strcmp(key, "Promise") &&
       strcmp(key, "DisposableStack") && strcmp(key, "AsyncDisposableStack") &&
       strcmp(key, "Iterator") && strcmp(key, "Date") && strcmp(key, "Temporal") &&
       strcmp(key, "Intl") && strcmp(key, "RegExp") && strcmp(key, "structuredClone") &&
       strcmp(key, "TextEncoder") && strcmp(key, "TextDecoder") &&
       strcmp(key, "escape") && strcmp(key, "unescape") &&
       ((strcmp(key, "Array") && strcmp(key, "Set")) || frontend_javascript(m)) &&
       (strcmp(key, "eval") || !frontend_javascript(m) || m->script))) {
    return 0;
  }
  n->kind = N_NAME;
  n->text = key;
  n->a = n->b = NULL;
  /* A module that first gives its types is bound again with its values. */
  n->flags |= F_INTRINSIC_OBJECT;
  n->symbol = frontend_find(f->builtins, key, 0);
  require_namespace(m, n->symbol, parent, outer);
  return 1;
}

/* A standalone JavaScript module can replace a writable global without
 * changing the compiler's intrinsic table. Keep those cells outside module
 * scope so imports and lexical declarations continue to shadow them. */
static Scope *script_globals(Frontend *f, SourceModule *m) {
  if (m->scope->parent == f->builtins) {
    m->scope->parent = frontend_scope(f, f->builtins, m->tree);
  }
  return m->scope->parent;
}

static void writable_global(Frontend *f, SourceModule *m, Scope *scope, Node *target) {
  /* A modified namespace must subsequently use live property lookups,
   * including through closures compiled before the mutation. */
  int member = target->kind == N_GET || target->kind == N_INDEX;
  if (member) {
    target = target->a;
    if (target->kind != N_NAME ||
        (strcmp(target->text, "Math") && strcmp(target->text, "JSON"))) {
      return;
    }
  }
  if (target->kind != N_NAME || m->script || !frontend_javascript(m)) {
    return;
  }
  Symbol *original = frontend_find(scope, target->text, 0);
  if (!original || original->scope != f->builtins) {
    return;
  }
  require_namespace(m, original, NULL, NULL);
  Node *value = source_node(target->source, N_NAME, target->start);
  value->text = target->text;
  value->symbol = original;
  value->scope = f->builtins;
  if (frontend_builtin(value) < 0 && !member && strcmp(target->text, "Math") &&
      strcmp(target->text, "JSON")) {
    return;
  }
  Node *decl = source_node(target->source, N_BIND, target->start);
  decl->b = value;
  decl->scope = script_globals(f, m);
  Symbol *cell = frontend_declare(f, decl->scope, target->text, decl, 0);
  cell->type = frontend_primitive(f, TYPE_ANY);
  declare_global(f, m, cell);
}

/* An assignment to a name of a window that Ziran has no value for sets a property of
 * the global object, which need not be a window. */
static void assigned_global(Frontend *f, SourceModule *m, Scope *scope, Node *target) {
  /* A write through globalThis belongs to the outer cell even if a local
   * declaration shadows the bare name. Bind reads through that cell too. */
  if (frontend_javascript(m) && !m->script &&
      (literal_member(target, "Map") || literal_member(target, "Date") ||
       literal_member(target, "Math") || literal_member(target, "JSON"))) {
    Node *base = frontend_reference(target->a);
    if (base && base->kind == N_NAME && !strcmp(base->text, "globalThis") &&
        frontend_find(scope, base->text, 0) ==
            frontend_find(f->builtins, base->text, 0)) {
      Node name = {.kind = N_NAME,
                   .source = target->source,
                   .start = target->start,
                   .text = target->kind == N_GET ? target->text : target->b->text};
      writable_global(f, m, script_globals(f, m), &name);
      return;
    }
  }
  writable_global(f, m, scope, target);
  Symbol *s = target->kind == N_NAME && !m->script && frontend_javascript(m)
                  ? frontend_find(scope, target->text, 0)
                  : NULL;
  if (!s || s->scope != f->builtins || s->builtin != FRONTEND_WINDOW_MEMBER ||
      !strcmp(s->name, "globalThis")) {
    return;
  }
  Scope *globals = script_globals(f, m);
  Symbol *old = frontend_find(globals, target->text, 0);
  if (old && old->scope == globals) {
    return;
  }
  Node *decl = source_node(target->source, N_VARIABLES, target->start);
  Node *holder = source_node(target->source, N_NAME, target->start);
  holder->text = "globalThis";
  holder->scope = f->builtins;
  holder->symbol = frontend_find(f->builtins, "globalThis", 0);
  Symbol *cell = frontend_declare(f, globals, target->text, decl, 0);
  declare_global(f, m, cell);
  cell->type = frontend_primitive(f, TYPE_ANY);
  cell->holder = holder;
}

/* The script of a direct eval has its own symbols for the variables of the script. */
static Node *holder_of(Node *name) {
  return name->symbol ? frontend_resolve(name->symbol)->holder : NULL;
}

/* Functions bound before a write (or a script declaration) must read the
 * same global cell as the code which runs after it. */
static void resolve_globals(Node *n, Scope *globals) {
  if (!n) {
    return;
  }
  /* An indirect eval that has its scripts runs before they can replace eval. */
  int scripts = n->items && !strcmp(n->text ? n->text : "", "eval");
  if (n->kind == N_NAME && !scripts &&
      (!n->symbol || n->symbol->scope == globals->parent)) {
    Symbol *cell = frontend_find(globals, n->text, 0);
    if (cell && cell->scope == globals) {
      n->symbol = cell;
    }
  }
  if (n->kind == N_NAME && holder_of(n)) {
    n->a = holder_of(n); /* A name without a symbol is a property of this. */
    n->symbol = NULL;
    return;
  }
  resolve_globals(n->a, globals);
  resolve_globals(n->b, globals);
  resolve_globals(n->c, globals);
  resolve_globals(n->d, globals);
  for (Node *item = n->items; item; item = item->next) {
    resolve_globals(item, globals);
  }
}

/* Indirect eval calls can pass through a const binding or a property of a
 * const object. Record the available script bodies on the original eval
 * value, leaving the actual property lookup and call intact at run time. */
static int runs_scripts(Symbol *s) {
  return s && (s->builtin == FRONTEND_RUN_SCRIPT ||
               (s->builtin == FRONTEND_WINDOW_MEMBER && !strcmp(s->name, "eval")));
}

static Node *eval_reference(Node *target) {
  Node *value = NULL;
  Symbol *called = target->kind == N_NAME ? frontend_resolve(target->symbol) : NULL;
  if (called && called->builtin == FRONTEND_RUN_SCRIPT) {
    return target;
  }
  if (target->kind == N_BINARY && !strcmp(target->text, ",")) {
    /* The comma operator strips the reference, making eval indirect. */
    value = target->b;
  } else {
    Node *name = target;
    const char *key = NULL;
    if (target->kind == N_GET ||
        (target->kind == N_INDEX && target->b->kind == N_STRING &&
         target->b->text_length == strlen(target->b->text))) {
      name = target->a;
      key = target->kind == N_GET ? target->text : target->b->text;
    }
    if (name->kind != N_NAME || !name->symbol) {
      return NULL;
    }
    Node *decl = name->symbol->declaration;
    if (!decl || decl->kind != N_BIND || !(decl->flags & F_CONST) || !decl->b) {
      return NULL;
    }
    if (!key) {
      value = decl->b;
    } else if (decl->b->kind == N_OBJECT) {
      for (Node *prop = decl->b->items; prop; prop = prop->next) {
        if (!(prop->flags & F_SPREAD) && !prop->b && !strcmp(prop->text, key)) {
          value = prop->a;
        }
      }
    }
  }
  if (!value || value->kind != N_NAME) {
    return NULL;
  }
  return runs_scripts(frontend_resolve(value->symbol)) ? value : NULL;
}

#include "source_text.h"

static Node *literal_target(Node *, Node **);

const char frontend_script_holder[] = "[[global]]";
const char frontend_realm_holder[] = "[[realm]]";

/* A realm's global object starts with what the runner has. This script adds the rest.
 */
const char frontend_realm_names[] =
    "for (const [name, value] of Object.entries({AsyncDisposableStack, Atomics, Date, "
    "DisposableStack, Intl, Iterator, JSON, Promise, Proxy, Reflect, RegExp, Temporal, "
    "decodeURI, decodeURIComponent, encodeURI, encodeURIComponent, eval, isFinite, "
    "isNaN, parseFloat, parseInt}))\n"
    "  Object.defineProperty(globalThis, name, {value, writable: true, configurable: "
    "true});\n"
    "for (const [name, value] of Object.entries({Infinity, NaN, undefined}))\n"
    "  Object.defineProperty(globalThis, name, {value});\n";

/* The call of eval that compiles LITERAL for a new realm or for the scripts of M. */
static Node *add_script(Frontend *f, SourceModule *m, Node *call, Node *target,
                        Node *literal, int isolated, Scope *realm) {
  Node *body = source_node(call->source, N_CALL, call->start);
  body->a = source_node(call->source, N_NAME, call->start);
  body->a->text = "eval";
  body->items = literal;
  body->text = literal->text;
  body->text_length = literal->text_length;
  Scope *globals = realm ? realm : isolated ? f->builtins : script_globals(f, m);
  body->scope = globals;
  if (!bind_literal_call(f, m, globals, body, isolated)) {
    source_error(call->source, call->start, "cannot compile indirect eval source");
  }
  if (!(body->a->flags & F_STRICT_BODY)) { /* Whatever the mode of its caller. */
    body->a->flags |= F_DYNAMIC_FUNCTION;
  }
  body->next = target->items;
  target->items = body;
  return body;
}

static void bind_realm_names(Frontend *f, SourceModule *m, Node *target) {
  for (Node *body = target->items; body; body = body->next) {
    if (body->text == frontend_realm_names) {
      return;
    }
  }
  Node *names = source_node(target->source, N_STRING, target->start);
  names->text = frontend_realm_names;
  names->text_length = strlen(frontend_realm_names);
  add_script(f, m, target, target, names, 1, NULL);
}

/* All references, including aliases, see the same factory. Only a use of the
 * intrinsic needs its initialization script and the libraries named there. */
static Symbol *realm_binding(Frontend *f, SourceModule *m, Node *at) {
  Scope *globals = script_globals(f, m);
  const char *name = "[[createRealm]]";
  Symbol *cell = frontend_find(globals, name, 0);
  if (!cell) {
    Node *decl = source_node(at->source, N_BIND, at->start);
    decl->scope = globals;
    Node *factory = decl->b = source_node(at->source, N_NAME, at->start);
    factory->scope = f->builtins;
    factory->symbol = frontend_resolve(at->symbol);
    factory->text = factory->symbol->name;
    bind_realm_names(f, m, factory);
    cell = frontend_declare(f, globals, name, decl, 0);
    declare_global(f, m, cell);
    cell->type = frontend_primitive(f, TYPE_ANY);
  }
  return cell;
}

/* Whether SCOPE belongs to sloppy code. Only the text of a script can have it. */
static int sloppy_scope(SourceModule *m, Scope *scope) {
  for (; scope; scope = scope->parent) {
    if (scope == m->scope || (scope->owner && (scope->owner->flags & F_STRICT_BODY) &&
                              scope->owner->kind == N_FUNCTION)) {
      return 0;
    }
  }
  return frontend_javascript(m) && !m->script && !(m->tree->flags & F_WEB_SCRIPT);
}

/* Lets the arguments object of a sloppy function with plain parameters read and write
 * them: LINKS of its symbol is a list with [() => a, (v) => { a = v }] for each. */
static void link_arguments(Frontend *f, SourceModule *m, Scope *scope, Symbol *s) {
  Node *fn = scope->owner;
  size_t size = 3;
  for (Node *p = fn->items; p; p = p->next) {
    if (p->a->kind != N_NAME || p->b || (p->flags & F_REST)) {
      return;
    }
    size += 2 * strlen(p->a->text) + 32;
  }
  char *text = source_alloc(&f->arena, size), *end = text;
  end += snprintf(end, size, "[");
  for (Node *p = fn->items; p; p = p->next) {
    const char *name = p->a->text, *value = strcmp(name, "$") ? "$" : "_";
    if (strcmp(name, "this") && strncmp(name, "[[", 2)) {
      end += snprintf(end, size - (size_t)(end - text), "[()=>%s,(%s)=>{%s=%s}],", name,
                      value, name, value);
    } else if (strcmp(name, "this")) {
      end += snprintf(end, size - (size_t)(end - text), "0,");
    }
  }
  snprintf(end, size - (size_t)(end - text), "]");
  Node *literal = source_node(fn->source, N_STRING, fn->start);
  literal->text = text;
  literal->text_length = strlen(text);
  Node *script = literal_script(literal, literal, 0);
  if (script) {
    s->links = script->a->items->a;
    bind_node(f, m, scope, s->links);
  }
}

/* The object that has the variables of scripts. The module makes it first. */
static Node *script_holder(Frontend *f, SourceModule *m, Node *at) {
  Scope *globals = script_globals(f, m);
  Symbol *cell = frontend_find(globals, frontend_script_holder, 0);
  if (!cell) {
    Node *decl = source_node(at->source, N_BIND, at->start);
    decl->scope = globals;
    decl->b = source_node(at->source, N_NAME, at->start);
    decl->b->text = "globalThis";
    decl->b->scope = f->builtins;
    decl->b->symbol = frontend_find(f->builtins, "globalThis", 0);
    cell = frontend_declare(f, globals, frontend_script_holder, decl, 0);
    declare_global(f, m, cell);
    cell->type = frontend_primitive(f, TYPE_ANY);
  }
  Node *name = source_node(at->source, N_NAME, at->start);
  name->text = cell->name;
  name->scope = globals;
  name->symbol = cell;
  return name;
}

/* The eval that VALUE holds, as far as its first value tells: the name of the program's
 * own or the member of a realm. */
static Node *eval_value(Node *value) {
  for (int depth = 0; value && depth < 8; depth++) {
    if (literal_member(value, "eval")) {
      return value;
    }
    if (value->kind != N_NAME || !value->symbol) {
      return NULL;
    }
    Symbol *s = frontend_resolve(value->symbol);
    if (s && (s->builtin == FRONTEND_WINDOW_MEMBER || runs_scripts(s))) {
      return runs_scripts(s) ? value : NULL;
    }
    value = first_value(value, NULL);
  }
  return NULL;
}

/* Keeps CALL if it calls or gives a value that can be an eval. */
static void keep_eval(Frontend *f, Node *call) {
  Node *callee = call->a, *text = call->items;
  Symbol *s = callee->kind == N_NAME ? frontend_resolve(callee->symbol) : NULL;
  Node *decl = s ? s->declaration : NULL;
  int variable = decl && (decl->kind == N_BIND || decl->kind == N_PARAM);
  if (text && !text->next && !eval_reference(callee) &&
      (variable || literal_member(callee, "eval"))) {
    keep_call(&f->eval_calls, call);
  }
  for (Node *arg = text; arg; arg = arg->next) {
    if (called_function(call) && eval_value(arg)) {
      keep_call(&f->eval_gifts, call);
    }
  }
}

static void bind_indirect_eval(Frontend *f, SourceModule *m, Node *call, Node *known,
                               Node *passed) {
  Node *target = passed ? passed : eval_reference(call->a);
  int isolated = 0;
  if (!target && literal_member(call->a, "evaluate")) {
    Node *creation = literal_target(call->a->a, NULL);
    if (creation && creation->kind == N_CALL && (creation->flags & F_CONSTRUCT) &&
        creation->a->kind == N_NAME) {
      Symbol *s = frontend_resolve(creation->a->symbol);
      if (s && s->builtin == -2 && !strcmp(s->name, "ShadowRealm")) {
        target = creation->a;
        isolated = 1;
      }
    }
  }
  if (!target) {
    return;
  }
  Node *literal = guess_script(call->items, known);
  if (!literal) {
    if (!known) {
      keep_call(&f->unknown_sources, call);
    }
    return;
  }
  size_t length = literal->text_length;
  const char *text = literal->text;
  for (Node *body = target->items; body; body = body->next) {
    if (body->text_length == length && !memcmp(body->text, text, length)) {
      return;
    }
  }
  Node *body = add_script(f, m, call, target, literal, isolated, NULL);
  if (isolated) {
    if (strstr(text, "this") || strstr(text, "This")) {
      bind_realm_names(f, m, target);
    }
    return;
  }
  Symbol *runner = target->kind == N_NAME ? frontend_resolve(target->symbol) : NULL;
  int script = runner && runner->builtin == FRONTEND_RUN_SCRIPT;
  if ((body->a->flags & F_STRICT_BODY) && !script) {
    return; /* Its variables are its own. */
  }
  Scope *globals = body->scope;
  /* Reuse the literal binder's duplicate declaration and hoisting rules,
   * but publish var/function declarations in the script environment. Each
   * script retains its own lexical bindings and declaration order. */
  for (Symbol *s = body->a->scope->symbols; s; s = s->next) {
    if (s->is_type || eval_variable(s) || !strncmp(s->name, "[[", 2) ||
        (s->declaration->kind != N_FUNCTION && !(s->declaration->flags & F_VAR))) {
      continue;
    }
    /* A built-in function of the same name is the value until the script runs. */
    Node *name = source_node(call->source, N_NAME, call->start);
    name->text = s->name;
    writable_global(f, m, globals, name);
    Symbol *cell = frontend_find(globals, s->name, 0);
    if (!cell || cell->scope != globals) {
      cell = frontend_declare(f, globals, s->name, s->declaration, 0);
      declare_global(f, m, cell);
      cell->type = frontend_primitive(f, TYPE_ANY);
      if (frontend_find(f->builtins, s->name, 0)) {
        /* A window has a member of this name, often one that nothing can replace. */
        cell->lexical_ready = module_slot(f, m);
      } else {
        cell->holder = script_holder(f, m, call);
      }
    }
    s->holder = cell->holder;
    if (!s->holder) {
      s->judge = script_holder(f, m, call);
    }
    s->permanent = script;
    s->module = m;
    s->slot = cell->slot;
    s->lexical_ready = cell->lexical_ready;
  }
}

/* The names that a script does not declare are properties of HOLDER. */
static void hold_names(Node *n, Node *holder) {
  if (!n) {
    return;
  }
  if (n->kind == N_NAME) {
    if (holder_of(n)) {
      n->a = holder_of(n);
      n->symbol = NULL;
    } else if (!n->symbol && strncmp(n->text, "[[", 2)) {
      n->a = holder;
    }
    return;
  }
  hold_names(n->a, holder);
  hold_names(n->b, holder);
  hold_names(n->c, holder);
  hold_names(n->d, holder);
  for (Node *item = n->items; item; item = item->next) {
    hold_names(item, holder);
  }
}

/* The value that the script of the names gives to the eval of a realm. */
static Node *realm_eval(Node *n) {
  if (!n || (n->kind == N_NAME && !strcmp(n->text, "eval"))) {
    return n;
  }
  Node *parts[] = {n->a, n->b, n->c, n->d}, *found = NULL;
  for (size_t i = 0; i < sizeof parts / sizeof *parts && !found; i++) {
    found = realm_eval(parts[i]);
  }
  for (Node *item = n->items; item && !found; item = item->next) {
    found = realm_eval(item);
  }
  return found;
}

/* Compiles the text of CALL for EVAL, the eval of a realm whose global object is
 * HOLDER.
 */
static void bind_realm_script(Frontend *f, SourceModule *m, Node *call, Node *known,
                              Node *eval, Node *holder) {
  Node *text = guess_script(call->items, known);
  Node *old = text ? eval->items : NULL;
  while (old && (old->text_length != text->text_length ||
                 memcmp(old->text, text->text, text->text_length))) {
    old = old->next;
  }
  if (!text || old) {
    return;
  }
  Node *body = add_script(f, m, call, eval, text, 0, holder->scope);
  if (body->a->kind != N_FUNCTION) {
    return; /* A syntax error. */
  }
  for (Symbol *s = body->a->scope->symbols; s; s = s->next) {
    if ((body->a->flags & F_STRICT_BODY) || s->is_type || eval_variable(s) ||
        !strncmp(s->name, "[[", 2) ||
        (s->declaration->kind != N_FUNCTION && !(s->declaration->flags & F_VAR))) {
      continue;
    }
    s->holder = holder;
    s->module = m;
    s->slot = module_slot(f, m);
  }
  hold_names(body->a->a, holder);
}

/* Compile the texts that calls such as realm.eval("x = 1") can give to the realms that
 * createRealm makes. Their variables are properties of the global object of the realm.
 */
static Node *bind_realm_scripts(Frontend *f, SourceModule *m) {
  SourceCall *calls = f->eval_calls;
  f->eval_calls = NULL;
  Symbol *cell = frontend_find(script_globals(f, m), "[[createRealm]]", 0);
  if (!calls || !cell) {
    f->eval_gifts = NULL;
    return NULL;
  }
  Node *factory = cell->declaration->b;
  Scope *realm = frontend_scope(f, f->builtins, m->tree);
  /* A variable of the function that makes a realm, which its scripts capture. */
  Node *holder = source_node(factory->source, N_NAME, factory->start);
  holder->text = frontend_realm_holder;
  holder->scope = realm;
  Node *made = source_node(factory->source, N_BIND, factory->start);
  made->a = holder;
  holder->symbol = frontend_declare(f, realm, "globalThis", made, 0);
  holder->symbol->type = frontend_primitive(f, TYPE_ANY);
  factory->d = holder;
  Node *names = factory->items;
  while (names->text != frontend_realm_names) {
    names = names->next;
  }
  Node *eval = realm_eval(names->a->a);
  for (SourceCall *at = calls; at; at = at->next) {
    Node *value = at->value ? at->value : eval_value(at->call->a);
    if (value && value->kind != N_NAME) {
      bind_realm_script(f, m, at->call, NULL, eval, holder);
    }
    for (SourceCall *gift = value ? NULL : f->eval_gifts; gift; gift = gift->next) {
      value = eval_value(first_value(at->call->a, gift->call));
      if (value && value->kind != N_NAME) {
        bind_realm_script(f, m, at->call, gift->call, eval, holder);
      }
    }
  }
  f->eval_gifts = NULL;
  return eval;
}

/* Follow declaration initializers and forwarding calls, including super(). Limit
 * the walk because var initializers can form cycles. An arbitrary binding
 * called GeneratorFunction never by itself identifies an intrinsic. */
static Node *literal_target(Node *n, Node **callee) {
  for (int depth = 0; n && depth < 64; depth++) {
    if (n->kind == N_NAME && n->symbol && n->symbol->declaration) {
      Node *decl = n->symbol->declaration;
      if (decl->kind == N_BIND) {
        n = decl->b;
        continue;
      }
      if (decl->kind == N_FUNCTION && decl->symbol == n->symbol) {
        n = decl;
      }
    }
    Node *factory = n->kind == N_FUNCTION ? n : parse_class_factory(n);
    if (factory && factory->kind == N_FUNCTION && factory->d) {
      n = factory->d;
      if (callee) {
        *callee = n;
      }
      continue;
    }
    return n;
  }
  return NULL;
}

static int literal_member(Node *n, const char *name) {
  return n && ((n->kind == N_GET && !strcmp(n->text, name)) ||
               (n->kind == N_INDEX && n->b->kind == N_STRING &&
                n->b->text_length == strlen(name) && !strcmp(n->b->text, name)));
}

static Symbol *dynamic_binding(SourceModule *m, Node *target) {
  Node *value = literal_target(target, NULL);
  if (!literal_member(value, "constructor")) {
    return NULL;
  }
  Symbol *s = value->symbol;
  return s && s->scope == m->scope->parent && s->declaration &&
                 s->declaration->kind == N_GET &&
                 (s->declaration->flags & (F_GENERATOR | F_ASYNC))
             ? s
             : NULL;
}

static Symbol *constructor_binding(Frontend *f, SourceModule *m, Node *at,
                                   unsigned flags) {
  int async = flags & F_ASYNC;
  const char *name = flags & F_CONSTRUCT      ? "[[Function]]"
                     : !(flags & F_GENERATOR) ? "[[AsyncFunction]]"
                     : async                  ? "[[AsyncGeneratorFunction]]"
                                              : "[[GeneratorFunction]]";
  Scope *globals = script_globals(f, m);
  Symbol *s = frontend_find(globals, name, 0);
  if (!s) {
    Node *ctor = source_node(at->source, N_GET, at->start);
    ctor->text = flags & F_CONSTRUCT      ? "Function"
                 : !(flags & F_GENERATOR) ? "AsyncFunction"
                 : async                  ? "AsyncGeneratorFunction"
                                          : "GeneratorFunction";
    ctor->flags = flags;
    s = frontend_declare(f, globals, name, ctor, 0);
    declare_global(f, m, s);
    s->type = frontend_primitive(f, TYPE_ANY);
  }
  return s;
}

static void bind_dynamic_constructor(Frontend *f, SourceModule *m, Node *member) {
  Node *target = literal_target(member->a, NULL);
  if (literal_member(target, "prototype")) {
    /* A constructor reached again through its prototype has the same identity. */
    member->symbol = dynamic_binding(m, target->a);
    return;
  }
  if (target && target->kind == N_CALL &&
      frontend_builtin(target->a) == ZX_BUILTIN_GET_PROTOTYPE_OF && target->items) {
    target = literal_target(target->items, NULL);
  }
  if (!target || target->kind != N_FUNCTION ||
      !(target->flags & (F_GENERATOR | F_ASYNC))) {
    return;
  }
  unsigned flags = target->flags & (F_GENERATOR | F_ASYNC);
  /* Generator creation is synchronous. The resume body carries its async bit. */
  if (flags & F_GENERATOR) {
    flags |= target->a->flags & F_ASYNC;
  }
  member->symbol = constructor_binding(f, m, member, flags);
}

static void bind_constructor_candidate(Frontend *f, SourceModule *m, Node *call,
                                       Node *candidate, Node *known) {
  Node *callee = call->a;
  Node *target = literal_target(candidate, &callee);
  int ordinary = target && target->kind == N_NAME && target->symbol &&
                 target->symbol->builtin == FRONTEND_WINDOW_CONSTRUCTOR &&
                 !strcmp(target->text, "Function") && callee->kind == N_NAME;
  Symbol *binding = ordinary ? NULL : dynamic_binding(m, target);
  if (!ordinary && !binding) {
    return;
  }
  Node *entry = source_node(call->source, N_CALL, call->start);
  Node *body = NULL;
  for (Node *arg = call->items; arg; arg = arg->next) {
    Node *literal = guess_script(arg, known);
    if (!literal) {
      if (!known) {
        keep_call(&f->unknown_sources, call);
      }
      return;
    }
    parse_append(&entry->items, &body, literal);
  }
  if (ordinary) {
    /* Reuse direct Function parsing, including its global lexical scope.
     * Only replace the invocation if it still calls the intrinsic. */
    Node *source = source_node(call->source, N_CALL, call->start);
    source->a = target;
    source->items = entry->items;
    if (!bind_literal_call(f, m, f->builtins, source, 0)) {
      return;
    }
    entry->a = source;
    binding = constructor_binding(f, m, call, F_CONSTRUCT);
    callee->d = source_node(callee->source, N_NAME, callee->start);
    callee->d->text = binding->name;
    callee->d->symbol = binding;
  } else {
    entry->a = literal_script(entry, body, binding->declaration->flags);
    if (entry->a) {
      bind_node(f, m, m->scope->parent, entry->a);
    } else {
      entry->a = source_node(call->source, N_CALL, call->start);
      literal_syntax_error(f, m, entry->a);
    }
  }
  Node *ctor = binding->declaration;
  entry->next = ctor->items;
  ctor->items = entry;
}

static void bind_constructor_source(Frontend *f, SourceModule *m, Node *call,
                                    Node *known) {
  Node *callee = call->a;
  Symbol *s = callee->kind == N_NAME ? callee->symbol : NULL;
  Node *loop = s && s->scope ? s->scope->owner : NULL;
  if (loop && loop->kind == N_FOR_OF && loop->a->kind == N_VARIABLES &&
      loop->a->items == s->declaration && s->declaration->a->kind == N_NAME) {
    /* Compile each known intrinsic in a literal list. Iteration, lookup and
     * invocation still use the actual values, including any overrides. */
    Node *values = literal_target(loop->b, NULL);
    if (values && values->kind == N_ARRAY) {
      for (Node *item = values->items; item; item = item->next) {
        bind_constructor_candidate(f, m, call, item, known);
      }
    }
    return;
  }
  bind_constructor_candidate(f, m, call, callee, known);
}

static Node *bound_name(Node *pattern, const char *name) {
  if (pattern->kind == N_NAME) {
    return !strcmp(pattern->text, name) ? pattern : NULL;
  }
  for (Node *item = pattern->items; item; item = item->next) {
    Node *found = item->a ? bound_name(item->a, name) : NULL;
    if (found) {
      return found;
    }
  }
  return NULL;
}

static void duplicate_values(Node *first, Node *second) {
  source_diagnostic(first->source, first->name_start ? first->name_start : first->start,
                    "TS2300: Duplicate identifier '%s'.", first->text);
  source_diagnostic(second->source,
                    second->name_start ? second->name_start : second->start,
                    "TS2300: Duplicate identifier '%s'.", second->text);
}

/* Whether SCOPE is of a function with its own arguments object. */
static int names_arguments(const Scope *scope) {
  return scope->owner && scope->owner->kind == N_FUNCTION &&
         !(scope->owner->flags & F_ARROW);
}

static Symbol *declare_arguments(Frontend *f, SourceModule *m, Scope *scope) {
  Symbol *s = frontend_declare(f, scope, "arguments", scope->owner, 0);
  scope->arguments = s;
  s->type = frontend_arguments(f);
  m->required_libraries[LIBRARY_ARGUMENTS] = 1;
  if (sloppy_scope(m, scope)) {
    link_arguments(f, m, scope, s);
  }
  return s;
}

static void pattern(Frontend *f, SourceModule *m, Scope *scope, Node *p, Node *decl,
                    int global) {
  if (!p) {
    return;
  }
  p->scope = scope;
  if (p->kind == N_NAME) {
    Symbol *existing = frontend_find(scope, p->text, 0);
    if (existing && existing->scope == scope) {
      if (existing->declaration == decl && p->symbol == existing) {
        p->symbol = existing;
        return;
      }
      /* Ambient namespaces add members to an existing namespace or enum.
       * Both declarations refer to one value with the combined shape. */
      Node *previous = existing->declaration;
      if (previous != decl && previous->kind == N_BIND && decl->kind == N_BIND &&
          (previous->flags & decl->flags & F_AMBIENT) && previous->annotation &&
          decl->annotation && previous->annotation->kind == N_TYPE_OBJECT &&
          decl->annotation->kind == N_TYPE_OBJECT &&
          (previous->annotation->flags & (F_NAMESPACE | F_ENUM)) &&
          (decl->annotation->flags & F_NAMESPACE)) {
        Node **tail = &previous->annotation->items;
        while (*tail && *tail != decl->annotation->items) {
          tail = &(*tail)->next;
        }
        *tail = decl->annotation->items;
        p->symbol = existing;
        return;
      }
      if (decl->kind == N_PARAM && existing->declaration->kind == N_PARAM &&
          !frontend_javascript_source(p->source)) {
        /* Keep body lookup on the first parameter. Each redeclaration still
         * needs its own type and diagnostic, including destructured names. */
        Node *first = bound_name(existing->declaration->a, p->text);
        if (first && first != p) {
          duplicate_values(first, p);
          p->symbol =
              frontend_declare(f, frontend_scope(f, scope, NULL), p->text, decl, 0);
          return;
        }
      }
      if (existing->declaration == decl && decl->kind == N_BIND &&
          !(decl->flags & F_VAR) && !frontend_javascript_source(p->source)) {
        /* For a repeated destructuring name, report each identifier rather
         * than the start of the enclosing pattern. */
        Node *first = bound_name(decl->a, p->text);
        if (first && first != p) {
          source_diagnostic(p->source, first->start,
                            "TS2451: Cannot redeclare block-scoped variable '%s'.",
                            p->text);
          source_diagnostic(p->source, p->start,
                            "TS2451: Cannot redeclare block-scoped variable '%s'.",
                            p->text);
          p->symbol = existing;
          return;
        }
      }
      if ((decl->flags & F_VAR) &&
          ((existing->declaration->flags & F_VAR) ||
           existing->declaration->kind == N_PARAM || existing == scope->arguments)) {
        existing->declaration->flags |= decl->flags & F_EXPORT;
        p->symbol = existing;
        return;
      }
      if (existing->declaration->flags & F_VAR) {
        if (decl->kind == N_BIND && parse_class_factory(decl->b) &&
            !frontend_javascript_source(p->source)) {
          duplicate_values(bound_name(existing->declaration->a, p->text), p);
          /* Hoisting visits the var first. Keep name lookup on the first
           * source declaration, including references from the class body. */
          if (decl->start < existing->declaration->start) {
            existing->declaration = decl;
            p->symbol = existing;
          } else {
            p->symbol =
                frontend_declare(f, frontend_scope(f, scope, NULL), p->text, decl, 0);
          }
          return;
        }
        source_error(p->source, p->start,
                     "TS2451: cannot redeclare block-scoped variable %s", p->text);
      }
      /* A namespace and a class with one name merge into the class value. */
      Node *before = existing->declaration;
      int class_new = decl->kind == N_BIND && decl->b && (decl->b->flags & F_CLASS);
      int class_old =
          before->kind == N_BIND && before->b && (before->b->flags & F_CLASS);
      if ((class_new && (before->flags & F_NAMESPACE)) ||
          (class_old && (decl->flags & F_NAMESPACE))) {
        if (class_new) {
          existing->declaration = decl;
          decl->flags |= before->flags & F_EXPORT;
        }
        p->symbol = existing;
        return;
      }
    }
    if ((decl->flags & F_VAR) && !strcmp(p->text, "arguments") &&
        names_arguments(scope) && frontend_javascript(m)) {
      /* The variable starts with the arguments object. */
      p->symbol = declare_arguments(f, m, scope);
      return;
    }
    Symbol *s = frontend_declare(f, scope, p->text, decl, 0);
    p->symbol = s;
    if (global) {
      declare_global(f, m, s);
    }
  } else {
    for (Node *b = p->items; b; b = b->next) {
      if (b->kind != N_EMPTY) {
        pattern(f, m, scope, b->a, decl, global);
      }
    }
  }
}

/* Collect only statement children. Function bodies, including functions in
 * initializers, start their own variable scope. Initializers stay in place. */
static void hoist_variables(Frontend *f, SourceModule *m, Scope *scope, Node *n,
                            int global) {
  if (!n) {
    return;
  }
  switch (n->kind) {
  case N_VARIABLES:
    if (n->flags & F_VAR) {
      for (Node *b = n->items; b; b = b->next) {
        b->flags |= n->flags;
        pattern(f, m, scope, b->a, b, global);
      }
    }
    break;
  case N_BLOCK:
    for (Node *item = n->items; item; item = item->next) {
      hoist_variables(f, m, scope, item, global);
    }
    break;
  case N_IF:
    hoist_variables(f, m, scope, n->b, global);
    hoist_variables(f, m, scope, n->c, global);
    break;
  case N_SWITCH:
  case N_DO:
  case N_WHILE:
    hoist_variables(f, m, scope, n->b, global);
    break;
  case N_TRY:
    hoist_variables(f, m, scope, n->a, global);
    hoist_variables(f, m, scope, n->c, global);
    hoist_variables(f, m, scope, n->d, global);
    break;
  case N_FOR:
  case N_FOR_IN:
  case N_FOR_OF:
    hoist_variables(f, m, scope, n->a, global);
    hoist_variables(f, m, scope, n->d, global);
    break;
  default:
    break;
  }
}

/* A var initializer writes to a shadowing catch binding. TypeScript also
 * permits this for names introduced by a destructured catch parameter. */
static void bind_var_pattern(Scope *scope, Node *p) {
  if (p->kind == N_NAME) {
    Symbol *visible = frontend_find(scope, p->text, 0);
    if (visible != p->symbol) {
      Node *decl = visible ? visible->declaration : NULL;
      Node *owner = visible && visible->scope ? visible->scope->owner : NULL;
      if (owner &&
          (owner->kind == N_FOR_OF || owner->kind == N_FOR_IN ||
           owner->kind == N_FOR) &&
          decl && decl->kind == N_BIND && !(decl->flags & F_VAR) &&
          !frontend_javascript_source(p->source)) {
        source_diagnostic(p->source, p->start,
                          "TS2481: Cannot initialize outer scoped variable '%s' in the "
                          "same scope as a block scoped declaration.",
                          p->text);
        return;
      }
      if (!decl || decl->kind != N_TRY ||
          (decl->b->kind != N_NAME && frontend_javascript_source(p->source))) {
        source_error(p->source, p->start,
                     "TS2451: cannot redeclare block-scoped variable %s", p->text);
      }
      p->symbol = visible;
    }
    return;
  }
  for (Node *b = p->items; b; b = b->next) {
    if (b->kind != N_EMPTY) {
      bind_var_pattern(scope, b->a);
    }
  }
}

/* An enum lowers to an IIFE whose last statement returns the object cast to
 * its declared shape. A same-name namespace merges with that value. */
static int is_enum_binding(Node *decl) {
  if (decl->kind != N_BIND || !decl->b || decl->b->kind != N_CALL || !decl->b->a ||
      decl->b->a->kind != N_FUNCTION || !decl->b->a->a ||
      decl->b->a->a->kind != N_BLOCK) {
    return 0;
  }
  Node *last = decl->b->a->a->items;
  if (!last) {
    return 0;
  }
  while (last->next) {
    last = last->next;
  }
  return last->kind == N_RETURN && last->a && last->a->kind == N_CAST &&
         last->a->annotation && last->a->annotation->kind == N_TYPE_OBJECT;
}

static Node *namespace_assign(Node *target, Node *value) {
  Node *call = source_node(target->source, N_CALL, target->start);
  call->flags |= F_NAMESPACE;
  call->a = source_node(target->source, N_GET, target->start);
  call->a->text = "assign";
  call->a->a = source_node(target->source, N_NAME, target->start);
  call->a->a->text = "Object";
  call->items = target;
  target->next = value;
  return call;
}

/* Each argument owns its next link and is bound in its own scope. */
static Node *namespace_receiver(Node *path) {
  Node *copy = source_node(path->source, path->kind, path->start);
  copy->text = path->text;
  if (path->a) {
    copy->a = namespace_receiver(path->a);
  }
  return copy;
}

/* Reopening a namespace must preserve the identity of its exported enums
 * and nested namespaces. Merge each shared export before the new body
 * reads it, while leaving private bindings in their own lexical scopes. */
static void reopen_exports(Node *prior, Node *body, Node *receiver) {
  /* Keep both the public declarations and their runtime receiver until
   * the two namespace scopes have been created. */
  body->flags |= F_NAMESPACE;
  body->d = source_node(body->source, N_GET, body->start);
  body->d->a = namespace_receiver(receiver);
  body->d->b = prior;
  for (Node *item = body->items; item; item = item->next) {
    if (item->kind != N_VARIABLES || !(item->flags & F_EXPORT) || !item->items ||
        !item->items->a || item->items->a->kind != N_NAME) {
      continue;
    }
    Node *binding = item->items;
    for (Node *old = prior->items; old; old = old->next) {
      if (old->kind != N_VARIABLES || !(old->flags & F_EXPORT) || !old->items ||
          !old->items->a || old->items->a->kind != N_NAME ||
          strcmp(old->items->a->text, binding->a->text)) {
        continue;
      }
      if ((old->flags & F_NAMESPACE) && parse_class_factory(binding->b)) {
        source_diagnostic(old->source, old->items->a->start,
                          "TS2434: A namespace declaration cannot be located prior to "
                          "a class or function with which it is merged.");
      }
      if (((binding->flags & F_VAR) && parse_class_factory(old->items->b)) ||
          ((old->items->flags & F_VAR) && parse_class_factory(binding->b))) {
        duplicate_values(old->items->a, binding->a);
      }
      int nested = old->flags & item->flags & F_NAMESPACE;
      /* Duplicate class exports are diagnosed when their qualified type
       * declarations enter the same scope. Only runtime containers merge. */
      if (!nested && !(is_enum_binding(old->items) && is_enum_binding(binding))) {
        continue;
      }
      Node *target = source_node(binding->source, N_GET, binding->start);
      target->text = binding->a->text;
      target->a = namespace_receiver(receiver);
      if (nested) {
        reopen_exports(old->items->b->a->a, binding->b->a->a, target);
      }
      binding->b = namespace_assign(target, binding->b);
      break;
    }
  }
}

/* A reopened namespace adds own properties to the existing value. Keep
 * a separate function scope for private declarations in each body. */
static void merge_namespace(Scope *scope, Node *list, Node *n) {
  Node *binding = n->items;
  Symbol *previous = frontend_find(scope, binding->a->text, 0);
  if (!previous || previous->scope != scope) {
    return;
  }
  Node *decl = previous->declaration;
  if (decl->kind != N_FUNCTION && !(decl->flags & F_NAMESPACE) &&
      !(decl->kind == N_BIND && decl->b && (decl->b->flags & F_CLASS)) &&
      !is_enum_binding(decl)) {
    return;
  }
  if (decl->flags & F_DEFAULT) {
    source_diagnostic(
        decl->source, decl->name_start,
        "TS2652: Merged declaration '%s' cannot include a default export declaration. "
        "Consider adding a separate 'export default %s' declaration instead.",
        previous->name, previous->name);
    source_diagnostic(
        binding->source, binding->a->start,
        "TS2652: Merged declaration '%s' cannot include a default export declaration.",
        previous->name);
  }
  /* Namespace value exports and own class statics occupy the same space.
   * Private locals, type-only exports and instance members do not collide. */
  Node *factory = decl->kind == N_BIND ? parse_class_factory(decl->b) : NULL;
  if (factory && factory->b) {
    for (Node *item = binding->b->a->a->items; item; item = item->next) {
      if (!(item->flags & F_EXPORT)) {
        continue;
      }
      Node *value = item->kind == N_VARIABLES  ? item->items
                    : item->kind == N_FUNCTION ? item
                                               : NULL;
      for (; value; value = value == item ? NULL : value->next) {
        Node *name = value->kind == N_BIND ? value->a : value;
        for (Node *field = factory->b->items; name->text && field;
             field = field->next) {
          if (field->text && !strcmp(field->text, name->text)) {
            duplicate_values(field, name);
          }
        }
      }
    }
  }
  if (decl->flags & F_NAMESPACE) {
    Node *receiver = source_node(n->source, N_NAME, n->start);
    receiver->text = binding->a->text;
    Node *body = binding->b->a->a;
    reopen_exports(decl->b->a->a, body, receiver);
    /* Reopenings are lowered to Object.assign calls as we walk the block.
     * Each earlier factory contributes its own set of public declarations. */
    for (Node *prior = list; prior != n; prior = prior->next) {
      if (prior->kind != N_EXPR || !(prior->flags & F_NAMESPACE)) {
        continue;
      }
      Node *target = prior->a->items;
      if (!target || target->kind != N_NAME || strcmp(target->text, receiver->text)) {
        continue;
      }
      Node *call = target->next;
      if (!call || call->kind != N_CALL || !call->a || call->a->kind != N_FUNCTION) {
        continue;
      }
      Node *link = source_node(n->source, N_GET, n->start);
      link->a = namespace_receiver(receiver);
      link->b = call->a->a;
      link->next = body->d;
      body->d = link;
    }
  }
  decl->flags |= n->flags & F_EXPORT;
  n->kind = N_EXPR;
  n->items = NULL;
  n->a = namespace_assign(binding->a, binding->b);
}

/* The type of a class's instances, which the class declares with its value. */
static void declare_instance(Frontend *f, Scope *scope, Node *n, Node *b) {
  Node *factory = parse_class_factory(b->b);
  if (!factory || b->a->kind != N_NAME) {
    return;
  }
  Symbol *known = frontend_find(scope, b->a->text, 1);
  /* An interface with the name of the class shares its shape once they are merged. */
  if (known && known->scope == scope &&
      known->declaration->annotation == factory->annotation) {
    return;
  }
  Node *instance = source_node(n->source, N_TYPE, n->start);
  instance->text = b->a->text;
  instance->annotation = factory->annotation;
  instance->type_parameters = factory->type_parameters;
  instance->d = b->d;
  instance->flags = n->flags;
  /* F_TEMPLATE marks a class instance type declaration, so a same-name
   * interface merges with the class instead of duplicating it. */
  instance->flags |= F_TEMPLATE;
  Symbol *type = frontend_declare(f, scope, instance->text, instance, 1);
  /* Retain the name of the class shape for recursive signatures. */
  if (instance->annotation && (instance->annotation->flags & F_CLASS)) {
    instance->annotation->symbol = type;
  }
}

static void predeclare(Frontend *f, SourceModule *m, Scope *scope, Node *list,
                       int global) {
  for (Node *n = list; n; n = n->next) {
    n->scope = scope;
    if (n->kind == N_VARIABLES && (n->flags & F_NAMESPACE)) {
      merge_namespace(scope, list, n);
    }
    if (n->kind == N_VARIABLES && !(n->flags & F_VAR)) {
      Node *single = n->items;
      if (single && !single->next && single->kind == N_BIND &&
          is_enum_binding(single)) {
        Symbol *previous = frontend_find(scope, single->a->text, 0);
        Node *decl =
            previous && previous->scope == scope ? previous->declaration : NULL;
        if (decl && decl->kind == N_BIND && (decl->flags & F_NAMESPACE) &&
            !(decl->b && (decl->b->flags & F_CLASS))) {
          /* An enum reopened after its namespace assigns the members onto
           * the shared value. The checker takes the merged properties. */
          decl->flags |= n->flags & F_EXPORT;
          n->kind = N_EXPR;
          n->items = NULL;
          n->flags |= F_NAMESPACE;
          n->a = namespace_assign(single->a, single->b);
          continue;
        }
      }
      for (Node *b = n->items; b; b = b->next) {
        b->scope = scope;
        b->flags |= n->flags;
        pattern(f, m, scope, b->a, b, global);
        declare_instance(f, scope, n, b);
      }
    } else if (n->kind == N_FUNCTION) {
      const char *name = n->text ? n->text : "default";
      /* FunctionDeclarationInstantiation selects the last declaration and
       * shares its cell with var and parameter declarations of the same name.
       * Module and block declarations remain lexical. */
      Symbol *existing = frontend_find(scope, name, 0);
      if (frontend_javascript(m) && scope->owner && scope->owner->kind == N_FUNCTION &&
          existing && existing->scope == scope &&
          (existing->declaration->kind == N_FUNCTION ||
           existing->declaration->kind == N_PARAM ||
           (existing->declaration->flags & F_VAR))) {
        n->symbol = existing;
        existing->declaration = n;
        continue;
      }
      /* Annex B lets a block of sloppy code repeat a function. The last one counts. */
      if (existing && existing->scope == scope && existing->declaration != n &&
          existing->declaration->kind == N_FUNCTION &&
          existing->declaration->flags & n->flags & F_ANNEX_FUNCTION) {
        n->symbol = existing;
        existing->declaration = n;
        continue;
      }
      if (!frontend_javascript(m) && existing && existing->scope == scope &&
          existing->declaration->kind == N_FUNCTION && existing->declaration != n) {
        Node *first = existing->declaration;
        source_diagnostic(first->source, first->name_start,
                          "TS2393: Duplicate function implementation.");
        source_diagnostic(n->source, n->name_start,
                          "TS2393: Duplicate function implementation.");
        n->symbol = frontend_declare(f, frontend_scope(f, scope, NULL), name, n, 0);
        continue;
      }
      if (!frontend_javascript(m) && existing && existing->scope == scope &&
          existing->declaration->kind == N_BIND &&
          (existing->declaration->flags & F_VAR)) {
        duplicate_values(bound_name(existing->declaration->a, name), n);
        n->symbol = frontend_declare(f, frontend_scope(f, scope, NULL), name, n, 0);
        continue;
      }
      Symbol *s = frontend_declare(f, scope, name, n, 0);
      n->symbol = s;
      if (global) {
        declare_global(f, m, s);
      }
      if ((n->flags & F_DEFAULT) && strcmp(name, "default")) {
        Symbol *alias = frontend_declare(f, scope, "default", n, 0);
        alias->alias = s;
      }
    } else if (n->kind == N_EMPTY && (n->flags & F_FUNCTION_SIGNATURE) && n->a) {
      Node *binding = n->a;
      binding->scope = scope;
      pattern(f, m, scope, binding->a, binding, global);
      n->symbol = binding->a->symbol;
    } else if (n->kind == N_EMPTY && (n->flags & F_NAMESPACE)) {
      Symbol *previous = frontend_find(scope, n->text, SYMBOL_NAMESPACE);
      if (!previous || previous->scope != scope) {
        frontend_declare(f, scope, n->text, n, SYMBOL_NAMESPACE);
      }
    } else if (n->kind == N_TYPE || n->kind == N_INTERFACE) {
      if (!n->symbol) {
        if (n->kind == N_INTERFACE && scope->owner && scope->owner->kind == N_BLOCK &&
            (scope->owner->flags & F_AMBIENT)) {
          /* Keep global interfaces outside the module's local declarations. */
          Scope *globals = script_globals(f, m);
          n->symbol = frontend_declare(f, globals, n->text, n, 1);
        } else {
          n->symbol = frontend_declare(f, scope, n->text, n, 1);
        }
      }
    } else if (global && n->kind == N_EXPORT && (n->flags & F_DEFAULT)) {
      frontend_declare_default(f, m, scope, n);
    }
  }
}

#include "annex_b.h"
#include "with_names.h"

static void block(Frontend *f, SourceModule *m, Scope *scope, Node *node, int global) {
  node->scope = scope;
  int function = !global && scope->owner && scope->owner->kind == N_FUNCTION &&
                 scope->owner->a == node && frontend_javascript(m);
  int evaluated = function && eval_script(scope->owner);
  if (evaluated) {
    bind_eval_names(f, scope, node);
  } else if (function) {
    annex_block_functions(scope, node);
  }
  if (global || (scope->owner && scope->owner->kind == N_FUNCTION)) {
    hoist_variables(f, m, scope, node, global);
  }
  predeclare(f, m, scope, node->items, global);
  if (function && !evaluated && source_evaluates(node->source)) {
    if (indirect_script(m, scope)) {
      for (Node *statement = node->items; statement; statement = statement->next) {
        eval_globally(statement);
      }
    }
    eval_declarations(f, m, scope, node, node->items, 0);
  }
  /* Type-only namespaces have no earlier factory to reopen. Bring the
   * enclosing scope's qualified exports into each nested namespace one
   * component at a time, keeping private declarations local. */
  if ((node->flags & F_NAMESPACE) && node->a && scope->parent) {
    const char *name = node->a->text;
    size_t length = strlen(name);
    for (Symbol *s = scope->parent->symbols; s; s = s->next) {
      if (s->is_type != 1 || !s->declaration ||
          !(s->declaration->flags & F_NAMESPACE) || strncmp(s->name, name, length) ||
          s->name[length] != '.') {
        continue;
      }
      const char *member = s->name + length + 1;
      Symbol *local = frontend_find(scope, member, 1);
      if (!local || local->scope != scope) {
        frontend_declare(f, scope, member, s->declaration, 1)->alias =
            frontend_resolve(s);
      }
    }
  }
  while ((node->flags & F_NAMESPACE) && node->d) {
    Node *receiver = node->d->a, *body = node->d->b;
    node->d = node->d->next;
    if (!body || !body->scope) {
      continue;
    }
    Scope *prior = body->scope;
    /* The namespace factory returns exactly its public value bindings.
     * Resolve an unqualified use to the live member, including writes from
     * nested functions. A local declaration takes lexical precedence. */
    Node *exports = body->items;
    while (exports && exports->next) {
      exports = exports->next;
    }
    if (exports && exports->kind == N_RETURN && exports->a &&
        exports->a->kind == N_OBJECT) {
      bind_node(f, m, scope->parent, receiver);
      for (Node *field = exports->a->items; field; field = field->next) {
        if (!field->text) {
          continue;
        }
        Symbol *local = frontend_find(scope, field->text, 0);
        if (local && local->scope == scope) {
          continue;
        }
        Node *member = source_node(field->source, N_GET, field->start);
        member->flags = F_NAMESPACE;
        member->text = field->text;
        member->a = receiver;
        frontend_declare(f, scope, member->text, member, 0);
      }
    }
    for (Symbol *s = prior->symbols; s; s = s->next) {
      if (s->is_type != 1 || !s->declaration || !(s->declaration->flags & F_EXPORT)) {
        continue;
      }
      Symbol *local = frontend_find(scope, s->name, 1);
      if (!local || local->scope != scope) {
        frontend_declare(f, scope, s->name, s->declaration, 1)->alias =
            frontend_resolve(s);
      }
    }
  }
  for (Node *n = node->items; n; n = n->next) {
    bind_node(f, m, scope, n);
  }
}

/* Defaults execute left to right. A nested function closes over the same
 * bindings but does not read them until it is called. */
static void check_default_reference(Node *target, Node *value, unsigned depth) {
  if (!value || depth > 512 || value->kind == N_FUNCTION) {
    return;
  }
  if (value->kind == N_NAME && value->symbol) {
    Node *decl = value->symbol->declaration;
    if (!decl || (decl->kind != N_PARAM && decl->kind != N_BIND) ||
        (decl->flags & F_VAR) || !decl->a) {
      return;
    }
    /* A later declaration in an enclosing function is not in the default's
     * temporal dead zone. It may be initialized by the time of the call. */
    if (value->symbol->scope != target->scope) {
      return;
    }
    /* The implicit receiver is prepended to the parameters, but its name
     * carries the position of the first use, possibly inside this default. */
    if (decl->kind == N_PARAM && !strcmp(value->text, "this")) {
      return;
    }
    Node *name = bound_name(decl->a, value->text);
    if (!name || name->source != target->source || name->start < target->start) {
      return;
    }
    int self = bound_name(target, value->text) == name;
    int contextual_any = decl->kind == N_BIND && decl->b && decl->b->kind == N_CAST &&
                         decl->b->annotation &&
                         decl->b->annotation->kind == N_TYPE_NAME &&
                         !strcmp(decl->b->annotation->text, "any");
    /* Simple parameter defaults are checked together for cycles below. */
    int parameter_default = decl->kind == N_PARAM && decl->b && decl->a->kind == N_NAME;
    if (self && !parameter_default && !decl->annotation && !contextual_any) {
      source_diagnostic(name->source, name->start,
                        "TS7022: '%s' implicitly has type 'any' because it references "
                        "itself in its initializer.",
                        name->text);
    }
    if (decl->kind == N_PARAM) {
      source_diagnostic(value->source, value->start,
                        self ? "TS2372: Parameter '%s' cannot reference itself."
                             : "TS2373: Parameter initializer cannot reference "
                               "identifier '%s' declared after it.",
                        name->text);
    } else {
      source_diagnostic(
          value->source, value->start,
          "TS2448: Block-scoped variable '%s' used before its declaration.",
          name->text);
    }
    return;
  }
  check_default_reference(target, value->a, depth + 1);
  check_default_reference(target, value->b, depth + 1);
  check_default_reference(target, value->c, depth + 1);
  for (Node *item = value->items; item; item = item->next) {
    check_default_reference(target, item, depth + 1);
  }
}

/* Defaults are bound before the body is declared. A later inference pass
 * must not pick up body locals for names that were unresolved at that point.
 * An outer binding, including one captured by a closure, is already fixed. */
static void default_scope_references(Frontend *f, Scope *scope, Node *value, int nested,
                                     unsigned depth) {
  if (!value || depth > 512) {
    return;
  }
  if (value->kind == N_NAME && !value->symbol) {
    Symbol *local = frontend_find(scope, value->text, 0);
    Node *decl = local && local->scope == scope ? local->declaration : NULL;
    if (decl && decl->kind == N_FUNCTION && !nested) {
      source_diagnostic(value->source, value->start,
                        "TS2373: Parameter initializer cannot reference identifier "
                        "'%s' declared after it.",
                        value->text);
    } else if (decl && decl->kind == N_BIND && decl->start > value->start &&
               strcmp(value->text, "this") && strcmp(value->text, "super")) {
      source_diagnostic(value->source, value->start, "TS2304: Cannot find name '%s'.",
                        value->text);
      /* Preserve the failed lookup through checking without introducing a
       * declaration into either the parameter or the body scope. */
      value->symbol = frontend_declare(f, frontend_scope(f, scope->parent, NULL),
                                       value->text, value, 0);
      value->symbol->type = frontend_primitive(f, TYPE_ANY);
    }
    return;
  }
  nested |= value->kind == N_FUNCTION;
  default_scope_references(f, scope, value->a, nested, depth + 1);
  default_scope_references(f, scope, value->b, nested, depth + 1);
  default_scope_references(f, scope, value->c, nested, depth + 1);
  default_scope_references(f, scope, value->d, nested, depth + 1);
  for (Node *part = value->items; part; part = part->next) {
    default_scope_references(f, scope, part, nested, depth + 1);
  }
}

/* A default can depend on the inferred type of another parameter. Merely
 * capturing a later parameter is legal. A call to a function-valued default
 * does depend on its inferred return expressions, independently of when
 * its body will execute. Only declarations on the cycle need a diagnostic. */
typedef struct DefaultInference {
  Node *param, *function;
  struct DefaultInference *next, *caller;
  int active, complete;
} DefaultInference;

static void default_inference(DefaultInference *, DefaultInference *,
                              DefaultInference *, unsigned);

static DefaultInference *default_dependency(DefaultInference *list, Node *value) {
  if (!value || value->kind != N_NAME || !value->symbol ||
      !value->symbol->declaration || value->symbol->declaration->kind != N_PARAM) {
    return NULL;
  }
  for (DefaultInference *d = list; d; d = d->next) {
    if (d->param == value->symbol->declaration) {
      return d;
    }
  }
  return NULL;
}

static void default_dependencies(DefaultInference *list, DefaultInference *current,
                                 Node *value, int returns, unsigned depth) {
  if (!value || depth > 512 || value->kind == N_FUNCTION) {
    return;
  }
  /* Assertions and void have a known type independent of the operand. */
  if ((value->kind == N_CAST && value->text && !strcmp(value->text, "as") &&
       !(value->annotation && value->annotation->kind == N_TYPE_NAME &&
         !strcmp(value->annotation->text, "const"))) ||
      (value->kind == N_UNARY && !strcmp(value->text, "void"))) {
    return;
  }
  if (value->kind == N_RETURN) {
    returns = 0;
  }
  if (!returns && value->kind == N_NAME) {
    DefaultInference *next = default_dependency(list, value);
    if (next && !next->function) {
      default_inference(list, next, current, depth + 1);
    }
    return;
  }
  if (!returns && value->kind == N_CALL) {
    DefaultInference *callee = default_dependency(list, value->a);
    /* Each alias consumes a link. Stop on a cycle of non-callable defaults. */
    for (DefaultInference *step = list; callee && !callee->function && step;
         step = step->next) {
      callee = default_dependency(list, callee->param->b);
    }
    if (callee && callee->function) {
      default_inference(list, callee, current, depth + 1);
    }
  }
  default_dependencies(list, current, value->a, returns, depth + 1);
  default_dependencies(list, current, value->b, returns, depth + 1);
  default_dependencies(list, current, value->c, returns, depth + 1);
  default_dependencies(list, current, value->d, returns, depth + 1);
  for (Node *part = value->items; part; part = part->next) {
    default_dependencies(list, current, part, returns, depth + 1);
  }
}

static void default_inference(DefaultInference *list, DefaultInference *d,
                              DefaultInference *caller, unsigned depth) {
  if (d->complete || depth > 512) {
    return;
  }
  if (d->active) {
    /* A block containing only recursive returns can infer never. An
     * expression-bodied arrow still needs the type of its expression. */
    if (caller == d && d->function && d->function->a->kind == N_BLOCK) {
      return;
    }
    for (DefaultInference *part = caller; part; part = part->caller) {
      Node *fn = part->function;
      if (fn) {
        source_diagnostic(
            fn->source, fn->text ? fn->name_start : fn->start,
            fn->text ? "TS7023: '%s' implicitly has return type 'any' because it is "
                       "referenced in its own return expression."
                     : "TS7024: Function implicitly has return type 'any' because it "
                       "is referenced in its own return expression.",
            fn->text);
      } else {
        Node *name = part->param->a;
        source_diagnostic(name->source, name->start,
                          "TS7022: '%s' implicitly has type 'any' because it "
                          "references itself in its initializer.",
                          name->text);
      }
      if (part == d) {
        break;
      }
    }
    return;
  }
  d->active = 1;
  d->caller = caller;
  Node *value = d->function ? d->function->a : d->param->b;
  default_dependencies(list, d, value, d->function && value->kind == N_BLOCK,
                       depth + 1);
  d->active = 0;
  d->complete = 1;
}

static void check_parameter_defaults(Frontend *f, Scope *scope, Node *params) {
  DefaultInference *list = NULL;
  for (Node *p = params; p; p = p->next) {
    if (!p->b) {
      continue;
    }
    default_scope_references(f, scope, p->b, 0, 0);
    if (p->annotation || p->a->kind != N_NAME) {
      continue;
    }
    Node *value = p->b;
    /* A named function expression is wrapped in a scope for its own name. */
    if (value->kind == N_CALL && value->name_start && value->a &&
        value->a->kind == N_FUNCTION && value->a->a && value->a->a->kind == N_BLOCK &&
        value->a->a->items && value->a->a->items->kind == N_FUNCTION) {
      value = value->a->a->items;
    }
    Node *fn = value->kind == N_FUNCTION ? value : NULL;
    if (fn && (fn->annotation || !fn->a)) {
      continue;
    }
    DefaultInference *d = source_alloc(&f->arena, sizeof *d);
    d->param = p;
    d->function = fn;
    d->next = list;
    list = d;
  }
  for (DefaultInference *d = list; d; d = d->next) {
    default_inference(list, d, NULL, 0);
  }
}

/* A computed key or default initializer is evaluated in the declaration's
 * lexical scope, after all the pattern's names have been declared. */
static void bind_defaults(Frontend *f, SourceModule *m, Scope *scope, Node *target) {
  if (target->kind == N_NAME) {
    return;
  }
  for (Node *item = target->items; item; item = item->next) {
    if (item->kind != N_EMPTY) {
      if (target->kind == N_OBJECT) {
        require_object_key(m, item->text, item->c);
      }
      bind_node(f, m, scope, item->c);
      bind_node(f, m, scope, item->b);
      if (item->b && !frontend_javascript(m)) {
        check_default_reference(item->a, item->b, 0);
      }
      bind_defaults(f, m, scope, item->a);
    }
  }
}

static void declare_export(Frontend *f, SourceModule *m, Scope *scope, Node *n, Node *e,
                           Symbol *s) {
  Node *object = frontend_module_object(frontend_resolve(s)->declaration);
  if (object) {
    frontend_use_module(m, object);
  }
  if (strcmp(e->a->text, s->name)) {
    e->symbol = frontend_declare(f, scope, e->a->text, n, s->is_type);
    if (!e->symbol->export_slot) {
      e->symbol->alias = s;
    }
  } else {
    e->symbol = s;
    s->declaration->flags |= F_EXPORT;
  }
}

// Publish local declarations before traversing import edges. Slots are
// allocated in dependency order once the entire local scope is known.
void frontend_declare_javascript(Frontend *f, SourceModule *m) {
  hoist_variables(f, m, m->scope, m->tree, 1);
  predeclare(f, m, m->scope, m->tree->items, 1);
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind != N_EXPORT || (n->flags & (F_TYPE_ONLY | F_DEFAULT))) {
      continue;
    }
    for (Node *e = n->items; e; e = e->next) {
      Symbol *s = frontend_find(m->scope, e->text, 0);
      if (s && s->scope == m->scope) {
        declare_export(f, m, m->scope, n, e, s);
      }
    }
  }
  /* Export clauses name each binding once. Type-only re-exports carry their
   * module specifier in text and bind against the source module instead. */
  for (Node *n = m->tree->items; n; n = n->next) {
    if (n->kind != N_EXPORT || (n->flags & (F_TYPE_ONLY | F_DEFAULT)) || n->text) {
      continue;
    }
    for (Node *e = n->items; e; e = e->next) {
      const char *name = e->a && e->a->text ? e->a->text : e->text;
      if (!name) {
        continue;
      }
      int duplicate = 0;
      for (Node *p = e->next; p && !duplicate; p = p->next) {
        const char *other = p->a && p->a->text ? p->a->text : p->text;
        duplicate = other && !strcmp(other, name);
      }
      for (Node *c = m->tree->items; c != n && !duplicate; c = c->next) {
        if (c->kind != N_EXPORT || (c->flags & (F_TYPE_ONLY | F_DEFAULT)) || c->text) {
          continue;
        }
        for (Node *p = c->items; p; p = p->next) {
          const char *other = p->a && p->a->text ? p->a->text : p->text;
          if (other && !strcmp(other, name)) {
            duplicate = 1;
            break;
          }
        }
      }
      if (duplicate) {
        source_error(e->source, e->start, "TS2300: Duplicate identifier '%s'.", name);
      }
    }
  }
}

/* A module that is still loading can already be asked for the types of its classes,
 * and one that is read for its types alone needs them for its own declarations. */
void frontend_declare_classes(Frontend *f, SourceModule *m) {
  for (Node *n = m->tree->items; n; n = n->next) {
    for (Node *b = n->kind == N_VARIABLES ? n->items : NULL; b; b = b->next) {
      if (b->b && b->a) {
        declare_instance(f, m->scope, n, b);
      }
    }
  }
}

/* Resolve candidate receivers by binding, not by spelling. A call can
 * precede its function declaration, so check the parameter after binding. */
static void bind_import_receiver(Frontend *f, SourceModule *m, Node *call) {
  Node *callee = call->a, *arg = call->items;
  if (!arg) {
    return;
  }
  if (callee->kind == N_NAME && !strcmp(callee->text, "import") &&
      arg->kind == N_NAME && !strcmp(arg->text, "this") && arg->symbol &&
      arg->symbol->declaration && arg->symbol->declaration->kind == N_PARAM) {
    arg->symbol->declaration->flags |= F_IMPORT_RECEIVER;
  }
  if (callee->kind != N_GET ||
      (strcmp(callee->text, "call") && strcmp(callee->text, "apply") &&
       strcmp(callee->text, "bind")) ||
      arg->kind != N_STRING || !frontend_relative_script(arg->text)) {
    return;
  }
  Node *fn = callee->a;
  if (fn->kind == N_NAME && fn->symbol) {
    fn = fn->symbol->declaration;
  }
  if (fn && fn->kind == N_FUNCTION && fn->source == m->tree->source) {
    ReceiverImport *entry = source_alloc(&f->arena, sizeof *entry);
    *entry = (ReceiverImport){fn, arg, m->receiver_imports};
    m->receiver_imports = entry;
  }
}

static void bind_reference(Frontend *, SourceModule *, Scope *, Node *, Node *, Node *);

/* The texts that a direct eval can have, as far as the program shows them. */
typedef struct {
  Node *texts, *tail;
  Node *names; /* The names in the argument of eval. */
  const Symbol *given;
  Node *value; /* What GIVEN holds in place of its first value. */
  Node *source;
  int count, own; /* OWN: whether its variables stay in the text. */
} EvalTexts;

enum { EVAL_TEXTS = 32 };

/* A copy of the text N with the value of GIVEN in its place. */
static Node *text_given(Scope *scope, const EvalTexts *known, Node *n) {
  Node *copy = annex_node(n, n->kind, n->text);
  *copy = *n;
  copy->next = NULL;
  if (n->kind == N_NAME) {
    copy->symbol = find_name(scope, n);
    copy->scope = scope;
    if (copy->symbol && copy->symbol == known->given) {
      return known->value;
    }
  } else if (n->kind == N_BINARY) {
    copy->a = text_given(scope, known, n->a);
    copy->b = text_given(scope, known, n->b);
  }
  return copy;
}

/* Keeps the text of eval's argument. Text that declares something in its caller stays
 * out. */
static void keep_text(Scope *scope, EvalTexts *known) {
  Node *text = known->count < EVAL_TEXTS
                   ? guess_script(text_given(scope, known, known->source), NULL)
                   : NULL;
  if (!text || strlen(text->text) != text->text_length ||
      (!known->own && (strstr(text->text, "var") || strstr(text->text, "function")))) {
    return;
  }
  for (Node *old = known->texts; old; old = old->next) {
    if (!strcmp(old->text, text->text)) {
      return;
    }
  }
  known->count++;
  parse_append(&known->texts, &known->tail, text);
}

/* Keeps the texts that the literals below N give the parameter at PLACE of the function
 * NAME, or without one the variable GIVEN, which has the name NAME. */
static void given_texts(Scope *scope, EvalTexts *known, Node *n, const char *name,
                        int place, int depth) {
  for (; n && depth < 512; n = n->next) {
    Node *value = NULL;
    if (place >= 0 && n->kind == N_CALL && n->a->kind == N_NAME &&
        !strcmp(n->a->text, name)) {
      value = n->items;
      for (int i = 0; value && i < place; i++) {
        value = value->flags & F_SPREAD ? NULL : value->next;
      }
    } else if (place < 0 && n->kind == N_BINARY && n->a->kind == N_NAME &&
               !strcmp(n->a->text, name) && !strcmp(n->text, "=")) {
      value = n->b;
    }
    if (value && !(value->flags & F_SPREAD) && literal_text(value)) {
      known->value = value;
      keep_text(scope, known);
    }
    Node *const parts[] = {n->a, n->b, n->c, n->d, n->items};
    for (int i = 0; i < 5; i++) {
      given_texts(scope, known, parts[i], name, place, depth + 1);
    }
  }
}

/* The name of the function FN, which TREE declares or keeps in a variable. */
static const char *function_name(const Node *tree, const Node *fn, int depth) {
  const char *name = fn->text;
  for (const Node *n = name ? NULL : tree; n && !name && depth < 512; n = n->next) {
    if (n->kind == N_BIND && n->b == fn) {
      return n->a && n->a->kind == N_NAME ? n->a->text : NULL;
    }
    const Node *const parts[] = {n->a, n->b, n->c, n->d, n->items};
    for (int i = 0; i < 5 && !name; i++) {
      name = function_name(parts[i], fn, depth + 1);
    }
  }
  return name;
}

/* The script or the module that has the code of SCOPE. */
static Node *program_of(SourceModule *m, Scope *scope) {
  Node *program = m->tree;
  for (; scope; scope = scope->parent) {
    if (scope->owner && scope->owner->kind == N_FUNCTION &&
        scope->owner->source->evaluated) {
      program = scope->owner;
    }
  }
  return program;
}

static void name_texts(SourceModule *m, Scope *scope, EvalTexts *known, Node *n) {
  if (n->kind == N_BINARY) {
    name_texts(m, scope, known, n->a);
    name_texts(m, scope, known, n->b);
  }
  Symbol *s = n->kind == N_NAME ? find_name(scope, n) : NULL;
  Node *decl = s ? s->declaration : NULL, *program = program_of(m, scope);
  known->given = s;
  if (decl && decl->kind == N_BIND) {
    given_texts(scope, known, program, n->text, -1, 0);
  } else if (decl && decl->kind == N_PARAM && s->scope->owner &&
             s->scope->owner->kind == N_FUNCTION) {
    int place = 0;
    Node *fn = s->scope->owner, *p = fn->items;
    for (; p && p != decl; p = p->next) {
      place++;
    }
    const char *name = p ? function_name(program, fn, 0) : NULL;
    if (name) {
      given_texts(scope, known, program, name, place, 0);
    }
  }
}

/* The text that N starts or ends with, or an empty one. */
static const char *edge_text(const Node *n, int last) {
  while (n->kind == N_BINARY && !strcmp(n->text, "+")) {
    n = last ? n->b : n->a;
  }
  return n->kind == N_STRING && strlen(n->text) == n->text_length ? n->text : "";
}

/* A pattern between slashes needs no compiler: eval("/" + text + "/g") makes a RegExp
 * when the program runs, if the text is one pattern to its end. */
static int eval_pattern(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  static const char text[] =
      "(t) => /^\\/(?![*/])(?:[^\\\\/[\\n\\r\\u2028\\u2029]|"
      "\\\\[^\\n\\r\\u2028\\u2029]|\\[(?:[^\\]\\\\\\n\\r\\u2028\\u2029]|"
      "\\\\[^\\n\\r\\u2028\\u2029])*\\])+\\/\\w*$/.test(t) ? "
      "new RegExp(t.slice(1, t.lastIndexOf('/')), t.slice(t.lastIndexOf('/') + 1)) : "
      "(0, eval)(t)";
  Node *source = n->items, *name = n->a;
  if (name->kind == N_BINARY && !strcmp(name->text, ",") && name->a->kind == N_NUMBER) {
    name = name->b;
  }
  if (name->kind != N_NAME || strcmp(name->text, "eval") || !source || source->next ||
      source->kind != N_BINARY || edge_text(source, 0)[0] != '/' ||
      !strchr(edge_text(source, 1), '/') || !frontend_javascript(m) || m->script ||
      (n->flags & F_CONSTRUCT)) {
    return 0;
  }
  for (int i = 0; i < 2; i++) {
    const char *needed = i ? "RegExp" : "eval";
    if (frontend_find(scope, needed, 0) != frontend_find(f->builtins, needed, 0)) {
      return 0;
    }
  }
  Node *script = literal_script(n, with_text(n, text), 0);
  if (!script) {
    return 0;
  }
  n->a = script->a->items->a;
  return 1;
}

/* Compiles for an indirect eval the texts that it can have beside the first values. */
static void bind_given_texts(Frontend *f, SourceModule *m, Scope *scope, Node *call) {
  Node *source = call->items;
  if (!source || (source->kind != N_NAME && source->kind != N_BINARY) ||
      !eval_reference(call->a)) {
    return;
  }
  EvalTexts known = {.source = source, .own = 1};
  name_texts(m, scope, &known, source);
  for (Node *text = known.texts, *after; text; text = after) {
    after = text->next;
    text->next = NULL;
    Node *given = annex_node(call, N_CALL, NULL);
    given->a = call->a;
    given->items = text;
    bind_indirect_eval(f, m, given, NULL, NULL);
  }
}

/* Writes eval(NAME) as NAME === "text" ? eval("text") : (0, eval)(NAME) for the texts
 * that the variables in it can have. Any other argument becomes a parameter. */
static int known_eval(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  Node *source = n->items;
  if (n->a->kind != N_NAME || strcmp(n->a->text, "eval") || !one_text(n) ||
      (source->kind != N_NAME && source->kind != N_BINARY) || !frontend_javascript(m) ||
      m->script || (n->flags & F_CONSTRUCT) ||
      frontend_find(scope, "eval", 0) != frontend_find(f->builtins, "eval", 0)) {
    return 0;
  }
  source->next = NULL;
  EvalTexts known = {.source = source, .own = (n->flags & F_STRICT_EVAL) != 0};
  keep_text(scope, &known);
  name_texts(m, scope, &known, source);
  if (!known.texts) {
    return 0;
  }
  const char *name = source->kind == N_NAME ? source->text : "[[text]]";
  Node *other = annex_node(n, N_CALL, NULL);
  other->a =
      annex_binary(n, ",", annex_node(n, N_NUMBER, "0"), annex_node(n, N_NAME, "eval"));
  other->items = source->kind == N_NAME ? source : annex_node(n, N_NAME, name);
  for (Node *text = known.texts, *after; text; text = after) {
    after = text->next;
    text->next = NULL;
    Node *call = annex_node(n, N_CALL, NULL);
    call->a = annex_node(n, N_NAME, "eval");
    call->flags = n->flags & F_STRICT_EVAL;
    call->items = text;
    Node *test =
        annex_binary(n, "===", annex_node(n, N_NAME, name), with_text(n, text->text));
    other = with_choice(n, test, call, other);
  }
  if (source->kind != N_NAME) {
    Node *fn = annex_node(n, N_FUNCTION, NULL), *made = annex_node(n, N_CALL, NULL);
    fn->flags = F_ARROW;
    fn->items = annex_node(n, N_PARAM, NULL);
    fn->items->a = annex_node(n, N_NAME, name);
    fn->a = other;
    made->a = fn;
    made->items = source;
    other = made;
  }
  Node *next = n->next;
  *n = *other;
  n->next = next;
  return 1;
}

static void bind_node(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  bind_reference(f, m, scope, n, NULL, NULL);
}

/* Whether N may lead to a RegExp method being replaced: a write to a member of
 * its name, that name as a text, or a way to the prototype. */
static int changes_regexp(Node *n) {
  /* compile can replace the matcher even when the variable is const. */
  if (literal_member(n, "compile") ||
      (n->kind == N_STRING && !strcmp(n->text, "compile"))) {
    return 1;
  }
  static const char *const names[] = {"exec", "test", "match", "search", "flags"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if ((n->kind == N_STRING && !strcmp(n->text, names[i])) ||
        (n->kind == N_BINARY && parse_assignment_operator(n->text) &&
         literal_member(n->a, names[i]))) {
      return 1;
    }
  }
  static const char *const ways[] = {"constructor",      "__proto__", "defineProperty",
                                     "defineProperties", "assign",    "setPrototypeOf"};
  for (size_t i = 0; i < sizeof ways / sizeof *ways; i++) {
    if (literal_member(n, ways[i])) {
      return 1;
    }
  }
  return n->kind == N_GET && n->a->kind == N_NAME && !strcmp(n->a->text, "Symbol") &&
         (literal_member(n, "match") || literal_member(n, "search"));
}

/* Whether N may give lastIndex something else than a count. */
static int changes_last_index(Node *n) {
  static const char name[] = "lastIndex";
  if (n->kind == N_BINARY && parse_assignment_operator(n->text) &&
      literal_member(n->a, name)) {
    return strcmp(n->text, "=") || n->b->kind != N_NUMBER || n->b->number < 0 ||
           n->b->number != floor(n->b->number);
  }
  return ((n->kind == N_POSTFIX || n->kind == N_UNARY) && literal_member(n->a, name)) ||
         (n->kind == N_STRING && !strcmp(n->text, name));
}

/* Carry the immediate member and call only along the receiver/callee edge.
 * Arguments, index expressions and other children are independent uses. */
static void bind_reference(Frontend *f, SourceModule *m, Scope *scope, Node *n,
                           Node *parent, Node *outer) {
  if (!n) {
    return;
  }
  if ((n->kind == N_EXPR || n->kind == N_VARIABLES) && n->declaring_class) {
    scope = frontend_field_scope(f, scope, n);
  }
  if (frontend_javascript(m) && source_evaluates(&m->source)) {
    bind_eval_variable(scope, n);
  }
  if (f->withs) {
    bind_with_name(f, m, scope, n);
  }
  n->scope = scope;
  /* A string can name the member too, as in "fromAsync" in Array. */
  if (literal_member(n, "fromAsync") ||
      (n->kind == N_STRING && !strcmp(n->text, "fromAsync"))) {
    m->required_libraries[LIBRARY_PROMISE] =
        m->required_libraries[LIBRARY_ARRAY_ASYNC] = 1;
  }
  /* So can it name one that the locale library adds to numbers. */
  if (n->kind == N_STRING && !strcmp(n->text, "toLocaleString")) {
    m->required_libraries[LIBRARY_LOCALE] = 1;
  }
  m->awaits |= n->kind == N_AWAIT;
  if (uses_promises(n)) {
    m->required_libraries[LIBRARY_PROMISE] = 1;
  }
  m->required_libraries[LIBRARY_REGEXP] |= n->kind == N_REGEXP;
  m->changes_regexp |= changes_regexp(n);
  m->changes_last_index |= changes_last_index(n);
  note_iterators(m, n);
  m->required_libraries[LIBRARY_COLLECTIONS] |= names_collection_method(n);
  note_tables(m, n);
  unsigned kinds = converts_operand(m, n);
  m->required_libraries[LIBRARY_METHODS] |= kinds & ~(unsigned)PATTERN_OPERANDS;
  m->required_libraries[LIBRARY_REGEXP] |= (kinds & PATTERN_OPERANDS) != 0;
  if (names_view(n)) {
    m->required_libraries[LIBRARY_METHODS] |= 1u << SOURCE_VIEW_METHOD;
    f->names_views = 1;
  }
  if (n->kind == N_UNARY && !strcmp(n->text, "[[ClassHeritage]]")) {
    f->unusual_views |= names_view(frontend_reference(n->a));
  }
  if (unusual_array(m, n)) {
    m->required_libraries[LIBRARY_METHODS] |= 1u << SOURCE_ARRAY_METHOD;
    f->unusual_arrays = 1;
  }
  m->required_libraries[LIBRARY_DATE_LOCALE] |=
      n->kind == N_CALL && locale_date_call(n);
  switch (n->kind) {
  case N_BLOCK:
    f->withs |= with_block(n);
    block(f, m, frontend_scope(f, scope, n), n, 0);
    return;
  case N_TYPE:
  case N_INTERFACE:
  case N_IMPORT:
    return;
  case N_FUNCTION: {
    if (n->flags & F_CLASS) {
      /* Recovered overload declarations have no emitted key binding, but
       * their computed names still resolve in the class's enclosing scope. */
      for (int i = 0; i < 2; i++) {
        Node *members = i ? n->b : n->annotation;
        for (Node *member = members ? members->items : NULL; member;
             member = member->next) {
          if (member->flags & F_TYPE_ONLY) {
            bind_node(f, m, scope, member->d);
          }
        }
      }
    }
    Scope *child = frontend_scope(f, scope, n);
    n->scope = child;
    Node *receiver = parse_class_receiver(n);
    if (receiver) {
      Node *binding = receiver->items;
      binding->scope = child;
      binding->flags |= receiver->flags;
      pattern(f, m, child, binding->a, binding, 0);
    }
    for (Node *p = n->items; p; p = p->next) {
      if ((m->tree->flags & F_WEB_SCRIPT) && !p->annotation) {
        p->annotation = source_node(p->source, N_TYPE_NAME, p->start);
        p->annotation->text = "any";
      }
      p->scope = child;
      pattern(f, m, child, p->a, p, 0);
    }
    if (frontend_javascript(m) && n->items && n->a->kind == N_BLOCK &&
        !(n->flags & F_CLASS) && !eval_script(n) && source_evaluates(n->source)) {
      for (Node *p = n->items; p; p = p->next) {
        eval_parameters(f, m, child, n->a, p);
      }
    }
    Scope *outer_defaults = f->defaults;
    f->defaults = child;
    for (Node *p = n->items; p; p = p->next) {
      bind_defaults(f, m, child, p->a);
      bind_node(f, m, child, p->b);
      if (p->b && !frontend_javascript(m)) {
        check_default_reference(p->a, p->b, 0);
      }
    }
    f->defaults = NULL;
    if (child->arguments && n->a->kind == N_BLOCK &&
        annex_lexical(n->a->items, "arguments", 0)) {
      /* The body has another binding with this name than the parameters. */
      child->arguments->name = "[[arguments]]";
    }
    if (n->a->kind == N_BLOCK) {
      block(f, m, child, n->a, 0);
    } else {
      bind_node(f, m, child, n->a);
    }
    if (!frontend_javascript(m)) {
      check_parameter_defaults(f, child, n->items);
    }
    f->defaults = outer_defaults;
    return;
  }
  case N_VARIABLES:
    if (f->withs && with_initializers(scope, n)) {
      bind_node(f, m, scope, n->a);
      return;
    }
    for (Node *b = n->items; b; b = b->next) {
      if (n->flags & F_VAR) {
        b->scope = scope;
        bind_var_pattern(scope, b->a);
      }
      bind_defaults(f, m, scope, b->a);
      bind_node(f, m, scope, b->b);
    }
    return;
  case N_TRY: {
    bind_node(f, m, scope, n->a);
    if (n->c) {
      Scope *child = frontend_scope(f, scope, n->c);
      if (n->b) {
        n->b->scope = child;
        pattern(f, m, child, n->b, n, 0);
        bind_defaults(f, m, child, n->b);
      }
      block(f, m, child, n->c, 0);
    }
    bind_node(f, m, scope, n->d);
    return;
  }
  case N_FOR_OF:
  case N_FOR_IN:
  case N_FOR: {
    Scope *child = frontend_scope(f, scope, n);
    n->scope = child;
    if (n->a && n->a->kind == N_VARIABLES) {
      predeclare(f, m, child, n->a, 0);
    }
    bind_node(f, m, child, n->a);
    if (n->a && n->a->kind == N_EXPR) {
      n->a = n->a->a;
    }
    bind_node(f, m, child, n->b);
    bind_node(f, m, child, n->c);
    bind_node(f, m, child, n->d);
    return;
  }
  case N_EXPORT:
    if (n->flags & F_TYPE_ONLY) {
      return;
    }
    if (n->flags & F_DEFAULT) {
      bind_node(f, m, scope, n->a);
    } else {
      for (Node *e = n->items; e; e = e->next) {
        if (e->symbol || (e->flags & F_TYPE_ONLY)) {
          continue;
        }
        Symbol *s = frontend_find(scope, e->text, 0);
        if (!s) {
          s = frontend_find(scope, e->text, 1);
        }
        if (!s && !frontend_javascript_source(&m->source)) {
          s = frontend_find(scope, e->text, SYMBOL_NAMESPACE);
        }
        if ((n->flags & F_AMBIENT) && !frontend_javascript_source(&m->source) &&
            (!s || s->scope != scope)) {
          if (s) {
            source_diagnostic(e->source, e->start,
                              "TS2661: Cannot export '%s'. Only local declarations can "
                              "be exported from a module.",
                              e->text);
          } else if (e->a && !strcmp(e->text, e->a->text)) {
            source_diagnostic(e->source, e->start,
                              "TS2303: Circular definition of import alias '%s'.",
                              e->text);
          } else {
            source_diagnostic(e->source, e->start, "TS2304: Cannot find name '%s'.",
                              e->text);
          }
          continue;
        }
        if (!s) {
          source_error(e->source, e->start,
                       "TS2661: Cannot export '%s'. Only local declarations can be "
                       "exported from a module.",
                       e->text);
        } else if (s->scope != scope && frontend_javascript_source(&m->source)) {
          source_error(e->source, e->start,
                       "TS2661: Cannot export '%s'. Only local declarations can be "
                       "exported from a module.",
                       e->text);
        }
        declare_export(f, m, scope, n, e, s);
      }
    }
    return;
  case N_GET:
  case N_INDEX:
    require_object_key(m, n->text, n->kind == N_INDEX ? n->b : NULL);
    if (bind_global_namespace(f, m, scope, n, parent, outer)) {
      return;
    }
    f->document_all |= n->kind == N_GET && !strcmp(n->text, "all") &&
                       n->a->kind == N_NAME && !strcmp(n->a->text, "document");
    if (n->kind == N_GET && strcmp(n->text, "now") && strcmp(n->text, "timeOrigin")) {
      document_clock(scope, n->a);
    }
    if (n->kind == N_GET && !strcmp(n->text, "meta") && n->a->kind == N_NAME &&
        !strcmp(n->a->text, "import") &&
        (m->script || frontend_find(m->scope, "[[import.meta]]", 0))) {
      n->kind = N_NAME;
      n->text = "[[import.meta]]";
      n->a = NULL;
      bind_node(f, m, scope, n);
      return;
    }
    break;
  case N_BIND:
    /* Assignment patterns reach the normal expression walker. A pattern
     * reads its keys without a member expression that lowering could see. */
    require_object_key(m, n->text, n->c);
    if (prototype_method_name(n->text) ||
        (n->c && n->c->kind != N_STRING && n->c->kind != N_NUMBER)) {
      m->reflects_prototypes = 1;
    }
    break;
  case N_BINARY:
    if (!strcmp(n->text, "in")) {
      require_object_key(m, NULL, n->a);
    }
    if (parse_assignment_operator(n->text)) {
      assigned_global(f, m, scope, n->a);
      note_new_global(f, m, scope, n->a);
    }
    break;
  case N_POSTFIX:
  case N_UNARY:
    if (!strcmp(n->text, "typeof") && n->a->kind == N_NAME &&
        !(m->tree->flags & F_WEB_SCRIPT)) {
      note_page_name(f, m, frontend_resolve(frontend_find(scope, n->a->text, 0)), 1);
    }
    if (!strcmp(n->text, "++") || !strcmp(n->text, "--") ||
        (!strcmp(n->text, "delete") &&
         (n->a->kind == N_GET || n->a->kind == N_INDEX))) {
      assigned_global(f, m, scope, n->a);
    }
    break;
  case N_CALL:
    if ((n->flags & F_IMPORT_DEFER) && n->a->kind == N_NAME &&
        !strcmp(n->a->text, "import")) {
      m->required_libraries[LIBRARY_PROXY] |= PROXY_ALL;
      f->computed_defer = 1;
    }
    if (n->a->kind == N_NAME && !strcmp(n->a->text, "eval") && n->items &&
        n->items->kind == N_BINARY && one_text(n) && frontend_javascript(m) &&
        !m->script &&
        frontend_find(scope, "eval", 0) == frontend_find(f->builtins, "eval", 0)) {
      Node *source = constant_script(n->items);
      if (source) {
        n->items = source;
      }
    }
    eval_pattern(f, m, scope, n);
    if (known_eval(f, m, scope, n)) {
      bind_node(f, m, scope, n);
      return;
    }
    if (bind_literal_call(f, m, scope, n, 0)) {
      return;
    }
    if (m->script && n->a->kind == N_NAME) {
      const char *name = n->a->text;
      if (!strcmp(name, "eval") || !strcmp(name, "Function")) {
        Symbol *s = frontend_find(n->scope, name, 0);
        if (s && (s->builtin == FRONTEND_WINDOW_MEMBER ||
                  s->builtin == FRONTEND_WINDOW_CONSTRUCTOR)) {
          source_error(n->source, n->start,
                       "dynamic script source cannot be compiled to ZX");
        }
      }
      frontend_script_call(f, m, n);
    }
    break;
  case N_JSX:
    bind_node(f, m, scope, n->b);
    for (Node *child = n->a; child; child = child->next) {
      bind_node(f, m, scope, child);
    }
    for (Node *prop = n->items; prop; prop = prop->next) {
      bind_node(f, m, scope, prop);
    }
    return;
  case N_NAME:
    if (!strcmp(n->text, "[[DisposableStack]]") ||
        !strcmp(n->text, "[[AsyncDisposableStack]]")) {
      /* A local binding cannot shadow the intrinsic used by a declaration. */
      const char *name = !strcmp(n->text, "[[DisposableStack]]")
                             ? "DisposableStack"
                             : "AsyncDisposableStack";
      n->symbol = frontend_find(f->builtins, name, 0);
      require_namespace(m, n->symbol, parent, outer);
      return;
    }
    n->symbol = (n->flags & F_INTRINSIC_OBJECT) ? frontend_find(f->builtins, n->text, 0)
                                                : find_name(scope, n);
    require_namespace(m, n->symbol, parent, outer);
    Symbol *resolved_name = frontend_resolve(n->symbol);
    Node *decl = resolved_name ? resolved_name->declaration : NULL;
    if (decl && decl->kind == N_BIND && decl->a && decl->a->kind == N_NAME &&
        (decl->a->flags & F_CONST_ENUM_NAME)) {
      if (!parent || parent->a != n ||
          (parent->kind != N_GET && parent->kind != N_INDEX &&
           parent->kind != N_EXPORT)) {
        source_diagnostic(n->source, n->start,
                          "TS2475: 'const' enums can only be used in property or index "
                          "access expressions or the right hand side of an import "
                          "declaration or export assignment.");
      } else if (parent->kind == N_INDEX && parent->b->kind != N_STRING) {
        source_diagnostic(
            n->source, parent->b->start,
            "TS2476: A const enum member can only be accessed using a string literal.");
      }
    }
    if (!parent || parent->kind != N_UNARY || strcmp(parent->text, "typeof")) {
      note_page_name(f, m, frontend_resolve(n->symbol), 0);
    }
    note_prototype_escape(m, n, parent, outer);
    note_module_object(m, n, parent, outer);
    if (frontend_javascript(m) && !m->script &&
        frontend_builtin(n) == ZX_BUILTIN_CREATE_REALM) {
      n->symbol = realm_binding(f, m, n);
      return;
    }
    if (n->symbol && n->symbol->declaration && n->symbol->declaration->kind == N_GET &&
        (n->symbol->declaration->flags & F_NAMESPACE)) {
      Node *receiver = n->symbol->declaration->a;
      n->kind = N_GET;
      n->name_start = n->start;
      n->symbol = NULL;
      n->a = namespace_receiver(receiver);
      for (Node *part = n->a; part; part = part->a, receiver = receiver->a) {
        part->symbol = receiver->symbol;
        part->scope = scope;
        part->start = n->start;
      }
      return;
    }
    if (!strcmp(n->text, "this")) {
      // Arrows retain the nearest ordinary function's hidden receiver.
      for (Scope *owner = scope; owner; owner = owner->parent) {
        Node *fn = owner->owner;
        if (fn && fn->kind == N_FUNCTION && (fn->flags & F_JS_IMPLICIT_THIS) &&
            frontend_javascript(m)) {
          source_diagnostic(
              n->source, n->start,
              "TS2683: 'this' implicitly has type 'any' without an annotation.");
        }
        if (n->symbol && owner == n->symbol->scope) {
          break;
        }
        if (fn && fn == m->tree->items && (m->tree->flags & F_WEB_SCRIPT)) {
          /* The body of a page's script: its window, or nothing in a module. */
          if (strrchr(m->source.path, '.')[1] == 'j') {
            n->text = "[[GlobalObject]]";
            n->symbol = frontend_find(scope, n->text, 0);
          }
          break;
        }
        if (fn && fn->kind == N_FUNCTION && !(fn->flags & F_ARROW)) {
          /* A typed ordinary function can receive its this type from its
           * context. Keep the implicit parameter distinct from source text. */
          if (!frontend_javascript(m) &&
              (!(fn->flags & F_ORDINARY_FUNCTION) ||
               ((fn->flags & F_NEW_TARGET) && fn->items->start == fn->start))) {
            break;
          }
          if (fn->flags & F_NEW_TARGET) {
            /* One leading parameter brings both. */
            n->symbol = frontend_declare(f, owner, "this", fn, 0);
            n->symbol->type = frontend_primitive(f, TYPE_ANY);
            break;
          }
          Node *param = source_node(n->source, N_PARAM, n->start);
          param->scope = owner;
          param->a = source_node(n->source, N_NAME, n->start);
          param->a->text = "this";
          if (frontend_javascript(m)) {
            param->annotation = source_node(n->source, N_TYPE_NAME, n->start);
            param->annotation->text = "any";
          } else {
            param->start = fn->start;
          }
          param->next = fn->items;
          fn->items = param;
          pattern(f, m, owner, param->a, param, 0);
          n->symbol = param->a->symbol;
          break;
        }
      }
      // ES modules have no top-level receiver. For a website the host
      // distinguishes module scripts from classic scripts at link time.
      if (!n->symbol && !m->script && frontend_javascript(m)) {
        if (!global_script(f, m, scope)) {
          n->kind = N_UNDEFINED;
          return;
        }
        n->text = "globalThis";
        n->symbol = frontend_find(scope, n->text, 0);
      }
    }
    if (!strcmp(n->text, "arguments")) {
      for (Scope *owner = scope; owner; owner = owner->parent) {
        if (n->symbol && owner == n->symbol->scope) {
          break;
        }
        if (names_arguments(owner)) {
          n->symbol = declare_arguments(f, m, owner);
          break;
        }
      }
    }
    /* Unqualified handler reads and assignments use the same live property as
     * globalThis.onclick. Resolve through the realm, even with a local window. */
    if (!n->symbol && !frontend_javascript(m) && !(m->tree->flags & F_WEB_SCRIPT) &&
        frontend_window_handler(f, n->text)) {
      n->kind = N_GET;
      n->name_start = n->start;
      n->a = realm_name(n, f->builtins, "globalThis");
      note_page_name(f, m, frontend_find(f->builtins, "window", 0), 0);
      return;
    }
    if (!n->symbol && frontend_javascript(m) && !m->script &&
        strcmp(n->text, "super")) {
      /* A missing name fails at GetValue, which may be skipped or caught. */
      n->type = frontend_primitive(f, TYPE_ANY);
      /* Standalone page modules have no script_owner. Resolve an unshadowed
       * handler through the actual Window, including its exposure checks. A
       * local variable named window must not become the global environment. */
      if (!(m->tree->flags & F_WEB_SCRIPT) && !strncmp(n->text, "on", 2)) {
        static const HtmlNode body = {.type = HTML_ELEMENT, .name = "body"};
        HtmlAttribute attr = {.name = n->text};
        if (html_event_handler(&body, &attr).target != HTML_NO_HANDLER) {
          n->a = realm_name(n, f->builtins, "window");
        }
      }
    }
    if (m->script && !n->symbol) {
      // A free name can be declared by another classic script in this
      // document. Its slot is resolved in the document's global environment.
      Symbol *ref = frontend_declare(f, m->scope, n->text, n, 0);
      ref->module = m;
      ref->slot = module_slot(f, m);
      ref->type = frontend_primitive(f, TYPE_ANY);
      n->symbol = ref;
    }
    if (!n->symbol && frontend_javascript(m) && !(m->tree->flags & F_WEB_SCRIPT) &&
        inherited_global(n->text)) {
      Node *owner = source_node(n->source, N_NAME, n->start);
      owner->text = "Object";
      n->a = source_node(n->source, N_GET, n->start);
      n->a->text = "prototype";
      n->a->a = owner;
      n->a->name_start = n->name_start = n->start;
      n->kind = N_GET;
      bind_reference(f, m, scope, n, parent, outer);
      return;
    }
    if ((m->tree->flags & F_WEB_SCRIPT) && (!n->symbol || n->symbol->builtin != -1)) {
      if (!strcmp(n->text, "[[HostGlobal]]")) {
        n->symbol = frontend_find(m->scope, "globalThis", 0);
        return;
      }
      /* Script handler assignments update the live realm. Normal lexical
       * declarations (including shadowed Web APIs) retain their bindings. */
      static const char *const names[] = {"document",
                                          "close",
                                          "onmessage",
                                          "onmessageerror",
                                          "onerror",
                                          "onconnect",
                                          "onpageshow",
                                          "onpagehide",
                                          "onload",
                                          "onunload",
                                          "opener",
                                          "addEventListener",
                                          "removeEventListener",
                                          "dispatchEvent",
                                          "importScripts",
                                          "import.meta",
                                          "[[ImportSync]]",
                                          "[[ModuleExports]]",
                                          "name",
                                          "Error",
                                          "registerProcessor",
                                          "AudioWorkletProcessor",
                                          "sampleRate",
                                          "currentTime",
                                          "currentFrame",
                                          "Document"};
      /* These belong to the language and not to the page. */
      int property = n->symbol && n->symbol->builtin == FRONTEND_WINDOW_MEMBER &&
                     strcmp(n->symbol->name, "Reflect") &&
                     strcmp(n->symbol->name, "escape") &&
                     strcmp(n->symbol->name, "unescape");
      for (size_t i = 0; !property && i < sizeof names / sizeof *names; i++) {
        property = !strcmp(names[i], n->text);
      }
      if (property) {
        n->kind = N_GET;
        n->symbol = NULL;
        n->a = script_owner(n, scope);
      } else if (!n->symbol && n->text[0] != '[' && strcmp(n->text, "super")) {
        n->a = script_owner(n, scope);
      }
    }
    return;
  default:
    break;
  }
  if (n->kind == N_CAST || n->kind == N_NON_NULL) {
    bind_reference(f, m, scope, n->a, parent, outer);
  } else if (n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL) {
    bind_reference(f, m, scope, n->a, n, parent);
  } else {
    bind_node(f, m, scope, n->a);
  }
  bind_node(f, m, scope, n->b);
  bind_node(f, m, scope, n->c);
  bind_node(f, m, scope, n->d);
  for (Node *item = n->items; item; item = item->next) {
    bind_node(f, m, scope, item);
  }
  if (frontend_javascript(m) && !m->script) {
    /* Conditional expressions bind all three operands, even if runtime
     * evaluation skips a branch. Wait for lexical and parameter bindings
     * before diagnosing free names in checked JavaScript. */
    if (f->arena.check_js && n->kind == N_CONDITIONAL &&
        !(m->tree->flags & F_WEB_SCRIPT)) {
      Node *operands[] = {n->a, n->b, n->c};
      for (size_t i = 0; i < 3; i++) {
        Node *id = operands[i];
        if (id && id->kind == N_NAME && !id->symbol && !id->a &&
            strcmp(id->text, "module") && strcmp(id->text, "exports") &&
            strcmp(id->text, "require")) {
          source_diagnostic(id->source, id->start, "TS2304: Cannot find name '%s'.",
                            id->text);
        }
      }
    }
    if (literal_member(n, "constructor")) {
      bind_dynamic_constructor(f, m, n);
    } else if (n->kind == N_CALL) {
      bind_import_receiver(f, m, n);
      bind_indirect_eval(f, m, n, NULL, NULL);
      bind_given_texts(f, m, scope, n);
      bind_constructor_source(f, m, n, NULL);
      keep_eval(f, n);
      if (known_text(n)) {
        keep_call(&f->text_calls, n);
      }
    }
  }
}

/* A server declaration may expose typeof a helper without importing its
 * implementation. Keep these lexical bindings out of the module's ZX slots.
 * A subsequent runtime import binds the ordinary module scope independently. */
void frontend_bind_queries(Frontend *f, SourceModule *m) {
  Scope *scope = m->scope->queries;
  hoist_variables(f, m, scope, m->tree, 0);
  predeclare(f, m, scope, m->tree->items, 0);
  for (Node *n = m->tree->items; n; n = n->next) {
    /* Class methods live in a separate block. Their inferred signatures need
     * the receiver, parameters and locals even for a type-only import. */
    if (n->kind == N_FUNCTION || n->kind == N_VARIABLES ||
        (n->kind == N_BLOCK && n->declaring_class)) {
      bind_node(f, m, scope, n);
    }
  }
}

/* Shows the bodies that a constructor of functions compiles to the walks over the
 * module's tree, as function values that unknown code calls. */
static void keep_constructed(Node *tree, Node *constructor) {
  if (!tree->c) {
    tree->c = source_node(tree->source, N_ARRAY, tree->start);
  }
  for (Node *entry = constructor->items; entry; entry = entry->next) {
    Node *made = source_node(tree->source, N_EXPR, entry->start);
    made->a = entry->a;
    made->next = tree->c->items;
    tree->c->items = made;
  }
}

/* Compile the texts that a call of eval or Function gets from the callers of its own
 * function. The program still compares the text it has with each of them. */
static void bind_known_sources(Frontend *f, SourceModule *m) {
  while (f->unknown_sources) {
    Node *source = f->unknown_sources->call;
    f->unknown_sources = f->unknown_sources->next;
    SourceCall *compiled = NULL;
    for (SourceCall *known = f->text_calls; known; known = known->next) {
      if (new_script(&compiled, source, known->call)) {
        bind_indirect_eval(f, m, source, known->call, NULL);
        bind_constructor_source(f, m, source, known->call);
      }
    }
  }
  f->text_calls = NULL;
  /* A parameter or a variable that holds the program's own eval. */
  for (SourceCall *at = f->eval_calls; at; at = at->next) {
    /* Later the names of a script's variables lose their symbols. */
    Node *value = at->value = eval_value(at->call->a);
    if (value && value->kind == N_NAME) {
      bind_indirect_eval(f, m, at->call, NULL, value);
    }
    for (SourceCall *gift = value ? NULL : f->eval_gifts; gift; gift = gift->next) {
      value = eval_value(first_value(at->call->a, gift->call));
      if (value && value->kind == N_NAME) {
        bind_indirect_eval(f, m, at->call, gift->call, value);
      }
    }
  }
}

/* The names of the language that the global object has. */
#define ZX_ERROR_NAME(id, name) #name,
static const char *const language_names[] = {"Array",
                                             "ArrayBuffer",
                                             "Atomics",
                                             "BigInt",
                                             "BigInt64Array",
                                             "BigUint64Array",
                                             "Boolean",
                                             "DataView",
                                             "Date",
                                             "FinalizationRegistry",
                                             "Float16Array",
                                             "Float32Array",
                                             "Float64Array",
                                             "Int16Array",
                                             "Int32Array",
                                             "Int8Array",
                                             "Intl",
                                             "Iterator",
                                             "JSON",
                                             "Map",
                                             "Math",
                                             "Number",
                                             "Object",
                                             "Promise",
                                             "Proxy",
                                             "Reflect",
                                             "RegExp",
                                             "Set",
                                             "SharedArrayBuffer",
                                             "String",
                                             "Uint16Array",
                                             "Uint32Array",
                                             "Uint8Array",
                                             "Uint8ClampedArray",
                                             "WeakMap",
                                             "WeakRef",
                                             "WeakSet",
                                             "decodeURI",
                                             "decodeURIComponent",
                                             "encodeURI",
                                             "encodeURIComponent",
                                             "escape",
                                             "isFinite",
                                             "isNaN",
                                             "parseFloat",
                                             "parseInt",
                                             "unescape",
                                             "Function",
                                             ZX_ERROR_CLASSES(ZX_ERROR_NAME)};
#undef ZX_ERROR_NAME

enum { LANGUAGE_NAMES = sizeof language_names / sizeof *language_names };

enum { USE_WINDOW = 1, USE_GLOBAL_THIS = 2 };

/* Marks in NAMED the names of the language that are texts or members in N. Gives
 * whether N uses the global object. */
static int named_values(const Node *n, unsigned char *named) {
  if (!n) {
    return 0;
  }
  int global = 0;
  if ((n->kind == N_STRING || n->kind == N_GET || n->kind == N_BIND) && n->text) {
    for (int i = 0; i < LANGUAGE_NAMES; i++) {
      named[i] |= !strcmp(n->text, language_names[i]);
    }
  } else if (n->kind == N_NAME && n->symbol) {
    const Symbol *s = frontend_resolve(n->symbol);
    if (s && s->builtin == FRONTEND_WINDOW_MEMBER) {
      if (!strcmp(s->name, "globalThis")) {
        global = USE_GLOBAL_THIS;
      } else if (!strcmp(s->name, "window") || !strcmp(s->name, "self")) {
        global = USE_WINDOW;
      }
    }
  }
  global |= named_values(n->a, named);
  global |= named_values(n->b, named);
  global |= named_values(n->c, named);
  global |= named_values(n->d, named);
  for (const Node *item = n->items; item; item = item->next) {
    global |= named_values(item, named);
  }
  return global;
}

/* The host makes a member such as globalThis[name] when a program first asks for it. It
 * cannot compile the name of a built-in value in a native program, so the module gives
 * it a function with the values that its texts name. */
static void bind_language_values(Frontend *f, SourceModule *m) {
  unsigned char named[LANGUAGE_NAMES] = {0};
  if (m->script || (m->tree->flags & F_WEB_SCRIPT)) {
    return;
  }
  int globals = named_values(m->tree, named);
  if (!globals) {
    return;
  }
  size_t size = 320, none = size;
  for (int i = 0; i < LANGUAGE_NAMES; i++) {
    size += named[i] ? 6 * strlen(language_names[i]) + 176 : 0;
  }
  if (size == none && !(globals & USE_GLOBAL_THIS)) {
    return;
  }
  /* Without a name it lists them. */
  char *text = source_alloc(&f->arena, size), *end = text;
  end += snprintf(end, size, "if (typeof name === 'object') {\n");
  for (int i = -1; i < LANGUAGE_NAMES; i++) {
    if (i < 0 || named[i]) {
      const char *key = i < 0 ? "globalThis" : language_names[i];
      end += snprintf(end, size - (size_t)(end - text),
                      "if (!('%s' in name)) Object.defineProperty(name, '%s', "
                      "{value: %s, writable: true, configurable: true});\n",
                      key, key, i < 0 ? "name" : key);
    }
  }
  end += snprintf(end, size - (size_t)(end - text), "return; }\nif (!name) return [");
  for (int i = 0; i < LANGUAGE_NAMES; i++) {
    if (named[i]) {
      end += snprintf(end, size - (size_t)(end - text), "\"%s\",", language_names[i]);
    }
  }
  end += snprintf(end, size - (size_t)(end - text), "];\n");
  for (int i = 0; i < LANGUAGE_NAMES; i++) {
    if (named[i]) {
      end += snprintf(end, size - (size_t)(end - text),
                      "if (name === \"%s\") return %s;\n", language_names[i],
                      language_names[i]);
    }
  }
  Node *at = m->tree, *call = annex_node(at, N_CALL, NULL);
  call->a = annex_node(at, N_NAME, "Function");
  call->items = with_text(at, "name");
  call->items->next = with_text(at, text);
  if (bind_literal_call(f, m, f->builtins, call, 0) && call->kind == N_FUNCTION) {
    m->language_values = call;
    Node *holder = annex_node(at, N_CALL, NULL), *entry = annex_node(at, N_CALL, NULL);
    entry->a = call;
    holder->items = entry;
    keep_constructed(m->tree, holder);
  }
}

void frontend_bind(Frontend *f, SourceModule *m) {
  for (Symbol *s = m->scope->symbols; s; s = s->next) {
    if (s->module == m && s->slot < 0 && !s->is_type) {
      s->slot = module_slot(f, m);
    }
  }
  if (frontend_javascript(m) && !m->script && strstr(m->source.text, "globalThis")) {
    f->global_names = 1;
  }
  if (frontend_javascript(m)) {
    for (Node *n = m->tree->items; n; n = n->next) {
      bind_node(f, m, m->scope, n);
    }
    bind_node(f, m, m->scope, m->tree->d);
    bind_known_sources(f, m);
    if (m->scope->parent && m->scope->parent->owner == m->tree) {
      Scope *globals = m->scope->parent;
      resolve_globals(m->tree, globals);
      /* Compiled constructor bodies also see globals introduced later by
       * indirect eval. They hang off intrinsic symbols, outside the tree. */
      for (Symbol *s = globals->symbols; s; s = s->next) {
        Node *decl = s->declaration;
        if (decl->kind == N_GET &&
            (decl->flags & (F_GENERATOR | F_ASYNC | F_CONSTRUCT))) {
          resolve_globals(decl, globals);
          keep_constructed(m->tree, decl);
        }
      }
    }
    Node *realm = bind_realm_scripts(f, m);
    if (realm) {
      keep_constructed(m->tree, realm);
    }
    bind_language_values(f, m);
  } else {
    block(f, m, m->scope, m->tree, 1);
    /* Typed modules bind declarations as a block, but share the same host. */
    if (javascript_namespace_source(m->source.path)) {
      bind_language_values(f, m);
    }
  }
}
