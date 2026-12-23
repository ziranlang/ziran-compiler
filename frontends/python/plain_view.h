#pragma once

/* A window that passes constants, lists, SimpleNamespace(name=value), its functions and
 * results of packages on to packages. It calculates only with whole numbers and texts
 * that are known as such, and makes no float. Packages can take its values as they
 * are, and it needs neither the boundary to them nor the Python class
 * SimpleNamespace. */

/* What a value can be. OTHER is anything that the program only passes on. */
enum { OTHER = 1, WHOLE = 2, TEXT = 4, TRUTH = 8 };

/* The value that useState keeps: what it starts with and what its setter gets. */
typedef struct PlainState {
  Tree *made;
  int type;
  struct PlainState *next;
} PlainState;

typedef struct PlainName {
  const char *name;

  enum {
    PV_VALUE,
    PV_PACKAGE,
    PV_USE_STATE,
    PV_SETTER,
    PV_NAMESPACE,
    PV_FUNCTION
  } kind;

  int parameters, type;
  PlainState *state;
  Tree *definition;
  struct PlainName *next;
} PlainName;

typedef struct {
  Python *p;
  PlainName *names;
  PlainState *states;
  int widened;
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

/* Every name has one meaning, and str is always the built-in one. */
static PlainName *plain_bind(PlainView *view, const char *name, int kind, int type) {
  if (plain_name(view, name) || !strcmp(name, "str")) {
    return NULL;
  }
  PlainName *entry = source_alloc(view->p->arena, sizeof *entry);
  *entry = (PlainName){.name = name, .kind = kind, .type = type, .next = view->names};
  view->names = entry;
  return entry;
}

static int plain_marked(const Python *p, const Tree *n) {
  for (const PlainMark *mark = p->plain_marks; mark; mark = mark->next) {
    if (mark->node == n) {
      return 1;
    }
  }
  return 0;
}

/* Marks a function that packages can call, or a sum of texts. */
static void plain_mark(PlainView *view, Tree *n) {
  if (!plain_marked(view->p, n)) {
    PlainMark *mark = source_alloc(view->p->arena, sizeof *mark);
    *mark = (PlainMark){n, view->p->plain_marks};
    view->p->plain_marks = mark;
  }
}

static void plain_widen(PlainView *view, PlainState *state, int type) {
  view->widened |= (state->type | type) != state->type;
  state->type |= type;
}

static int plain_value(PlainView *view, Tree *n);
static int plain_function(PlainView *view, Tree *n);

static int plain_call(PlainView *view, Tree *n) {
  Tree *items = field(n, "args"), *keyword = field(n, "keywords");
  Tree *function = field(n, "func");
  if (!is(function, "Name")) {
    return 0;
  }
  PlainName *callee = plain_name(view, text(function, "id"));
  if (!callee) {
    int type = !strcmp(text(function, "id"), "str") && count(items) == 1 && !keyword
                   ? plain_value(view, items)
                   : 0;
    return type && !(type & ~(WHOLE | TEXT)) ? TEXT : 0;
  }
  if (callee->kind == PV_VALUE ||
      (callee->kind == PV_NAMESPACE ? items != NULL : keyword != NULL) ||
      (callee->kind == PV_SETTER && count(items) != 1) ||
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
  for (; items; items = more(items)) {
    int type = plain_value(view, items);
    if (!type) {
      return 0;
    }
    if (callee->kind == PV_SETTER) {
      plain_widen(view, callee->state, type);
    }
  }
  return OTHER;
}

/* What the value can be, or 0 when the program needs Python's own rules for it. */
static int plain_value(PlainView *view, Tree *n) {
  Tree *value = field(n, "value");
  if (is(n, "Constant")) {
    return is(value, "str")        ? TEXT
           : is(value, "int")      ? WHOLE
           : is(value, "bool")     ? TRUTH
           : is(value, "NoneType") ? OTHER
                                   : 0;
  }
  if (is(n, "Name")) {
    PlainName *name = plain_name(view, text(n, "id"));
    if (!name || name->kind == PV_NAMESPACE) {
      return 0;
    }
    if (name->kind == PV_FUNCTION) {
      /* A package can call it at once. */
      if (view->starting) {
        return 0;
      }
      plain_mark(view, name->definition);
    } else if (name->kind == PV_SETTER) {
      plain_widen(view, name->state, OTHER);
    }
    return name->state && name->kind == PV_VALUE ? name->state->type : name->type;
  }
  if (is(n, "Lambda")) {
    if (view->starting || !plain_function(view, n)) {
      return 0;
    }
    plain_mark(view, n);
    return OTHER;
  }
  if (is(n, "Call")) {
    return plain_call(view, n);
  }
  if (is(n, "List")) {
    for (Tree *item = field(n, "elts"); item; item = more(item)) {
      if (!plain_value(view, item)) {
        return 0;
      }
    }
    return OTHER;
  }
  if (is(n, "JoinedStr")) {
    for (Tree *part = field(n, "values"); part; part = more(part)) {
      int plain = !is(part, "FormattedValue") ||
                  (!field(part, "format_spec") && atoi(text(part, "conversion")) < 0);
      int type = plain ? plain_value(view, plain && is(part, "FormattedValue")
                                               ? field(part, "value")
                                               : part)
                       : 0;
      if (!type || type & ~(WHOLE | TEXT)) {
        return 0;
      }
    }
    return TEXT;
  }
  if (is(n, "BinOp")) {
    Tree *op = field(n, "op");
    int left = plain_value(view, field(n, "left"));
    int right = plain_value(view, field(n, "right"));
    if (left != right) {
      return 0;
    }
    if (left == TEXT && is(op, "Add")) {
      plain_mark(view, n);
      return TEXT;
    }
    return left == WHOLE && (is(op, "Add") || is(op, "Sub") || is(op, "Mult")) ? WHOLE
                                                                               : 0;
  }
  if (is(n, "Compare")) {
    Tree *op = field(n, "ops"), *right = field(n, "comparators");
    int type = plain_value(view, field(n, "left"));
    int equal = is(op, "Eq") || is(op, "NotEq");
    if (more(op) || type != plain_value(view, right)) {
      return 0;
    }
    if (type == TEXT && equal) {
      plain_mark(view, n);
      return TRUTH;
    }
    return type == WHOLE && (equal || is(op, "Lt") || is(op, "LtE") || is(op, "Gt") ||
                             is(op, "GtE"))
               ? TRUTH
               : 0;
  }
  if (is(n, "UnaryOp")) {
    int type = plain_value(view, field(n, "operand"));
    return (is(field(n, "op"), "Not") && type == TRUTH) ||
                   (is(field(n, "op"), "USub") && type == WHOLE)
               ? type
               : 0;
  }
  if (is(n, "IfExp")) {
    int body = plain_value(view, field(n, "body"));
    int other = plain_value(view, field(n, "orelse"));
    return plain_value(view, field(n, "test")) == TRUTH && body && other ? body | other
                                                                         : 0;
  }
  return 0;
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
                    types ? PV_NAMESPACE
                    : !strcmp(module, "ziran.react") && !strcmp(name, "useState")
                        ? PV_USE_STATE
                        : PV_PACKAGE,
                    OTHER)) {
      return 0;
    }
  }
  return 1;
}

