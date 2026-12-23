#pragma once

/* A window that passes constants, lists, SimpleNamespace(name=value), its functions and
 * results of packages on to packages. It calculates only with whole numbers and texts
 * that are known as such, and a float only becomes text at once. Packages can take its
 * values as they are, and it needs neither the boundary to them nor the Python class
 * SimpleNamespace. */

/* What a value can be. OTHER is anything that the program only passes on. EVENT is what
 * the onChange of a text field gets. */
enum { OTHER = 1, WHOLE = 2, TEXT = 4, TRUTH = 8, LIST = 16, EVENT = 32 };

/* What useState keeps (what it starts with and what its setter gets), or what the
 * items of a list can be. The state of a list also knows its items. */
typedef struct PlainState {
  Tree *made;
  int type;
  struct PlainState *items, *next;
} PlainState;

typedef struct PlainName {
  const char *name;

  enum {
    PV_VALUE,
    PV_PACKAGE,
    PV_USE_STATE,
    PV_ELEMENT,
    PV_SETTER,
    PV_NAMESPACE,
    PV_FUNCTION,
    /* The variable of a loop that has ended. */
    PV_GONE
  } kind;

  int parameters, type;
  /* No whole number of this name is larger. 0 is unknown. */
  double limit;
  PlainState *state, *items;
  Tree *definition;
  struct PlainName *next;
} PlainName;

typedef struct {
  Python *p;
  PlainName *names;
  PlainState *states;
  Tree *body;
  int widened;
  /* A loop runs over a list that got no item so far. */
  int unknown;
  int listened;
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
  static const char *const builtins[] = {"str", "len", "range", "enumerate"};
  PlainName *known = plain_name(view, name);
  /* Loops can use a name again for the same kind of value. */
  if (known && (known->kind != PV_GONE || kind != PV_VALUE || known->type != type)) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
    if (!strcmp(name, builtins[i])) {
      return NULL;
    }
  }
  PlainName *entry = source_alloc(view->p->arena, sizeof *entry);
  *entry = (PlainName){.name = name, .kind = kind, .type = type, .next = view->names};
  view->names = entry;
  return entry;
}

static int plain_marked(const Python *p, const Tree *n) {
  for (const PlainMark *mark = p->plain_marks; mark; mark = mark->next) {
    if (mark->node == n) {
      return mark->kind;
    }
  }
  return 0;
}

static void plain_mark(PlainView *view, Tree *n, int kind) {
  if (plain_marked(view->p, n) != kind) {
    PlainMark *mark = source_alloc(view->p->arena, sizeof *mark);
    *mark = (PlainMark){n, kind, view->p->plain_marks};
    view->p->plain_marks = mark;
  }
}

static void plain_widen(PlainView *view, PlainState *state, int type) {
  view->widened |= (state->type | type) != state->type;
  state->type |= type;
}

static PlainState *plain_made(PlainView *view, Tree *made) {
  PlainState *state = view->states;
  while (state && state->made != made) {
    state = state->next;
  }
  if (!state) {
    state = source_alloc(view->p->arena, sizeof *state);
    *state = (PlainState){.made = made, .next = view->states};
    view->states = state;
  }
  return state;
}

/* Two names can now mean one list. */
static void plain_join(PlainView *view, PlainState *a, PlainState *b) {
  plain_widen(view, a, b->type);
  plain_widen(view, b, a->type);
}

static int plain_value(PlainView *view, Tree *n);
static int plain_function(PlainView *view, Tree *n);
static PlainState *plain_comprehension(PlainView *view, Tree *n);

/* The one name that the call N gives a value to, or "". */
static const char *plain_callee(Tree *n) {
  return is(n, "Call") && is(field(n, "func"), "Name") ? text(field(n, "func"), "id")
                                                       : "";
}

static int plain_items(PlainView *view, Tree *items, PlainState *list);

/* The items of a list that this program made, when N is one. Reading it here does not
 * give the list away. */
