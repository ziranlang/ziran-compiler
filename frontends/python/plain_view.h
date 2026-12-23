#pragma once

/* A window that only passes constants, lists, SimpleNamespace(name=value) and results
 * of packages on to packages. Nothing in it looks at a value, makes a float or hands
 * over a Python function. Packages can take its values as they are, and it needs
 * neither the boundary to them nor the Python class SimpleNamespace. */

typedef struct PlainName {
  const char *name;

  enum { PV_VALUE, PV_PACKAGE, PV_NAMESPACE, PV_FUNCTION } kind;

  int parameters;
  struct PlainName *next;
} PlainName;

typedef struct {
  Python *p;
  PlainName *names;
  /* The module body still runs: a function may read a name that has no value yet. */
  int starting;
} PlainView;

static PlainName *plain_name(PlainView *view, const char *name) {
  PlainName *found = view->names;
  while (found && strcmp(found->name, name)) {
    found = found->next;
  }
  return found;
}

/* Every name has one meaning. */
static int plain_bind(PlainView *view, const char *name, int kind, int parameters) {
  if (plain_name(view, name)) {
    return 0;
  }
  PlainName *entry = source_alloc(view->p->arena, sizeof *entry);
  *entry = (PlainName){name, kind, parameters, view->names};
  view->names = entry;
  return 1;
}

static int plain_value(PlainView *view, Tree *n) {
  if (is(n, "Constant")) {
    Tree *value = field(n, "value");
    return is(value, "str") || is(value, "int") || is(value, "bool") ||
           is(value, "NoneType");
  }
  if (is(n, "Name")) {
    PlainName *name = plain_name(view, text(n, "id"));
    return name && name->kind <= PV_PACKAGE;
  }
  Tree *items = field(n, is(n, "List") ? "elts" : "args");
  if (is(n, "Call")) {
    PlainName *callee = is(field(n, "func"), "Name")
                            ? plain_name(view, text(field(n, "func"), "id"))
                            : NULL;
    Tree *keyword = field(n, "keywords");
    if (!callee || callee->kind == PV_VALUE ||
        (callee->kind == PV_NAMESPACE ? items != NULL : keyword != NULL) ||
        (callee->kind == PV_FUNCTION &&
         (view->starting || count(items) != callee->parameters))) {
      return 0;
    }
    for (; keyword; keyword = more(keyword)) {
      /* **mapping has no name, and __proto__ is no ordinary field. */
      if (!field(keyword, "arg") || !strncmp(text(keyword, "arg"), "__", 2) ||
          !plain_value(view, field(keyword, "value"))) {
        return 0;
      }
    }
  } else if (!is(n, "List")) {
    return 0;
  }
  for (; items; items = more(items)) {
    if (!plain_value(view, items)) {
      return 0;
    }
  }
  return 1;
}

static int plain_import(PlainView *view, Tree *n) {
  const char *module = text(n, "module");
  int types = !strcmp(module, "types");
  if (atoi(text(n, "level")) || (!types && strncmp(module, "ziran.", 6))) {
    return 0;
  }
  for (Tree *a = field(n, "names"); a; a = more(a)) {
    const char *name = text(a, "name");
    if (!strcmp(name, "*") || (types && strcmp(name, "SimpleNamespace")) ||
        !plain_bind(view, field(a, "asname") ? text(a, "asname") : name,
                    types ? PV_NAMESPACE : PV_PACKAGE, 0)) {
      return 0;
    }
  }
  return 1;
}

static int plain_statement(PlainView *view, Tree *n) {
  Tree *value = field(n, "value"), *target = field(n, "targets");
  if (is(n, "Pass") || (is(n, "Return") && !value)) {
    return 1;
  }
  if (is(n, "Assign")) {
    return is(target, "Name") && !more(target) && plain_value(view, value) &&
           plain_bind(view, text(target, "id"), PV_VALUE, 0);
  }
  return (is(n, "Expr") || is(n, "Return")) && plain_value(view, value);
}

static int plain_function(PlainView *view, Tree *n) {
  static const char *const others[] = {"posonlyargs", "vararg",      "kwonlyargs",
                                       "kwarg",       "kw_defaults", "defaults"};
  Tree *args = field(n, "args");
  PlainName *outer = view->names;
  if (field(n, "decorator_list") || field(n, "type_params") || field(n, "returns")) {
    return 0;
  }
  for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
    if (field(args, others[i])) {
      return 0;
    }
  }
  for (Tree *a = field(args, "args"); a; a = more(a)) {
    if (field(a, "annotation") || !plain_bind(view, text(a, "arg"), PV_VALUE, 0)) {
      return 0;
    }
  }
  view->starting = 0;
  for (Tree *s = field(n, "body"); s; s = more(s)) {
    if (!plain_statement(view, s)) {
      return 0;
    }
  }
  view->starting = 1;
  view->names = outer;
  return plain_bind(view, text(n, "name"), PV_FUNCTION, count(field(args, "args")));
}

static int plain_view(Python *p, Tree *body) {
  PlainView view = {.p = p, .starting = 1};
  for (Tree *n = body; n; n = more(n)) {
    if (!(is(n, "ImportFrom")    ? plain_import(&view, n)
          : is(n, "FunctionDef") ? plain_function(&view, n)
                                 : plain_statement(&view, n))) {
      return 0;
    }
  }
  return 1;
}