/* value, setter = useState(start) */
static int plain_state(PlainView *view, Tree *n) {
  Tree *names = field(field(n, "targets"), "elts"), *value = field(n, "value");
  Tree *function = field(value, "func"), *start = field(value, "args");
  PlainName *hook = is(value, "Call") && is(function, "Name")
                        ? plain_name(view, text(function, "id"))
                        : NULL;
  if (!hook || hook->kind != PV_USE_STATE || count(names) != 2 || !is(names, "Name") ||
      !is(more(names), "Name") || count(start) != 1 || field(value, "keywords")) {
    return 0;
  }
  PlainState *state = view->states;
  while (state && state->made != value) {
    state = state->next;
  }
  if (!state) {
    state = source_alloc(view->p->arena, sizeof *state);
    *state = (PlainState){value, 0, view->states};
    view->states = state;
  }
  int type = plain_value(view, start);
  PlainName *held = type ? plain_bind(view, text(names, "id"), PV_VALUE, 0) : NULL;
  PlainName *setter =
      held ? plain_bind(view, text(more(names), "id"), PV_SETTER, OTHER) : NULL;
  if (!setter) {
    return 0;
  }
  held->state = setter->state = state;
  plain_widen(view, state, type);
  return 1;
}

/* In a BRANCH a name could stay without a value. */
static int plain_statement(PlainView *view, Tree *n, int branch) {
  Tree *value = field(n, "value"), *target = field(n, "targets");
  if (is(n, "Pass") || (is(n, "Return") && !value)) {
    return 1;
  }
  if (is(n, "Assign")) {
    if (branch || more(target)) {
      return 0;
    }
    if (is(target, "Tuple")) {
      return plain_state(view, n);
    }
    int type = is(target, "Name") ? plain_value(view, value) : 0;
    return type && plain_bind(view, text(target, "id"), PV_VALUE, type);
  }
  if (is(n, "FunctionDef")) {
    return !branch && plain_function(view, n);
  }
  if (is(n, "If")) {
    Tree *parts[] = {field(n, "body"), field(n, "orelse")};
    for (int i = 0; i < 2; i++) {
      for (Tree *s = parts[i]; s; s = more(s)) {
        if (!plain_statement(view, s, 1)) {
          return 0;
        }
      }
    }
    return plain_value(view, field(n, "test")) == TRUTH;
  }
  return (is(n, "Expr") || is(n, "Return")) && plain_value(view, value);
}