static PlainState *plain_list(PlainView *view, Tree *n) {
  if (is(n, "Name")) {
    PlainName *name = plain_name(view, text(n, "id"));
    if (!name || name->kind != PV_VALUE) {
      return NULL;
    }
    return name->state ? name->state->type == LIST ? name->state->items : NULL
                       : name->items;
  }
  if (is(n, "List")) {
    PlainState *list = plain_made(view, n);
    return plain_items(view, field(n, "elts"), list) ? list : NULL;
  }
  if (is(n, "ListComp")) {
    return plain_comprehension(view, n);
  }
  if (is(n, "BinOp") && is(field(n, "op"), "Add")) {
    PlainState *left = plain_list(view, field(n, "left"));
    PlainState *right = left ? plain_list(view, field(n, "right")) : NULL;
    if (!right) {
      return NULL;
    }
    PlainState *list = plain_made(view, n);
    plain_widen(view, list, left->type | right->type);
    plain_mark(view, n, LISTS);
    return list;
  }
  return NULL;
}

/* Whether all ITEMS are plain. They go into LIST, if there is one. */
static int plain_items(PlainView *view, Tree *items, PlainState *list) {
  for (Tree *item = items; item; item = more(item)) {
    PlainState *spread =
        is(item, "Starred") ? plain_list(view, field(item, "value")) : NULL;
    int type = spread ? spread->type : plain_value(view, item);
    if (!spread && !type) {
      return 0;
    }
    if (list) {
      plain_widen(view, list, type);
    }
  }
  return 1;
}

/* The largest size that the whole number N can have, or 0 when that is not known. */
static double plain_limit(PlainView *view, Tree *n) {
  double limit = 0;
  if (is(n, "Constant") && is(field(n, "value"), "int")) {
    limit = strtod(field(n, "value")->text, NULL);
    limit = limit < 1 ? 1 : limit;
  } else if (is(n, "Name")) {
    PlainName *name = plain_name(view, text(n, "id"));
    limit = name && name->kind == PV_VALUE ? name->limit : 0;
  } else if (!strcmp(plain_callee(n), "len")) {
    limit = 4294967296;
  } else if (is(n, "BinOp")) {
    Tree *op = field(n, "op");
    double left = plain_limit(view, field(n, "left"));
    double right = plain_limit(view, field(n, "right"));
    if (left && right) {
      limit = is(op, "Add") || is(op, "Sub") ? left + right
              : is(op, "Mult")               ? left * right
                                             : 0;
    }
  }
  return limit <= 9007199254740991 ? limit : 0;
}

/* A quotient of small whole numbers: exactly one float division, and never -0.0. */
static int plain_quotient(PlainView *view, Tree *n) {
  Tree *right = field(n, "right");
  return is(n, "BinOp") && is(field(n, "op"), "Div") && is(right, "Constant") &&
         is(field(right, "value"), "int") && strcmp(field(right, "value")->text, "0") &&
         plain_limit(view, right) && plain_value(view, field(n, "left")) == WHOLE &&
         plain_limit(view, field(n, "left"));
}

/* The digits of a format .1f to .9f, or 0. */
static int plain_decimals(Tree *spec) {
  Tree *part = field(spec, "values"), *value = field(part, "value");
  const char *digits =
      is(part, "Constant") && is(value, "str") && !more(part) ? value->text : "";
  return strlen(digits) == 5 && digits[1] == '.' && digits[2] >= '1' &&
                 digits[2] <= '9' && digits[3] == 'f'
             ? digits[2] - '0'
             : 0;
}

/* A text, a list or a truth. */
static int plain_test(PlainView *view, Tree *parent, Tree *n) {
  int type = plain_list(view, n) ? LIST : plain_value(view, n);
  if (type == LIST || type == TEXT) {
    plain_mark(view, parent, MEASURED);
  }
  return type == LIST || type == TEXT || type == TRUTH;
}

static Tree *plain_keyword(Tree *call, const char *name) {
  for (Tree *k = field(call, "keywords"); k; k = more(k)) {
    if (!strcmp(text(k, "arg"), name)) {
      return field(k, "value");
    }
  }
  return NULL;
}

static int plain_kind(PlainView *view, const char *name) {
  PlainName *found = plain_name(view, name);
  return found ? (int)found->kind : -1;
}

static int plain_uses(Tree *n, const char *name) {
  int uses = 0;
  for (; n; n = n->next) {
    uses += is(n, "Name") && !strcmp(text(n, "id"), name);
    uses += plain_uses(n->child, name);
  }
  return uses;
}

static Tree *plain_definition(Tree *n, const char *name) {
  for (; n; n = n->next) {
    Tree *found = is(n, "FunctionDef") && !strcmp(text(n, "name"), name)
                      ? n
                      : plain_definition(n->child, name);
    if (found) {
      return found;
    }
  }
  return NULL;
}

/* React calls the onChange of a text field with an event whose target has the text as
 * its value. Other inputs give other values. Marks those handlers. */
static void plain_listeners(PlainView *view, Tree *n) {
  for (; n; n = n->next) {
    plain_listeners(view, n->child);
    Tree *tag = field(n, "args"), *props = more(tag), *value = field(tag, "value");
    if (plain_kind(view, plain_callee(n)) != PV_ELEMENT || !is(tag, "Constant") ||
        !is(value, "str") ||
        (strcmp(value->text, "\"input\"") && strcmp(value->text, "\"textarea\"")) ||
        plain_kind(view, plain_callee(props)) != PV_NAMESPACE) {
      continue;
    }
    Tree *type = plain_keyword(props, "type"), *kind = field(type, "value");
    Tree *handler = plain_keyword(props, "onChange");
    if (type &&
        (!is(type, "Constant") || !is(kind, "str") ||
         !strcmp(kind->text, "\"checkbox\"") || !strcmp(kind->text, "\"radio\"") ||
         !strcmp(kind->text, "\"range\""))) {
      continue;
    }
    if (is(handler, "Name") && plain_uses(view->body, text(handler, "id")) == 1) {
      handler = plain_definition(view->body, text(handler, "id"));
    }
    if (is(handler, "Lambda") || is(handler, "FunctionDef")) {
      plain_mark(view, field(handler, "args"), LISTENS);
    }
  }
}