/* A def or a lambda. */
static int plain_function(PlainView *view, Tree *n) {
  static const char *const others[] = {"posonlyargs", "vararg",      "kwonlyargs",
                                       "kwarg",       "kw_defaults", "defaults"};
  Tree *args = field(n, "args"), *body = field(n, "body");
  PlainName *outer = view->names;
  int starting = view->starting;
  if (field(n, "decorator_list") || field(n, "type_params") || field(n, "returns")) {
    return 0;
  }
  for (size_t i = 0; i < sizeof others / sizeof *others; i++) {
    if (field(args, others[i])) {
      return 0;
    }
  }
  for (Tree *a = field(args, "args"); a; a = more(a)) {
    if (field(a, "annotation") || !plain_bind(view, text(a, "arg"), PV_VALUE, OTHER)) {
      return 0;
    }
  }
  view->starting = 0;
  int lambda = is(n, "Lambda");
  if (lambda && !plain_value(view, body)) {
    return 0;
  }
  for (Tree *s = lambda ? NULL : body; s; s = more(s)) {
    if (!plain_statement(view, s, 0)) {
      return 0;
    }
  }
  view->starting = starting;
  view->names = outer;
  if (lambda) {
    return 1;
  }
  PlainName *made = plain_bind(view, text(n, "name"), PV_FUNCTION, OTHER);
  if (made) {
    made->parameters = count(field(args, "args"));
    made->definition = n;
  }
  return made != NULL;
}

static int plain_view(Python *p, Tree *body) {
  PlainView view = {.p = p};
  /* A setter can widen a state that was read before. */
  do {
    view.names = NULL;
    view.widened = 0;
    view.starting = 1;
    for (Tree *n = body; n; n = more(n)) {
      if (!(is(n, "ImportFrom") ? plain_import(&view, n)
                                : plain_statement(&view, n, 0))) {
        return 0;
      }
    }
  } while (view.widened);
  return 1;
}

/* Writes what a plain view calculates. Its types are known here. */
static int plain_expression(Python *p, Tree *n) {
  if (is(n, "FormattedValue")) {
    expr(p, field(n, "value"));
    return 1;
  }
  if (is(n, "Call")) {
    if (strcmp(text(field(n, "func"), "id"), "str")) {
      return 0;
    }
    emit(p, "[");
    expr(p, field(n, "args"));
    emit(p, "].join('')");
    return 1;
  }
  if (is(n, "BinOp")) {
    int texts = plain_marked(p, n);
    Tree *op = field(n, "op");
    emit(p, texts           ? "["
            : is(op, "Add") ? "$wholeAdd("
            : is(op, "Sub") ? "$wholeSubtract("
                            : "$wholeMultiply(");
    expr(p, field(n, "left"));
    emit(p, ",");
    expr(p, field(n, "right"));
    emit(p, texts ? "].join('')" : ")");
    return 1;
  }
  if (is(n, "Compare")) {
    int texts = plain_marked(p, n);
    Tree *op = field(n, "ops");
    const char *sign = is(op, "Eq")      ? "==="
                       : is(op, "NotEq") ? "!=="
                                         : operator_name(p, op);
    emit(p, texts ? "(" : "($wholeOrder(");
    expr(p, field(n, "left"));
    emit(p, texts ? "%s" : ",", sign);
    expr(p, field(n, "comparators"));
    emit(p, texts ? ")" : ")%s0)", sign);
    return 1;
  }
  if (is(n, "UnaryOp")) {
    Tree *operand = field(n, "operand");
    /* 0 has no sign in Python. */
    int number = is(operand, "Constant") && strcmp(field(operand, "value")->text, "0");
    emit(p, is(field(n, "op"), "Not") ? "(!" : number ? "(-" : "$wholeSubtract(0,");
    expr(p, operand);
    emit(p, ")");
    return 1;
  }
  if (is(n, "IfExp")) {
    emit(p, "(");
    expr(p, field(n, "test"));
    emit(p, "?");
    expr(p, field(n, "body"));
    emit(p, ":");
    expr(p, field(n, "orelse"));
    emit(p, ")");
    return 1;
  }
  return 0;
}