static int plain_call(PlainView *view, Tree *n) {
  Tree *items = field(n, "args"), *keyword = field(n, "keywords");
  Tree *function = field(n, "func");
  if (is(function, "Attribute")) {
    Tree *owner = field(function, "value");
    const char *method = text(function, "attr");
    if (keyword) {
      return 0;
    }
    if (!strcmp(method, "append") && count(items) == 1 && !is(items, "Starred")) {
      PlainState *list = plain_list(view, owner);
      return list && plain_items(view, items, list) ? OTHER : 0;
    }
    return !items && (!strcmp(method, "upper") || !strcmp(method, "lower")) &&
                   plain_value(view, owner) == TEXT
               ? TEXT
               : 0;
  }
  if (!is(function, "Name")) {
    return 0;
  }
  PlainName *callee = plain_name(view, text(function, "id"));
  if (!callee) {
    if (count(items) != 1 || keyword) {
      return 0;
    }
    if (!strcmp(text(function, "id"), "len")) {
      if (plain_list(view, items)) {
        plain_mark(view, n, LISTS);
        return WHOLE;
      }
      return plain_value(view, items) == TEXT ? WHOLE : 0;
    }
    int type = !strcmp(text(function, "id"), "str") ? plain_value(view, items) : 0;
    return type && !(type & ~(WHOLE | TEXT)) ? TEXT : 0;
  }
  if (callee->kind == PV_VALUE || callee->kind == PV_GONE ||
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
  if (callee->kind == PV_SETTER) {
    PlainState *held = callee->state->items, *list = plain_list(view, items);
    int type = held && list ? LIST : plain_value(view, items);
    if (held && list) {
      plain_join(view, held, list);
    }
    plain_widen(view, callee->state, type);
    return type ? OTHER : 0;
  }
  for (Tree *item = items; item && callee->kind == PV_FUNCTION; item = more(item)) {
    if (is(item, "Starred")) {
      return 0;
    }
  }
  return plain_items(view, items, NULL) ? OTHER : 0;
}

/* What the value can be, or 0 when the program needs Python's own rules for it. */
static int plain_value(PlainView *view, Tree *n) {
  Tree *value = field(n, "value");
  PlainState *list = plain_list(view, n);
  if (list) {
    /* Whoever gets the list can change it. */
    plain_widen(view, list, OTHER);
    return LIST;
  }
  if (is(n, "Attribute")) {
    Tree *event = field(value, "value");
    PlainName *name = is(value, "Attribute") && is(event, "Name")
                          ? plain_name(view, text(event, "id"))
                          : NULL;
    return name && name->kind == PV_VALUE && !name->state && name->type == EVENT &&
                   !strcmp(text(value, "attr"), "target") &&
                   !strcmp(text(n, "attr"), "value")
               ? TEXT
               : 0;
  }
  if (is(n, "Constant")) {
    return is(value, "str")        ? TEXT
           : is(value, "int")      ? WHOLE
           : is(value, "bool")     ? TRUTH
           : is(value, "NoneType") ? OTHER
                                   : 0;
  }
  if (is(n, "Name")) {
    PlainName *name = plain_name(view, text(n, "id"));
    if (!name || name->kind == PV_NAMESPACE || name->kind == PV_GONE ||
        name->type == EVENT) {
      return 0;
    }
    if (name->state && name->state->items) {
      plain_widen(view, name->state->items, OTHER);
    }
    if (name->kind == PV_FUNCTION) {
      /* A package can call it at once. */
      if (view->starting) {
        return 0;
      }
      plain_mark(view, name->definition, CALLED);
    } else if (name->kind == PV_SETTER) {
      plain_widen(view, name->state, OTHER);
    }
    return name->state && name->kind == PV_VALUE ? name->state->type : name->type;
  }
  if (is(n, "Lambda")) {
    if (view->starting || !plain_function(view, n)) {
      return 0;
    }
    plain_mark(view, n, CALLED);
    return OTHER;
  }
  if (is(n, "Call")) {
    return plain_call(view, n);
  }
  if (is(n, "JoinedStr")) {
    for (Tree *part = field(n, "values"); part; part = more(part)) {
      if (is(part, "FormattedValue") && atoi(text(part, "conversion")) < 0 &&
          plain_decimals(field(part, "format_spec"))) {
        if (!plain_quotient(view, field(part, "value"))) {
          return 0;
        }
        continue;
      }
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
      plain_mark(view, n, TEXTS);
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
      plain_mark(view, n, TEXTS);
      return TRUTH;
    }
    return type == WHOLE && (equal || is(op, "Lt") || is(op, "LtE") || is(op, "Gt") ||
                             is(op, "GtE"))
               ? TRUTH
               : 0;
  }
  if (is(n, "BoolOp")) {
    for (Tree *part = field(n, "values"); part; part = more(part)) {
      if (plain_value(view, part) != TRUTH) {
        return 0;
      }
    }
    return TRUTH;
  }
  if (is(n, "UnaryOp")) {
    if (is(field(n, "op"), "Not")) {
      return plain_test(view, n, field(n, "operand")) ? TRUTH : 0;
    }
    return is(field(n, "op"), "USub") && plain_value(view, field(n, "operand")) == WHOLE
               ? WHOLE
               : 0;
  }
  if (is(n, "IfExp")) {
    int body = plain_value(view, field(n, "body"));
    int other = plain_value(view, field(n, "orelse"));
    return plain_test(view, n, field(n, "test")) && body && other ? body | other : 0;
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
                    : !strcmp(module, "ziran.react") && !strcmp(name, "createElement")
                        ? PV_ELEMENT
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
  PlainState *state = plain_made(view, value);
  if (!is(start, "Starred") && (state->items = plain_list(view, start))) {
    plain_widen(view, state, LIST);
  }
  int type = state->items ? LIST : plain_value(view, start);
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

static int plain_statement(PlainView *view, Tree *n, int branch);

/* The start of a loop over a list, enumerate(list) or range(...). Its variables end up
 * without a value when nothing runs, so they are GONE after it. Returns -1 when the
 * list has no items so far. */
static int plain_loop(PlainView *view, Tree *n) {
  Tree *target = field(n, "target"), *iter = field(n, "iter");
  Tree *args = field(iter, "args");
  const char *callee = plain_callee(iter);
  double limit = 4294967296;
  if (*callee && !plain_name(view, callee) && !field(iter, "keywords")) {
    if (!strcmp(callee, "range")) {
      Tree *stop = more(args) ? more(args) : args;
      if (count(args) < 1 || count(args) > 2 || !is(target, "Name") ||
          plain_value(view, args) != WHOLE || plain_value(view, stop) != WHOLE) {
        return 0;
      }
      /* The loop counts in floats: from a small number it never gets past them. */
      double start = more(args) ? plain_limit(view, args) : 1;
      double end = plain_limit(view, stop);
      PlainName *name =
          start ? plain_bind(view, text(target, "id"), PV_VALUE, WHOLE) : NULL;
      if (name) {
        name->limit = end > start ? end : end ? start : 0;
      }
      return name != NULL;
    }
    Tree *names = field(target, "elts");
    if (!strcmp(callee, "enumerate") && is(target, "Tuple") && count(names) == 2 &&
        is(names, "Name") && is(more(names), "Name") && count(args) <= 2) {
      Tree *from = more(args);
      PlainName *index = from && !(is(from, "Constant") && plain_limit(view, from))
                             ? NULL
                             : plain_bind(view, text(names, "id"), PV_VALUE, WHOLE);
      if (!index) {
        return 0;
      }
      index->limit = limit + (from ? plain_limit(view, from) : 0);
      target = more(names);
      iter = args;
    }
  }
  PlainState *list = is(target, "Name") ? plain_list(view, iter) : NULL;
  if (!list) {
    return 0;
  }
  if (!list->type) {
    view->unknown = 1;
    return -1;
  }
  /* A list among the items is not known by its own items. */
  return plain_bind(view, text(target, "id"), PV_VALUE, list->type) != NULL;
}

static PlainState *plain_comprehension(PlainView *view, Tree *n) {
  Tree *loop = field(n, "generators");
  PlainName *outer = view->names;
  PlainState *list = plain_made(view, n);
  if (more(loop) || atoi(text(loop, "is_async"))) {
    return NULL;
  }
  int runs = plain_loop(view, loop);
  for (Tree *test = field(loop, "ifs"); test && runs > 0; test = more(test)) {
    runs = plain_value(view, test) == TRUTH;
  }
  if (runs > 0) {
    int type = is(field(n, "elt"), "Starred") ? 0 : plain_value(view, field(n, "elt"));
    plain_widen(view, list, type);
    runs = type;
  }
  view->names = outer;
  return runs ? list : NULL;
}

/* In a BRANCH a name could stay without a value. */
static int plain_statement(PlainView *view, Tree *n, int branch) {
  Tree *value = field(n, "value"), *target = field(n, "targets");
  if (is(n, "Pass") || is(n, "Break") || is(n, "Continue") ||
      (is(n, "Return") && !value)) {
    return 1;
  }
  if (is(n, "For")) {
    PlainName *outer = view->names;
    int runs = field(n, "orelse") ? 0 : plain_loop(view, n);
    for (Tree *s = field(n, "body"); s && runs > 0; s = more(s)) {
      runs = plain_statement(view, s, 0);
    }
    for (PlainName *name = view->names; name != outer; name = name->next) {
      if (name->kind != PV_VALUE && name->kind != PV_GONE) {
        return 0;
      }
      name->kind = PV_GONE;
    }
    return runs;
  }
  if (is(n, "Assign")) {
    if (branch || more(target)) {
      return 0;
    }
    if (is(target, "Tuple")) {
      return plain_state(view, n);
    }
    PlainState *list = is(target, "Name") ? plain_list(view, value) : NULL;
    int type = list ? LIST : is(target, "Name") ? plain_value(view, value) : 0;
    /* A function made in a loop can still read the name of that loop. */
    PlainName *made = type && !plain_name(view, text(target, "id"))
                          ? plain_bind(view, text(target, "id"), PV_VALUE, type)
                          : NULL;
    if (made) {
      made->items = list;
      made->limit = type == WHOLE ? plain_limit(view, value) : 0;
    }
    return made != NULL;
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
    return plain_test(view, n, field(n, "test"));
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
  if (!view->listened) {
    view->listened = 1;
    plain_listeners(view, view->body);
  }
  int type = plain_marked(view->p, args) == LISTENS ? EVENT : OTHER;
  for (Tree *a = field(args, "args"); a; a = more(a), type = OTHER) {
    if (field(a, "annotation") || !plain_bind(view, text(a, "arg"), PV_VALUE, type)) {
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
  PlainView view = {.p = p, .body = body};
  /* A setter can widen a state that was read before. */
  do {
    view.names = NULL;
    view.widened = view.unknown = 0;
    view.starting = 1;
    for (Tree *n = body; n; n = more(n)) {
      if (!(is(n, "ImportFrom") ? plain_import(&view, n)
                                : plain_statement(&view, n, 0))) {
        return 0;
      }
    }
  } while (view.widened);
  return !view.unknown;
}

/* What the loop N does with every item is written next, and then its end. Python sees
 * items that are added on the way, and functions made in the loop share its variable.
 */
static void plain_loop_start(Python *p, Tree *n) {
  Tree *target = field(n, "target"), *iter = field(n, "iter");
  Tree *args = field(iter, "args"), *index = NULL;
  const char *callee = plain_callee(iter);
  unsigned id = ++p->serial;
  if (!strcmp(callee, "range")) {
    emit(p, "for(let $at%u=", id);
    if (more(args)) {
      expr(p, args);
    } else {
      emit(p, "0");
    }
    emit(p, ",$stop%u=", id);
    expr(p, more(args) ? more(args) : args);
    emit(p, ";$at%u<$stop%u;$at%u++){$v_%s=$at%u;", id, id, id, text(target, "id"), id);
    return;
  }
  if (!strcmp(callee, "enumerate")) {
    index = field(target, "elts");
    target = more(index);
    iter = args;
  }
  emit(p, "const $list%u=", id);
  expr(p, iter);
  emit(p, ";for(let $at%u=0;$at%u<$list%u.length;$at%u++){", id, id, id, id);
  if (index) {
    emit(p, "$v_%s=$at%u", text(index, "id"), id);
    if (more(args)) {
      emit(p, "+");
      expr(p, more(args));
    }
    emit(p, ";");
  }
  emit(p, "$v_%s=$list%u[$at%u];", text(target, "id"), id, id);
}

static void plain_loop_statement(Python *p, Tree *n) {
  emit(p, "{");
  plain_loop_start(p, n);
  block(p, field(n, "body"));
  emit(p, "}}");
}

static void plain_tested(Python *p, Tree *parent, Tree *n) {
  emit(p, "(");
  expr(p, n);
  emit(p, plain_marked(p, parent) == MEASURED ? ").length!==0" : ")");
}

/* Writes what a plain view calculates. Its types are known here. */
static int plain_expression(Python *p, Tree *n) {
  if (is(n, "FormattedValue")) {
    Tree *value = field(n, "value");
    int decimals = plain_decimals(field(n, "format_spec"));
    if (decimals) {
      emit(p, "$fixed(");
      expr(p, field(value, "left"));
      emit(p, "/");
      expr(p, field(value, "right"));
      emit(p, ",%d)", decimals);
      return 1;
    }
    expr(p, value);
    return 1;
  }
  if (is(n, "Starred")) {
    emit(p, "...");
    expr(p, field(n, "value"));
    return 1;
  }
  if (is(n, "Attribute")) {
    expr(p, field(field(n, "value"), "value"));
    emit(p, ".target.value");
    return 1;
  }
  if (is(n, "ListComp")) {
    Tree *loop = field(n, "generators"), *target = field(loop, "target");
    Tree *names = is(target, "Tuple") ? field(target, "elts") : target;
    ScopePy local = {.parent = p->scope};
    p->scope = &local;
    emit(p, "(()=>{const $made=[];let ");
    for (Tree *a = names; a; a = is(target, "Tuple") ? more(a) : NULL) {
      bind_name(p, text(a, "id"), 1);
      lookup(p->scope, text(a, "id"))->parameter = 1;
      emit(p, "%s$v_%s", a == names ? "" : ",", text(a, "id"));
    }
    emit(p, ";");
    plain_loop_start(p, loop);
    for (Tree *test = field(loop, "ifs"); test; test = more(test)) {
      emit(p, "if(!");
      expr(p, test);
      emit(p, ")continue;");
    }
    emit(p, "$made.push(");
    expr(p, field(n, "elt"));
    emit(p, ");}return $made;})()");
    p->scope = local.parent;
    return 1;
  }
  if (is(n, "BoolOp")) {
    Tree *values = field(n, "values");
    emit(p, "(");
    for (Tree *part = values; part; part = more(part)) {
      emit(p, part == values ? "" : is(field(n, "op"), "And") ? "&&" : "||");
      expr(p, part);
    }
    emit(p, ")");
    return 1;
  }
  if (is(n, "Call") && is(field(n, "func"), "Attribute")) {
    Tree *function = field(n, "func");
    const char *method = text(function, "attr");
    int append = !strcmp(method, "append");
    emit(p, "(");
    expr(p, field(function, "value"));
    if (append) {
      emit(p, ".push(");
      expr(p, field(n, "args"));
      emit(p, "),null)");
    } else {
      emit(p, ".to%sCase())", !strcmp(method, "upper") ? "Upper" : "Lower");
    }
    return 1;
  }
  if (is(n, "Call") && !strcmp(plain_callee(n), "len")) {
    int list = plain_marked(p, n) == LISTS;
    emit(p, list ? "" : "Array.from(");
    expr(p, field(n, "args"));
    emit(p, list ? ".length" : ").length");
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
    int mark = plain_marked(p, n), texts = mark == TEXTS;
    Tree *op = field(n, "op");
    if (mark == LISTS) {
      emit(p, "[...");
      expr(p, field(n, "left"));
      emit(p, ",...");
      expr(p, field(n, "right"));
      emit(p, "]");
      return 1;
    }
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
    if (is(field(n, "op"), "Not")) {
      emit(p, "(!(");
      plain_tested(p, n, operand);
      emit(p, "))");
      return 1;
    }
    /* 0 has no sign in Python. */
    int number = is(operand, "Constant") && strcmp(field(operand, "value")->text, "0");
    emit(p, number ? "(-" : "$wholeSubtract(0,");
    expr(p, operand);
    emit(p, ")");
    return 1;
  }
  if (is(n, "IfExp")) {
    emit(p, "(");
    plain_tested(p, n, field(n, "test"));
    emit(p, "?");
    expr(p, field(n, "body"));
    emit(p, ":");
    expr(p, field(n, "orelse"));
    emit(p, ")");
    return 1;
  }
  return 0;
}
