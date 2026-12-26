#ifndef ZIRAN_OPERAND_KINDS_H
#define ZIRAN_OPERAND_KINDS_H

/* Which values an expression can have at run time. The runner computes with two
 * numbers or two BigInts, or joins and orders two strings, by itself. An operator whose
 * operands can be anything else names a function of the ECMAScript modules, and a
 * program links only the functions it needs.
 *
 * A declared type is no proof. `list[9]` is missing though the list holds
 * numbers, so a declared number is a number or nothing. */
enum {
  K_NUMBER = 1,
  K_STRING = 2,
  K_BOOL = 4,
  K_NOTHING = 8, /* null and undefined */
  K_OTHER = 16,
  K_BIGINT = 128,
  K_ALL = 31 | K_BIGINT,
  K_SEEN = 32,   /* On a symbol: every write has been collected. */
  K_ESCAPED = 64 /* On content: code that is not followed can reach it. */
};

/* The module with an operator's rules. */
enum { RULES_NONE, RULES_OPERANDS = 1, RULES_OPERATORS = 2 };

typedef struct {
  int rules;
  const char *name;
} OperandRule;

static Type *declared_member(Node *member);

static unsigned type_kinds(Type *type) {
  if (!type) {
    return K_ALL;
  }
  switch (type->kind) {
  case TYPE_UNION: {
    unsigned left = type_kinds(type->element);
    return left == K_ALL || type->element == type->result
               ? left
               : left | type_kinds(type->result);
  }
  case TYPE_LITERAL:
    return type_kinds(type->element);
  case ZX_NUMBER:
    return K_NUMBER | K_NOTHING;
  case ZX_STRING:
    return K_STRING | K_NOTHING;
  case ZX_BOOLEAN:
    return K_BOOL | K_NOTHING;
  case TYPE_BIGINT:
    return K_BIGINT | K_NOTHING;
  case ZX_VOID:
  case ZX_NULL:
    return K_NOTHING;
  default:
    return K_ALL;
  }
}

static int path_ends(const SourceModule *m, const char *extension) {
  size_t length = strlen(m->path), size = strlen(extension);
  return length > size && !strcmp(m->path + length - size, extension);
}

/* The values of an expression with a declared type. A Java primitive is never
 * missing. */
static unsigned declared_kinds(SourceModule *m, Type *type) {
  unsigned kinds = type_kinds(frontend_javascript(m) ? NULL : type);
  return !(kinds & (K_STRING | K_OTHER | K_BIGINT)) && kinds != K_NOTHING &&
                 path_ends(m, ".java")
             ? kinds & ~(unsigned)K_NOTHING
             : kinds;
}

static unsigned binary_kinds(int id, unsigned a, unsigned b) {
  if (!a || !b) {
    return 0;
  }
  if (id >= 6 && id <= 11) {
    return K_BOOL;
  }
  if (id == 17) {
    return K_NUMBER;
  }
  if (!id && (a == K_STRING || b == K_STRING)) {
    return K_STRING;
  }
  /* A BigInt with anything else is an error; an object may convert to one. */
  unsigned big = K_BIGINT | K_OTHER, both = a | b,
           kinds = a == K_BIGINT && b == K_BIGINT ? K_BIGINT
                   : a & big && b & big           ? K_NUMBER | K_BIGINT
                                                  : K_NUMBER;
  return kinds | (!id && both & (K_STRING | K_OTHER) ? K_STRING : 0);
}

static OperandRule binary_rule(int id, unsigned a, unsigned b, Node *right) {
  static const char *const names[] = {"add",        "subtract",     "multiply",
                                      "divide",     "remainder_of", "power",
                                      NULL,         NULL,           "less",
                                      "less_equal", "greater",      "greater_equal",
                                      "bit_and",    "bit_or",       "bit_xor",
                                      "shift_left", "shift_right",  "unsigned_right"};
  unsigned both = a | b;
  if (!a || !b || id == 6 || id == 7) {
    return (OperandRule){0};
  }
  if (both == K_NUMBER) {
    /* IEEE 754 gives 1 ** NaN and 1 ** Infinity the value 1, ECMAScript NaN. */
    return id == 5 && !(right && right->kind == N_NUMBER)
               ? (OperandRule){RULES_OPERANDS, names[id]}
               : (OperandRule){0};
  }
  int order = id >= 8 && id <= 11;
  if (both == K_STRING && (!id || order)) {
    return (OperandRule){0};
  }
  if (both == K_BIGINT && id != 17) {
    return (OperandRule){0};
  }
  int text = both & K_STRING;
  if ((both & (K_OTHER | K_BIGINT)) ||
      (text && id && !(order && !(both & (K_NUMBER | K_BOOL))))) {
    return (OperandRule){RULES_OPERATORS, names[id]};
  }
  if (!id && (a == K_STRING || b == K_STRING)) {
    /* One operand is text and the other a primitive, which converts to text. */
    return (OperandRule){0};
  }
  return (OperandRule){RULES_OPERANDS, text && !id ? "join" : names[id]};
}

/* ID counts like the runner's selectors: 1 minus, 2 plus and 3 complement. */
static OperandRule unary_rule(int id, unsigned a) {
  static const char *const names[] = {NULL, "negate", "numeric", "invert"};
  return !id || !a || a == K_NUMBER || (a == K_BIGINT && id != 2) ? (OperandRule){0}
         : a & (K_OTHER | K_STRING | K_BIGINT)
             ? (OperandRule){RULES_OPERATORS, names[id]}
             : (OperandRule){RULES_OPERANDS, names[id]};
}

static int named_in(const char *name, const char *list) {
  char word[32];
  int length = snprintf(word, sizeof word, " %s ", name);
  return length > 0 && length < (int)sizeof word && strstr(list, word);
}

static unsigned expression_kinds(SourceModule *m, Node *n);
static int record_member(SourceModule *m, Node *n, unsigned *kinds);
static int array_elements(SourceModule *m, Node *n, unsigned *elements);
static int arrow_callback(Node *function, int most);
static unsigned callback_result(SourceModule *m, Node *function);

/* The function that a name always means, or NULL. */
static Node *named_function(Symbol *symbol) {
  Node *n = symbol && !symbol->written ? symbol->declaration : NULL;
  if (n && n->kind == N_BIND && !(n->flags & F_VAR)) {
    n = n->a && n->a->kind == N_NAME ? n->b : NULL;
  }
  return n && n->kind == N_FUNCTION && !(n->flags & (F_ASYNC | F_GENERATOR | F_CLASS))
             ? n
             : NULL;
}

/* The variable of a signal that only `name.value` uses, for that expression. */
static Symbol *signal_value(Node *n) {
  n = frontend_reference(n);
  if (n->kind != N_GET || !n->text || strcmp(n->text, "value") ||
      n->a->kind != N_NAME) {
    return NULL;
  }
  Symbol *symbol = frontend_resolve(n->a->symbol);
  Node *bind = symbol && !symbol->written ? symbol->declaration : NULL;
  return bind && bind->kind == N_BIND && bind->b && bind->b->kind == N_CALL &&
                 !(bind->flags & F_VAR) && bind->a && bind->a->kind == N_NAME &&
                 frontend_builtin(bind->b->a) == ZX_BUILTIN_SIGNAL &&
                 (symbol->content & (K_SEEN | K_ESCAPED)) == K_SEEN
             ? symbol
             : NULL;
}

/* A function's declared result is checked when it returns. */
static unsigned call_kinds(SourceModule *m, Node *n) {
  Node *callee = frontend_reference(n->a);
  if ((n->flags & (F_CONSTRUCT | F_OPTIONAL)) || (callee->flags & F_OPTIONAL)) {
    return K_ALL;
  }
  if (callee->kind == N_NAME) {
    Symbol *symbol = frontend_resolve(callee->symbol);
    Node *function = symbol && !symbol->written ? symbol->declaration : NULL;
    if (function && function->kind == N_FUNCTION && function->annotation &&
        !frontend_javascript_source(function->source) &&
        !(function->flags & (F_ASYNC | F_GENERATOR | F_CLASS)) && !n->loose &&
        callee->type && callee->type->kind == ZX_FUNCTION) {
      unsigned kinds = type_kinds(callee->type->result);
      return kinds == (K_NUMBER | K_NOTHING) ? K_NUMBER
             : kinds == (K_BOOL | K_NOTHING) ? K_BOOL
                                             : kinds;
    }
    if (named_function(symbol) && (symbol->content & K_SEEN)) {
      return symbol->content & K_ALL;
    }
    switch (frontend_builtin(callee)) {
    case ZX_BUILTIN_NUMBER:
    case ZX_BUILTIN_PARSE_INT:
    case ZX_BUILTIN_PARSE_FLOAT:
      return K_NUMBER;
    case ZX_BUILTIN_STRING:
      return K_STRING;
    case ZX_BUILTIN_BIGINT:
      return K_BIGINT;
    default:
      return K_ALL;
    }
  }
  if (callee->kind != N_GET || !callee->text) {
    return K_ALL;
  }
  Symbol *space =
      callee->a->kind == N_NAME ? frontend_resolve(callee->a->symbol) : NULL;
  if (space && space->builtin == -2 && !strcmp(space->name, "Math")) {
    return K_NUMBER;
  }
  unsigned owner = expression_kinds(m, callee->a);
  /* The call itself fails on a missing receiver. */
  if ((owner & ~K_NOTHING) == K_STRING) {
    if (named_in(callee->text,
                 " charCodeAt indexOf lastIndexOf search localeCompare ")) {
      return K_NUMBER;
    }
    if (named_in(callee->text,
                 " charAt concat normalize padEnd padStart repeat replace replaceAll "
                 "slice substr substring toLowerCase toUpperCase toString trim trimEnd "
                 "trimStart ")) {
      return K_STRING;
    }
  }
  if ((owner & ~K_NOTHING) == K_NUMBER &&
      named_in(callee->text,
               " toExponential toFixed toLocaleString toPrecision toString ")) {
    return K_STRING;
  }
  unsigned elements;
  if (array_elements(m, callee->a, &elements)) {
    const char *name = callee->text;
    if (named_in(name, " indexOf lastIndexOf findIndex findLastIndex push unshift ")) {
      return K_NUMBER;
    }
    if (named_in(name, " includes some every ")) {
      return K_BOOL;
    }
    if (named_in(name, " join toString ")) {
      return K_STRING;
    }
    if (named_in(name, " at find findLast pop shift ")) {
      return elements | K_NOTHING;
    }
    if (!strcmp(name, "forEach")) {
      return K_NOTHING;
    }
    if (named_in(name, " map filter slice sort reverse toSorted toReversed fill "
                       "copyWithin splice concat ")) {
      return K_OTHER;
    }
    Node *function = n->items ? frontend_reference(n->items) : NULL;
    if (named_in(name, " reduce reduceRight ") && arrow_callback(function, 3)) {
      return callback_result(m, function) |
             (n->items->next ? expression_kinds(m, n->items->next) : elements);
    }
  }
  return K_ALL;
}

/* `text.length` and `list.length` are numbers unless a cast gave the wrong type,
 * which the runner reports. */
static int length_read(SourceModule *m, Node *n) {
  if (n->kind != N_GET || !n->text || strcmp(n->text, "length") ||
      (n->flags & F_OPTIONAL)) {
    return 0;
  }
  unsigned elements;
  if ((expression_kinds(m, n->a) & ~K_NOTHING) == K_STRING ||
      array_elements(m, n->a, &elements)) {
    return 1;
  }
  Type *owner = frontend_javascript(m) ? NULL : n->a->type;
  return owner && owner->kind == ZX_ARRAY;
}

/* An operator that reads and writes a property reads it without a check. */
static unsigned operand_kinds(SourceModule *m, Node *owner, Node *n) {
  Node *target = frontend_reference(n);
  int update = owner->kind == N_BINARY
                   ? n == owner->a && parse_assignment_operator(owner->text)
                   : !strcmp(owner->text, "++") || !strcmp(owner->text, "--");
  return update && (target->kind == N_GET || target->kind == N_INDEX) &&
                 !signal_value(target)
             ? declared_kinds(m, n->type)
             : expression_kinds(m, n);
}

/* A variable that always holds a typed array of numbers. */
static int numeric_array(SourceModule *m, Node *n) {
  n = frontend_reference(n);
  Symbol *symbol = n->kind == N_NAME ? frontend_resolve(n->symbol) : NULL;
  Node *bind = symbol && !symbol->written && !m->script ? symbol->declaration : NULL;
  if (!bind || bind->kind != N_BIND || (bind->flags & F_VAR) || !bind->b) {
    return 0;
  }
  Node *made = frontend_reference(bind->b);
  Node *type = made->kind == N_CALL && (made->flags & F_CONSTRUCT) ? made->a : NULL;
  Symbol *constructor =
      type && type->kind == N_NAME ? frontend_resolve(type->symbol) : NULL;
  return constructor && constructor->builtin == -2 &&
         named_in(constructor->name,
                  " Int8Array Uint8Array Uint8ClampedArray Int16Array "
                  "Uint16Array Int32Array Uint32Array Float32Array "
                  "Float64Array ");
}

static unsigned uncapped_kinds(SourceModule *m, Node *n) {
  double value;
  switch (n->kind) {
  case N_NUMBER:
    return K_NUMBER;
  case N_STRING:
    return K_STRING;
  case N_BOOL:
    return K_BOOL;
  case N_NULL:
  case N_UNDEFINED:
    return K_NOTHING;
  case N_ARRAY:
  case N_OBJECT:
  case N_FUNCTION:
  case N_REGEXP:
  case N_JSX:
    return K_OTHER;
  case N_BIGINT:
    return K_BIGINT;
  case N_CAST:
  case N_NON_NULL:
    return expression_kinds(m, n->a);
  case N_CONDITIONAL:
    return expression_kinds(m, n->b) | expression_kinds(m, n->c);
  case N_NAME: {
    Symbol *symbol = frontend_resolve(n->symbol);
    if (symbol && symbol->builtin == FRONTEND_GLOBAL_CONSTANT) {
      return !strcmp(symbol->name, "undefined") ? K_NOTHING : K_NUMBER;
    }
    unsigned kinds = symbol && (symbol->kinds & K_SEEN) ? symbol->kinds : K_ALL;
    return kinds & K_ALL & ~(unsigned)n->excluded;
  }
  case N_GET:
  case N_INDEX: {
    if (frontend_math_constant(n, &value) || length_read(m, n)) {
      return K_NUMBER;
    }
    Symbol *signal = signal_value(n);
    if (signal) {
      return signal->content & K_ALL;
    }
    unsigned member;
    if (record_member(m, n, &member)) {
      return member;
    }
    /* An element, or nothing past the end. */
    if (n->kind == N_INDEX && !(n->flags & F_OPTIONAL) &&
        !(expression_kinds(m, n->b) & ~(unsigned)K_NUMBER)) {
      if (array_elements(m, n->a, &member)) {
        return member | K_NOTHING;
      }
      if (numeric_array(m, n->a)) {
        return K_NUMBER | K_NOTHING;
      }
    }
    /* The read checks a declared number or boolean. */
    Type *type = frontend_javascript(m) ? NULL : declared_member(n);
    int kind = type ? signature_kind(type) : TYPE_UNKNOWN;
    return kind == ZX_NUMBER ? K_NUMBER : kind == ZX_BOOLEAN ? K_BOOL : K_ALL;
  }
  case N_CALL:
    return call_kinds(m, n);
  case N_UNARY:
  case N_POSTFIX: {
    const char *op = n->text;
    if (op[0] == '[') {
      return K_ALL;
    }
    if (!strcmp(op, "!") || !strcmp(op, "delete")) {
      return K_BOOL;
    }
    if (!strcmp(op, "typeof")) {
      return K_STRING;
    }
    if (!strcmp(op, "void")) {
      return K_NOTHING;
    }
    if (!strcmp(op, "+")) {
      return K_NUMBER;
    }
    unsigned kinds = operand_kinds(m, n, n->a);
    return !kinds || kinds == K_BIGINT    ? kinds
           : kinds & (K_OTHER | K_BIGINT) ? K_NUMBER | K_BIGINT
                                          : K_NUMBER;
  }
  case N_BINARY: {
    const char *op = n->text;
    unsigned a, b;
    if (!strcmp(op, "=") || !strcmp(op, ",")) {
      return expression_kinds(m, n->b);
    }
    if (!strcmp(op, "in") || !strcmp(op, "instanceof")) {
      return K_BOOL;
    }
    a = operand_kinds(m, n, n->a);
    b = expression_kinds(m, n->b);
    if (!strncmp(op, "&&", 2)) {
      return a | b;
    }
    if (!strncmp(op, "||", 2) || !strncmp(op, "??", 2)) {
      return (a & ~(unsigned)K_NOTHING) | b;
    }
    char name[8] = {0};
    size_t length = strlen(op);
    if (parse_assignment_operator(op)) {
      length--;
    }
    if (length >= sizeof name) {
      return K_ALL;
    }
    memcpy(name, op, length);
    int id = binary_id(name);
    return id < 0 ? K_ALL : id > 17 ? K_BOOL : binary_kinds(id, a, b);
  }
  default:
    return K_ALL;
  }
}

static unsigned expression_kinds(SourceModule *m, Node *n) {
  unsigned kinds = uncapped_kinds(m, n);
  if (!kinds || !n->type) {
    return kinds;
  }
  unsigned declared = declared_kinds(m, n->type);
  return kinds & declared ? kinds & declared : declared;
}

/* What the tests around a name say about a variable that is never assigned. */
typedef struct Narrowed {
  const Symbol *symbol;
  unsigned excluded;
  const struct Narrowed *outer;
} Narrowed;

enum { NARROWED_TESTS = 8 };

typedef struct {
  Narrowed items[NARROWED_TESTS];
  int count;
  const Narrowed *last;
} NarrowedTests;

static void exclude_kinds(NarrowedTests *tests, Node *name, unsigned excluded) {
  Symbol *symbol = name->kind == N_NAME ? frontend_resolve(name->symbol) : NULL;
  if (!excluded || !symbol || symbol->written || tests->count == NARROWED_TESTS ||
      (symbol->declaration && (symbol->declaration->flags & F_VAR))) {
    return;
  }
  Narrowed *item = &tests->items[tests->count++];
  *item = (Narrowed){symbol, excluded, tests->last};
  tests->last = item;
}

/* The kinds that `typeof value === NAME` rules out, or its opposite. */
static unsigned typeof_excludes(const char *name, int same) {
  unsigned kind = !strcmp(name, "number")      ? K_NUMBER
                  : !strcmp(name, "string")    ? K_STRING
                  : !strcmp(name, "boolean")   ? K_BOOL
                  : !strcmp(name, "bigint")    ? K_BIGINT
                  : !strcmp(name, "undefined") ? K_NOTHING
                  : !strcmp(name, "object")    ? K_OTHER | K_NOTHING
                                               : K_OTHER;
  if (same) {
    return K_ALL & ~kind;
  }
  return kind & (K_NUMBER | K_STRING | K_BOOL | K_BIGINT);
}

/* Adds what holds after TEST came out as TRUTH. */
static void test_narrows(NarrowedTests *tests, Node *test, int truth) {
  test = frontend_reference(test);
  if (test->kind == N_NAME) {
    exclude_kinds(tests, test, truth ? K_NOTHING : 0);
    return;
  }
  if (test->kind == N_UNARY && !strcmp(test->text, "!")) {
    test_narrows(tests, test->a, !truth);
    return;
  }
  if (test->kind != N_BINARY) {
    return;
  }
  const char *op = test->text;
  if (!strcmp(op, truth ? "&&" : "||")) {
    test_narrows(tests, test->a, truth);
    test_narrows(tests, test->b, truth);
    return;
  }
  int equal = !strcmp(op, "===") || !strcmp(op, "==");
  if (!equal && strcmp(op, "!==") && strcmp(op, "!=")) {
    return;
  }
  Node *a = frontend_reference(test->a), *b = frontend_reference(test->b);
  int same = equal == truth;
  if (a->kind == N_UNARY && !strcmp(a->text, "typeof") && b->kind == N_STRING) {
    exclude_kinds(tests, frontend_reference(a->a), typeof_excludes(b->text, same));
  } else if (b->kind == N_NULL || b->kind == N_UNDEFINED) {
    exclude_kinds(tests, a,
                  same              ? K_ALL & ~(unsigned)K_NOTHING
                  : strlen(op) == 2 ? K_NOTHING
                                    : 0);
  }
}

/* Whether nothing after the statement runs. */
static int leaves(const Node *n) {
  while (n && n->kind == N_BLOCK) {
    n = n->items;
    while (n && n->next) {
      n = n->next;
    }
  }
  return n && (n->kind == N_RETURN || n->kind == N_THROW || n->kind == N_BREAK ||
               n->kind == N_CONTINUE);
}

static void narrow_names(Node *n, const Narrowed *known);

static void narrow_after(Node *n, Node *test, int truth, const Narrowed *known) {
  NarrowedTests tests = {.last = known};
  if (n) {
    test_narrows(&tests, test, truth);
    narrow_names(n, tests.last);
  }
}

static void narrow_items(Node *n, const Narrowed *known) {
  for (; n; n = n->next) {
    narrow_names(n, known);
    if (n->kind == N_IF && !n->c && leaves(n->b)) {
      NarrowedTests tests = {.last = known};
      test_narrows(&tests, n->a, 0);
      if (tests.count) {
        narrow_items(n->next, tests.last);
        return;
      }
    }
  }
}

static void narrow_names(Node *n, const Narrowed *known) {
  switch (n->kind) {
  case N_NAME: {
    const Symbol *symbol = known ? frontend_resolve(n->symbol) : NULL;
    for (; known; known = known->outer) {
      if (known->symbol == symbol) {
        n->excluded |= (unsigned char)known->excluded;
      }
    }
    return;
  }
  case N_IF:
  case N_CONDITIONAL:
    narrow_names(n->a, known);
    narrow_after(n->b, n->a, 1, known);
    narrow_after(n->c, n->a, 0, known);
    return;
  case N_WHILE:
    narrow_names(n->a, known);
    narrow_after(n->b, n->a, 1, known);
    return;
  case N_BINARY:
    if (!strcmp(n->text, "&&") || !strcmp(n->text, "||")) {
      narrow_names(n->a, known);
      narrow_after(n->b, n->a, n->text[0] == '&', known);
      return;
    }
    break;
  }
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    narrow_names(child, known);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      narrow_names(rest[i], known);
    }
  }
  narrow_items(n->items, known);
}

/* Collects what is stored in each variable until nothing changes. */
/* The first walk fixes the order and lexical targets of writes. Later rounds
 * still read live symbol, record, array and type information at each write.
 * Constant contributions are already present because updates only add bits. */
typedef enum {
  KIND_VALUE,
  KIND_CONTENT,
  KIND_ASSIGN,
  KIND_SIGNAL,
  KIND_PARAMETERS,
  KIND_ARROW,
  KIND_ELEMENTS
} KindAction;

typedef struct KindUpdate {
  SourceModule *module;
  Node *node;
  Symbol *symbol;
  KindAction action;
} KindUpdate;

typedef struct KindBatch {
  struct KindBatch *next;
  size_t count;
  KindUpdate updates[128];
} KindBatch;

typedef struct {
  Arena scratch;
  KindBatch *first, *last;
  Frontend *frontend;
  SourceModule *module;
  Symbol *named;    /* The variable whose initializer comes next. */
  Symbol *function; /* The enclosing function, when its name always means it. */
  struct KindRecord *records;
  struct KindArray *arrays;
  Node *callback; /* The arrow callback whose parameters an array method gives. */
  int changed;
  unsigned rules;
} KindScan;

typedef void KindVisit(KindScan *, Node *);

static void visit_children(KindScan *scan, Node *n, KindVisit *visit) {
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    visit(scan, child);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      visit(scan, rest[i]);
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    visit(scan, item);
  }
}

static void add_content(KindScan *scan, Symbol *symbol, unsigned kinds) {
  if (symbol && (symbol->content | kinds) != symbol->content) {
    symbol->content |= kinds;
    scan->changed = 1;
  }
}

static void escape(KindScan *scan, Symbol *symbol) {
  add_content(scan, frontend_resolve(symbol), K_ESCAPED);
}

/* Everything a module exports, for importers that are not followed. */
static void escape_exports(KindScan *scan, SourceModule *m) {
  for (Node *n = m && m->tree ? m->tree->items : NULL; n; n = n->next) {
    if (n->kind != N_EXPORT && !(n->flags & F_EXPORT)) {
      continue;
    }
    escape(scan, n->symbol);
    for (Node *item = n->kind == N_FUNCTION ? NULL : n->items; item;
         item = item->next) {
      escape(scan, item->symbol);
      if (item->a && item->a->kind == N_NAME) {
        escape(scan, item->a->symbol);
      }
    }
  }
}

static int followed_call(Node *n) {
  if (n->a->kind != N_NAME || (n->flags & (F_CONSTRUCT | F_OPTIONAL))) {
    return 0;
  }
  for (Node *item = n->items; item; item = item->next) {
    if (item->flags & F_SPREAD) {
      return 0;
    }
  }
  return named_function(frontend_resolve(n->a->symbol)) != NULL;
}

/* A JSX tag naming a component rather than an element of the platform. */
static int component_tag(Node *n) {
  return n->text && n->text[0] && !(n->text[0] >= 'a' && n->text[0] <= 'z');
}

/* Whether a component tag makes an element that stores the component, instead
 * of calling it with its properties. */
static int components_as_values(KindScan *scan) {
  return frontend_jsx_runtime(scan->frontend) != NULL ||
         frontend_jsx_components(scan->frontend);
}

/* The function a JSX tag calls with its properties, or NULL. */
static Node *jsx_function(KindScan *scan, Node *n, Symbol **symbol) {
  if (n->kind != N_JSX || n->b || !component_tag(n) || components_as_values(scan)) {
    return NULL;
  }
  *symbol = frontend_resolve(frontend_find(n->scope, n->text, 0));
  return named_function(*symbol);
}

/* A signal or function used other than by `name.value` or a plain call can be
 * written or called by any code. */
static void scan_escapes(KindScan *scan, Node *n) {
  if (n->kind == N_IMPORT || (n->kind == N_EXPORT && !(n->flags & F_DEFAULT))) {
    return;
  }
  if ((n->kind == N_NAME || n->kind == N_OBJECT) && n->symbol &&
      n->symbol->namespace_module) {
    escape_exports(scan, n->symbol->namespace_module);
  }
  if (n->kind == N_NAME) {
    escape(scan, n->symbol);
    return;
  }
  if ((n->kind == N_BIND || n->kind == N_PARAM) && n->a && n->a->kind == N_NAME) {
    if (n->b) {
      scan_escapes(scan, n->b);
    }
    return;
  }
  if (n->kind == N_GET && n->text && !strcmp(n->text, "value") &&
      n->a->kind == N_NAME) {
    return;
  }
  if (n->kind == N_JSX &&
      (n->b || !n->text || !named_in(n->text, " meter progress "))) {
    /* A control can write to the signal it shows. */
    for (Node *prop = n->items; prop; prop = prop->next) {
      Node *value = prop->a ? frontend_reference(prop->a) : NULL;
      if (value && value->kind == N_GET && value->a->kind == N_NAME) {
        escape(scan, value->a->symbol);
      }
    }
  }
  if (n->kind == N_CALL && followed_call(n)) {
    for (Node *item = n->items; item; item = item->next) {
      scan_escapes(scan, item);
    }
    return;
  }
  if (n->kind == N_JSX && !n->b && component_tag(n) && components_as_values(scan)) {
    /* The renderer calls a component that an element stores as its tag. */
    escape(scan, frontend_find(n->scope, n->text, 0));
  }
  visit_children(scan, n, scan_escapes);
}

static void add_kinds(KindScan *scan, Symbol *symbol, unsigned kinds) {
  symbol = frontend_resolve(symbol);
  if (symbol && (symbol->kinds | kinds) != symbol->kinds) {
    symbol->kinds |= kinds;
    scan->changed = 1;
  }
}

static void add_unknown(KindScan *scan, Node *n) {
  if (!n) {
    return;
  }
  if (n->kind == N_NAME) {
    add_kinds(scan, n->symbol, K_ALL);
    return;
  }
  add_unknown(scan, n->a);
  add_unknown(scan, n->b);
  add_unknown(scan, n->c);
  add_unknown(scan, n->d);
  for (Node *item = n->items; item; item = item->next) {
    add_unknown(scan, item);
  }
}

/* Whether every call of the function is known. */
static int closed_function(SourceModule *m, Symbol *symbol, Node *function) {
  return symbol && !m->script && named_function(symbol) == function &&
         !(symbol->content & K_ESCAPED) &&
         !(function->items && function->items->a &&
           function->items->a->kind == N_NAME &&
           !strcmp(function->items->a->text, "this"));
}

/* A parameter that its function only reads as `p.name`, where every call passes
 * an object literal or a component's JSX properties. A member then holds what
 * those give it, or nothing where a call leaves it out. Anything else, such as
 * a write, a computed name, a method call, a spread or another argument, makes
 * the parameter a value of any kind again. */
typedef struct KindRecord KindRecord;

typedef struct KindSite {
  SourceModule *module;
  Node *argument; /* An object literal or a component's JSX element. */
  struct KindSite *next;
} KindSite;

typedef struct MemberKinds {
  const char *name;
  unsigned kinds;
  struct MemberKinds *next;
} MemberKinds;

struct KindRecord {
  SourceModule *module;
  Symbol *function;
  Node *node;
  int refuted;
  KindSite *sites;
  MemberKinds *members; /* Each member read, with what the calls give it. */
  KindRecord *next;     /* All records, for the scan. */
};

static void refute(Symbol *symbol) {
  if (symbol && symbol->record) {
    symbol->record->refuted = 1;
  }
}

/* Members that every object reaches through Object.prototype. */
static int prototype_member(const char *name) {
  return named_in(name, " constructor toString toLocaleString valueOf hasOwnProperty "
                        "isPrototypeOf propertyIsEnumerable __proto__ __defineGetter__ "
                        "__defineSetter__ __lookupGetter__ __lookupSetter__ ");
}

static void find_records(KindScan *scan, Node *n) {
  Symbol *symbol = n->kind == N_FUNCTION ? frontend_resolve(n->symbol) : NULL;
  if (n->kind == N_BIND && n->a && n->a->kind == N_NAME && n->b &&
      n->b->kind == N_FUNCTION) {
    symbol = frontend_resolve(n->a->symbol);
  }
  Node *function = symbol ? named_function(symbol) : NULL;
  if (function && (function == n || function == n->b)) {
    for (Node *p = function->items; p; p = p->next) {
      Symbol *parameter =
          p->a && p->a->kind == N_NAME ? frontend_resolve(p->a->symbol) : NULL;
      if (!parameter || parameter->record || p->b || (p->flags & F_REST) ||
          !strcmp(p->a->text, "this")) {
        continue;
      }
      KindRecord *record = source_alloc(&scan->frontend->arena, sizeof *record);
      *record = (KindRecord){.module = scan->module,
                             .function = symbol,
                             .node = function,
                             .next = scan->records};
      parameter->record = record;
      scan->records = record;
    }
  }
  visit_children(scan, n, find_records);
}

static void add_site(KindScan *scan, Symbol *parameter, Node *argument) {
  KindRecord *record = parameter ? parameter->record : NULL;
  if (!record) {
    return;
  }
  int plain = argument &&
              (argument->kind == N_JSX || (argument->kind == N_OBJECT && !argument->a &&
                                           !argument->b && !argument->symbol));
  for (Node *item = plain && argument->kind == N_OBJECT ? argument->items : NULL; item;
       item = item->next) {
    plain &= !(item->flags & F_SPREAD) && !item->b && !item->c && item->a && item->text;
  }
  for (Node *item = plain && argument->kind == N_JSX ? argument->items : NULL; item;
       item = item->next) {
    plain &= !(item->flags & F_SPREAD) && item->a && item->text;
  }
  if (!plain) {
    record->refuted = 1;
    return;
  }
  KindSite *site = source_alloc(&scan->frontend->arena, sizeof *site);
  *site =
      (KindSite){.module = scan->module, .argument = argument, .next = record->sites};
  record->sites = site;
}

/* Records each call's arguments and refutes every other use of a parameter. */
static void record_uses(KindScan *scan, Node *n, Node *parent, Node *outer,
                        Node *function) {
  if (n->kind == N_NAME) {
    Symbol *symbol = frontend_resolve(n->symbol);
    if (n->text && !strcmp(n->text, "arguments")) {
      /* The arguments object can replace or change a parameter. */
      for (Node *p = function ? function->items : NULL; p; p = p->next) {
        if (p->a && p->a->kind == N_NAME) {
          refute(frontend_resolve(p->a->symbol));
        }
      }
    }
    if (!symbol || !symbol->record ||
        (parent && parent->kind == N_PARAM && parent->a == n)) {
      return;
    }
    int read = parent && parent->kind == N_GET && parent->a == n && parent->text &&
               !(outer && outer->kind == N_CALL && outer->a == parent) &&
               !(outer && outer->kind == N_BINARY && outer->a == parent &&
                 parse_assignment_operator(outer->text)) &&
               !(outer && (outer->kind == N_UNARY || outer->kind == N_POSTFIX) &&
                 (!strcmp(outer->text, "++") || !strcmp(outer->text, "--") ||
                  !strcmp(outer->text, "delete")));
    if (!read) {
      refute(symbol);
      return;
    }
    MemberKinds **member = &symbol->record->members;
    while (*member && strcmp((*member)->name, parent->text)) {
      member = &(*member)->next;
    }
    if (!*member && !prototype_member(parent->text)) {
      *member = source_alloc(&scan->frontend->arena, sizeof **member);
      **member = (MemberKinds){.name = parent->text};
    }
    return;
  }
  if (n->kind == N_FUNCTION && !(n->flags & F_ARROW)) {
    function = n;
  }
  if (n->kind == N_CALL && followed_call(n)) {
    Node *callee = named_function(frontend_resolve(n->a->symbol)), *argument = n->items;
    for (Node *p = callee->items; p; p = p->next) {
      if (p->a && p->a->kind == N_NAME) {
        add_site(scan, frontend_resolve(p->a->symbol), argument);
      }
      argument = argument ? argument->next : NULL;
    }
  }
  Symbol *component = NULL;
  Node *callee = jsx_function(scan, n, &component);
  for (Node *p = callee ? callee->items : NULL; p; p = p->next) {
    if (p->a && p->a->kind == N_NAME) {
      add_site(scan, frontend_resolve(p->a->symbol), p == callee->items ? n : NULL);
    }
  }
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    record_uses(scan, child, n, parent, function);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      record_uses(scan, rest[i], n, parent, function);
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    record_uses(scan, item, n, parent, function);
  }
}

/* Whether N is a function's arguments, or an argument by its number. */
static int names_arguments(Node *n, Symbol *arguments) {
  n = n->kind == N_INDEX || n->kind == N_GET ? n->a : n;
  return n->kind == N_NAME && frontend_resolve(n->symbol) == arguments;
}

/* Whether a program can tell the arguments object from the list of arguments. It cannot
 * when it only reads the length, one argument by its number, or all in turn. */
static int needs_arguments_object(SourceModule *m, Node *n, Symbol *arguments) {
  int changes =
      n->kind == N_CALL ||
      (n->kind == N_BINARY && parse_assignment_operator(n->text)) ||
      n->kind == N_POSTFIX ||
      (n->kind == N_UNARY && (!strcmp(n->text, "++") || !strcmp(n->text, "--") ||
                              !strcmp(n->text, "delete")));
  if (n->a && changes && names_arguments(n->a, arguments)) {
    return 1; /* Also a call, which gives the object as its receiver. */
  }
  if (n->a && names_arguments(n, arguments) &&
      (n->kind == N_GET
           ? n->text && !strcmp(n->text, "length")
           : n->kind == N_INDEX && expression_kinds(m, n->b) == K_NUMBER)) {
    return n->kind == N_INDEX && needs_arguments_object(m, n->b, arguments);
  }
  if (n->kind == N_NAME) {
    return frontend_resolve(n->symbol) == arguments && !(n->flags & F_SPREAD);
  }
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    if (needs_arguments_object(m, child, arguments)) {
      return 1;
    }
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    int in_turn = !i && n->kind == N_FOR_OF && rest[0] && rest[0]->kind == N_NAME;
    if (rest[i] && !in_turn && needs_arguments_object(m, rest[i], arguments)) {
      return 1;
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    if (needs_arguments_object(m, item, arguments)) {
      return 1;
    }
  }
  return 0;
}

/* What one call gives a member. */
static unsigned site_member(KindSite *site, const char *name) {
  Node *value = NULL;
  if (site->argument->kind == N_JSX && !strcmp(name, "children")) {
    return K_OTHER; /* The list of the element's children. */
  }
  for (Node *item = site->argument->items; item; item = item->next) {
    if (!strcmp(item->text, name)) {
      value = item->a; /* A later one replaces an earlier one. */
    }
  }
  return value ? expression_kinds(site->module, value) : K_NOTHING;
}

static int known_record(KindRecord *record) {
  return record && !record->refuted &&
         closed_function(record->module, record->function, record->node);
}

/* What a member read of a record parameter holds so far. */
static int record_member(SourceModule *m, Node *n, unsigned *kinds) {
  Node *base = n->kind == N_GET && n->text ? n->a : NULL;
  Symbol *symbol = base && base->kind == N_NAME ? frontend_resolve(base->symbol) : NULL;
  KindRecord *record = symbol ? symbol->record : NULL;
  (void)m;
  if (!known_record(record)) {
    return 0;
  }
  for (MemberKinds *member = record->members; member; member = member->next) {
    if (!strcmp(member->name, n->text)) {
      *kinds = member->kinds;
      return 1;
    }
  }
  return 0;
}

/* Grows each member by what the calls now give it; a member that feeds a call
 * of its own function settles with the other values. */
static void update_records(KindScan *scan) {
  for (KindRecord *record = scan->records; record; record = record->next) {
    for (MemberKinds *member = known_record(record) ? record->members : NULL; member;
         member = member->next) {
      unsigned kinds = member->kinds;
      for (KindSite *site = record->sites; site; site = site->next) {
        kinds |= site_member(site, member->name);
      }
      if (kinds != member->kinds) {
        member->kinds = kinds;
        scan->changed = 1;
      }
    }
  }
}

/* An array that a variable always holds: a literal or a new array made from a
 * known one. The program may read its length and elements, add known values,
 * reorder it and pass it to array methods whose arrow callbacks cannot reach
 * it. Any other use, a key that may not be a number, a non-arrow callback or a
 * callback with the array parameter makes its elements values of any kind. */
typedef struct KindValue {
  SourceModule *module;
  Node *value;
  struct KindValue *next;
} KindValue;

typedef struct KindArray {
  SourceModule *module;
  Node *initializer;
  KindValue *writes; /* Values stored or added. */
  KindValue *keys;   /* Element keys, which must be numbers. */
  unsigned elements; /* What its elements hold so far. */
  int refuted, holes;
  struct KindArray *next;
} KindArray;

/* How many parameters an arrow callback of the method may have without the
 * array: element and index, two elements, or the sum, element and index. */
static int callback_parameters(const char *name) {
  return named_in(name, " every filter find findIndex findLast findLastIndex forEach "
                        "map some sort toSorted ")
             ? 2
         : named_in(name, " reduce reduceRight ") ? 3
                                                  : 0;
}

/* An arrow function with at most MOST named parameters and no rest. */
static int arrow_callback(Node *function, int most) {
  if (!function || function->kind != N_FUNCTION || !(function->flags & F_ARROW) ||
      (function->flags & (F_ASYNC | F_GENERATOR))) {
    return 0;
  }
  int count = 0;
  for (Node *p = function->items; p; p = p->next) {
    if ((p->flags & F_REST) || !p->a || p->a->kind != N_NAME || ++count > most) {
      return 0;
    }
  }
  return 1;
}

static void return_kinds(SourceModule *m, Node *n, unsigned *kinds) {
  if (n->kind == N_FUNCTION) {
    return;
  }
  if (n->kind == N_RETURN) {
    *kinds |= n->a ? expression_kinds(m, n->a) : K_NOTHING;
  }
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    return_kinds(m, child, kinds);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      return_kinds(m, rest[i], kinds);
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    return_kinds(m, item, kinds);
  }
}

/* What an arrow function gives back, once its parameters have their kinds. */
static unsigned callback_result(SourceModule *m, Node *function) {
  for (Node *p = function->items; p; p = p->next) {
    Symbol *parameter = frontend_resolve(p->a->symbol);
    if (parameter && !(parameter->kinds & K_SEEN)) {
      return 0; /* The scan gives them their kinds first. */
    }
  }
  Node *body = function->a;
  if (!body) {
    return K_NOTHING;
  }
  if (body->kind != N_BLOCK) {
    return expression_kinds(m, body);
  }
  unsigned kinds = 0;
  Node *last = body->items;
  for (Node *item = body->items; item; item = item->next) {
    return_kinds(m, item, &kinds);
    last = item;
  }
  return kinds |
         (last && (last->kind == N_RETURN || last->kind == N_THROW) ? 0 : K_NOTHING);
}

static int spread_arguments(Node *call) {
  for (Node *item = call->items; item; item = item->next) {
    if (item->flags & F_SPREAD) {
      return 1;
    }
  }
  return 0;
}

/* The kinds of the elements of N if it is an array whose elements are known. A
 * hole reads as nothing. */
static int array_elements(SourceModule *m, Node *n, unsigned *elements) {
  n = frontend_reference(n);
  if (n->kind == N_ARRAY) {
    unsigned kinds = 0;
    for (Node *item = n->items; item; item = item->next) {
      if (item->flags & F_SPREAD) {
        return 0;
      }
      kinds |= item->kind == N_EMPTY ? K_NOTHING : expression_kinds(m, item);
    }
    *elements = kinds;
    return 1;
  }
  if (n->kind == N_NAME) {
    Symbol *symbol = frontend_resolve(n->symbol);
    if (!symbol || !symbol->array || symbol->array->refuted) {
      return 0;
    }
    *elements = symbol->array->elements;
    return 1;
  }
  Node *callee = n->kind == N_CALL ? frontend_reference(n->a) : NULL;
  unsigned own;
  if (!callee || callee->kind != N_GET || !callee->text ||
      (n->flags & (F_CONSTRUCT | F_OPTIONAL)) || (callee->flags & F_OPTIONAL) ||
      spread_arguments(n) || !array_elements(m, callee->a, &own)) {
    return 0;
  }
  const char *name = callee->text;
  Node *function = n->items ? frontend_reference(n->items) : NULL;
  if (!strcmp(name, "map")) {
    *elements = (own & K_NOTHING) |
                (arrow_callback(function, 2) ? callback_result(m, function) : K_ALL);
    return 1;
  }
  if (!named_in(name,
                " filter slice sort reverse toSorted toReversed copyWithin splice "
                "fill ")) {
    return 0;
  }
  *elements = own;
  int skip = !strcmp(name, "splice") ? 2 : !strcmp(name, "fill") ? 0 : -1;
  for (Node *item = n->items; skip >= 0 && item; item = item->next, skip--) {
    if (skip <= 0) {
      *elements |= expression_kinds(m, item);
    }
    if (!strcmp(name, "fill")) {
      break;
    }
  }
  return 1;
}

/* A call that makes a new array of its receiver's elements or values. */
static int new_array(Node *n) {
  n = frontend_reference(n);
  Node *callee = n->kind == N_CALL ? frontend_reference(n->a) : NULL;
  return n->kind == N_ARRAY ||
         (callee && callee->kind == N_GET && callee->text &&
          named_in(callee->text, " map filter slice splice toSorted toReversed "));
}

static void find_arrays(KindScan *scan, Node *n) {
  if (n->kind == N_EXPORT || (n->flags & F_EXPORT && n->kind == N_VARIABLES)) {
    return; /* Importers that are not followed can change it. */
  }
  if (n->kind == N_BIND && !(n->flags & (F_VAR | F_EXPORT)) && n->a &&
      n->a->kind == N_NAME && n->b && !scan->module->script && new_array(n->b)) {
    Symbol *symbol = frontend_resolve(n->a->symbol);
    if (symbol && !symbol->written && !symbol->array) {
      KindArray *array = source_alloc(&scan->frontend->arena, sizeof *array);
      *array = (KindArray){
          .module = scan->module, .initializer = n->b, .next = scan->arrays};
      symbol->array = array;
      scan->arrays = array;
    }
  }
  visit_children(scan, n, find_arrays);
}

static void add_value(KindScan *scan, KindValue **list, Node *value) {
  KindValue *entry = source_alloc(&scan->frontend->arena, sizeof *entry);
  *entry = (KindValue){.module = scan->module, .value = value, .next = *list};
  *list = entry;
}

typedef struct UseChain {
  Node *n;
  const struct UseChain *up;
} UseChain;

/* Whether N is written by its parent: an assignment, an update, a deletion, or
 * a target of destructuring or of a loop. */
static int written_by(Node *n, Node *parent) {
  if (!parent) {
    return 0;
  }
  switch (parent->kind) {
  case N_BINARY:
    return parent->a == n && parse_assignment_operator(parent->text);
  case N_UNARY:
  case N_POSTFIX:
    return !strcmp(parent->text, "++") || !strcmp(parent->text, "--") ||
           !strcmp(parent->text, "delete");
  case N_ARRAY:
  case N_OBJECT:
  case N_PROPERTY:
  case N_FOR_OF:
  case N_FOR_IN:
    return 1;
  default:
    return 0;
  }
}

/* One use of an array variable, or of the array a reordering method gives back. */
static void array_use(KindScan *scan, KindArray *array, Node *use, const UseChain *up) {
  while (up && (up->n->kind == N_CAST || up->n->kind == N_NON_NULL) &&
         up->n->a == use) {
    use = up->n;
    up = up->up;
  }
  Node *parent = up ? up->n : NULL;
  Node *outer = up && up->up ? up->up->n : NULL;
  if (parent &&
      ((parent->kind == N_BIND && parent->a == use) || parent->kind == N_EXPR)) {
    return;
  }
  if (parent && parent->kind == N_INDEX && parent->a == use) {
    add_value(scan, &array->keys, parent->b);
    if (outer && outer->kind == N_BINARY && outer->a == parent &&
        !strcmp(outer->text, "=")) {
      add_value(scan, &array->writes, outer->b);
      array->holes = 1; /* A key past the end leaves holes. */
      return;
    }
    if (!written_by(parent, outer)) {
      return;
    }
  }
  if (parent && parent->kind == N_GET && parent->a == use && parent->text &&
      !(parent->flags & F_OPTIONAL)) {
    const char *name = parent->text;
    if (outer && outer->kind == N_CALL && outer->a == parent &&
        !(outer->flags & (F_CONSTRUCT | F_OPTIONAL)) && !spread_arguments(outer)) {
      Node *first = outer->items ? frontend_reference(outer->items) : NULL;
      int most = callback_parameters(name);
      if (most && !named_in(name, " sort toSorted ")) {
        /* Any other callback can reach the array. */
        if (arrow_callback(first, most)) {
          return;
        }
      } else if (named_in(name, " at includes indexOf join lastIndexOf slice toString "
                                "toSorted toReversed pop shift ")) {
        return;
      } else if (named_in(name, " push unshift splice fill ")) {
        int skip = !strcmp(name, "splice") ? 2 : 0;
        for (Node *item = outer->items; item; item = item->next, skip--) {
          if (skip <= 0) {
            add_value(scan, &array->writes, item);
          }
          if (!strcmp(name, "fill")) {
            break;
          }
        }
        if (strcmp(name, "fill")) {
          return;
        }
      }
      if (named_in(name, " sort reverse fill copyWithin ")) {
        /* They give back the array itself. */
        array_use(scan, array, outer, up->up->up);
        return;
      }
    } else if (!strcmp(name, "length") && !written_by(parent, outer)) {
      return;
    }
  }
  array->refuted = 1;
}

static void array_uses(KindScan *scan, Node *n, const UseChain *up) {
  if (n->kind == N_EXPORT) {
    for (Node *item = n->items; item; item = item->next) {
      Symbol *symbol = frontend_resolve(item->symbol);
      if (symbol && symbol->array) {
        symbol->array->refuted = 1;
      }
    }
  }
  if (n->kind == N_NAME) {
    Symbol *symbol = frontend_resolve(n->symbol);
    if (symbol && symbol->array) {
      array_use(scan, symbol->array, n, up);
    }
    return;
  }
  UseChain here = {n, up};
  for (Node *child = n->a; child; child = n->kind == N_JSX ? child->next : NULL) {
    array_uses(scan, child, &here);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3; i++) {
    if (rest[i]) {
      array_uses(scan, rest[i], &here);
    }
  }
  for (Node *item = n->items; item; item = item->next) {
    array_uses(scan, item, &here);
  }
}

/* Grows each array's elements by what is stored in it now. */
static void update_arrays(KindScan *scan) {
  for (KindArray *array = scan->arrays; array; array = array->next) {
    unsigned kinds;
    int known =
        !array->refuted && array_elements(array->module, array->initializer, &kinds);
    for (KindValue *key = array->keys; known && key; key = key->next) {
      known = !(expression_kinds(key->module, key->value) & ~(unsigned)K_NUMBER);
    }
    if (!known) {
      scan->changed |= !array->refuted;
      array->refuted = 1;
      continue;
    }
    kinds |= array->elements | (array->holes ? K_NOTHING : 0);
    for (KindValue *write = array->writes; write; write = write->next) {
      kinds |= expression_kinds(write->module, write->value);
    }
    if (kinds != array->elements) {
      array->elements = kinds;
      scan->changed = 1;
    }
  }
}

static void parameter_kinds(KindScan *, Node *, Symbol *, int);

static void callback_kinds(KindScan *scan, Node *call) {
  Node *callee = frontend_reference(call->a);
  const char *name = callee->text;
  Node *function = frontend_reference(call->items);
  unsigned elements = 0;
  int known = array_elements(scan->module, callee->a, &elements);
  unsigned kinds[3] = {elements,
                       named_in(name, " sort toSorted ") ? elements : K_NUMBER};
  if (named_in(name, " reduce reduceRight ")) {
    kinds[0] = callback_result(scan->module, function) |
               (call->items->next ? expression_kinds(scan->module, call->items->next)
                                  : elements);
    kinds[1] = elements;
    kinds[2] = K_NUMBER;
  }
  int i = 0;
  for (Node *p = function->items; p; p = p->next, i++) {
    add_kinds(scan, p->a->symbol, K_SEEN | (known ? kinds[i] : K_ALL));
  }
}

static void run_update(KindScan *scan, KindAction action, Symbol *symbol, Node *node) {
  switch (action) {
  case KIND_VALUE:
  case KIND_ASSIGN:
    if (symbol && (symbol->kinds & K_ALL) != K_ALL) {
      add_kinds(scan, symbol,
                action == KIND_VALUE ? expression_kinds(scan->module, node)
                                     : uncapped_kinds(scan->module, node));
    }
    break;
  case KIND_SIGNAL:
    symbol = signal_value(node->a);
    if (symbol) {
      add_content(scan, symbol, uncapped_kinds(scan->module, node));
    }
    break;
  case KIND_CONTENT:
    if ((symbol->content & K_ALL) != K_ALL) {
      add_content(scan, symbol, expression_kinds(scan->module, node));
    }
    break;
  case KIND_PARAMETERS:
  case KIND_ARROW:
    parameter_kinds(scan, node, symbol, action == KIND_ARROW);
    break;
  case KIND_ELEMENTS:
    callback_kinds(scan, node);
    break;
  }
}

static void apply_update(KindScan *scan, KindAction action, Symbol *symbol,
                         Node *node) {
  if (action == KIND_VALUE || action == KIND_ASSIGN) {
    symbol = frontend_resolve(symbol);
  }
  run_update(scan, action, symbol, node);
  if (((action == KIND_VALUE || action == KIND_ASSIGN) &&
       (!symbol || (symbol->kinds & K_ALL) == K_ALL)) ||
      (action == KIND_CONTENT && (symbol->content & K_ALL) == K_ALL)) {
    return;
  }
  KindBatch *batch = scan->last;
  if (!batch || batch->count == sizeof batch->updates / sizeof *batch->updates) {
    batch = source_alloc(&scan->scratch, sizeof *batch);
    if (scan->last) {
      scan->last->next = batch;
    } else {
      scan->first = batch;
    }
    scan->last = batch;
  }
  batch->updates[batch->count++] = (KindUpdate){scan->module, node, symbol, action};
}

/* An array method's arrow callback gets the elements and their index, two
 * elements, or what reduce gathers. Returns whether it scanned the call. */
static void scan_kinds(KindScan *scan, Node *n);

static int array_callback(KindScan *scan, Node *call) {
  Node *callee = frontend_reference(call->a);
  if (callee->kind != N_GET || !callee->text ||
      (call->flags & (F_CONSTRUCT | F_OPTIONAL)) || (callee->flags & F_OPTIONAL) ||
      spread_arguments(call)) {
    return 0;
  }
  const char *name = callee->text;
  Node *function = call->items ? frontend_reference(call->items) : NULL;
  if (!arrow_callback(function, callback_parameters(name))) {
    return 0;
  }
  apply_update(scan, KIND_ELEMENTS, NULL, call);
  scan_kinds(scan, call->a);
  for (Node *item = call->items; item; item = item->next) {
    scan->callback = item == call->items ? function : NULL;
    scan_kinds(scan, item);
  }
  scan->callback = NULL;
  return 1;
}

static void call_arguments(KindScan *scan, Node *call) {
  Symbol *symbol = followed_call(call) ? frontend_resolve(call->a->symbol) : NULL;
  Node *function = named_function(symbol);
  Node *argument = call->items;
  for (Node *p = function ? function->items : NULL; p; p = p->next) {
    if (p->a && p->a->kind == N_NAME && !(p->flags & F_REST)) {
      if (argument) {
        apply_update(scan, KIND_VALUE, p->a->symbol, argument);
      } else {
        add_kinds(scan, p->a->symbol, K_NOTHING);
      }
    }
    argument = argument ? argument->next : NULL;
  }
}

static void parameter_kinds(KindScan *scan, Node *function, Symbol *name,
                            int callback) {
  int first = 1, closed = callback || closed_function(scan->module, name, function);
  for (Node *p = function->items; p; p = p->next, first = 0) {
    if (!p->a || p->a->kind != N_NAME) {
      add_unknown(scan, p->a);
      continue;
    }
    /* The runner checks an argument against the declared type. */
    unsigned kinds = !closed || (p->flags & F_REST) ? K_ALL
                     : p->b ? expression_kinds(scan->module, p->b)
                            : 0;
    Symbol *symbol = frontend_resolve(p->a->symbol);
    if (!frontend_javascript(scan->module) && !p->b && symbol && symbol->type &&
        !symbol->held && !(p->flags & (F_OPTIONAL | F_REST)) &&
        !(first && !strcmp(p->a->text, "this"))) {
      switch (signature_kind(symbol->type)) {
      case ZX_NUMBER:
        kinds = K_NUMBER;
        break;
      case ZX_STRING:
        kinds = K_STRING;
        break;
      case ZX_BOOLEAN:
        kinds = K_BOOL;
        break;
      }
    }
    add_kinds(scan, p->a->symbol, K_SEEN | kinds);
  }
}

/* `[signal.value] = list` */
static void escape_targets(KindScan *scan, Node *n) {
  if (n->kind == N_GET && n->a->kind == N_NAME) {
    escape(scan, n->a->symbol);
  }
  visit_children(scan, n, escape_targets);
}

static void scan_kinds(KindScan *scan, Node *n) {
  Symbol *named = scan->named, *outer = scan->function;
  scan->named = NULL;
  switch (n->kind) {
  case N_FUNCTION: {
    Symbol *symbol = named ? named : n->symbol;
    int callback = n == scan->callback;
    scan->callback = NULL;
    if (n->items) {
      apply_update(scan, callback ? KIND_ARROW : KIND_PARAMETERS, symbol, n);
    }
    scan->function = named_function(symbol) == n ? symbol : NULL;
    if (scan->function && n->a) {
      Node *last = n->a->kind == N_BLOCK ? n->a->items : NULL;
      while (last && last->next) {
        last = last->next;
      }
      if (n->a->kind != N_BLOCK) {
        apply_update(scan, KIND_CONTENT, symbol, n->a);
      } else if (!last || (last->kind != N_RETURN && last->kind != N_THROW)) {
        add_content(scan, symbol, K_NOTHING);
      }
      add_content(scan, symbol, K_SEEN);
    }
    break;
  }
  case N_RETURN:
    if (scan->function && n->a) {
      apply_update(scan, KIND_CONTENT, scan->function, n->a);
    } else {
      add_content(scan, scan->function, K_NOTHING);
    }
    break;
  case N_CALL:
    call_arguments(scan, n);
    if (array_callback(scan, n)) {
      scan->function = outer;
      return;
    }
    break;
  case N_JSX: {
    /* A component tag calls the component with one object of properties. */
    Symbol *symbol = NULL;
    Node *function = jsx_function(scan, n, &symbol);
    for (Node *p = function ? function->items : NULL; p; p = p->next) {
      if (p->a && p->a->kind == N_NAME && !(p->flags & F_REST)) {
        add_kinds(scan, p->a->symbol, p == function->items ? K_OTHER : K_NOTHING);
      }
    }
    break;
  }
  case N_BIND:
    if (!n->a || n->a->kind != N_NAME) {
      add_unknown(scan, n->a);
    } else {
      Symbol *symbol = frontend_resolve(n->a->symbol);
      int known = symbol && symbol->module != NULL ? !symbol->module->script : 1;
      if (symbol && symbol->declaration && symbol->declaration->kind == N_FUNCTION) {
        known = 0;
      }
      if (known && n->b) {
        apply_update(scan, KIND_VALUE, symbol, n->b);
      }
      add_kinds(scan, symbol,
                K_SEEN | (!known                        ? K_ALL
                          : !n->b || (n->flags & F_VAR) ? K_NOTHING
                                                        : 0));
      if (n->b && n->b->kind == N_FUNCTION && !(n->flags & F_VAR)) {
        scan->named = symbol;
        scan_kinds(scan, n->b);
        return;
      }
      if (symbol && n->b && n->b->kind == N_CALL &&
          frontend_builtin(n->b->a) == ZX_BUILTIN_SIGNAL) {
        if (n->b->items) {
          apply_update(scan, KIND_CONTENT, symbol, n->b->items);
        }
        add_content(scan, symbol, K_SEEN | (n->b->items ? 0 : K_NOTHING));
      }
    }
    break;
  case N_FOR_OF:
  case N_FOR_IN:
    if (n->a && n->a->kind == N_VARIABLES) {
      for (Node *bind = n->a->items; bind; bind = bind->next) {
        add_unknown(scan, bind->a);
      }
    } else {
      add_unknown(scan, n->a);
    }
    break;
  case N_BINARY:
    if (parse_assignment_operator(n->text)) {
      Node *target = frontend_reference(n->a);
      if (target->kind == N_NAME) {
        if (n->flags & (F_FOR_IN_WRITE | F_FOR_OF_WRITE)) {
          add_kinds(scan, target->symbol, K_ALL);
        } else {
          apply_update(scan, KIND_ASSIGN, target->symbol, n);
        }
      } else if (target->kind == N_ARRAY || target->kind == N_OBJECT) {
        add_unknown(scan, target);
        escape_targets(scan, target);
      } else if (target->kind == N_GET) {
        apply_update(scan, KIND_SIGNAL, NULL, n);
      }
    }
    break;
  case N_UNARY:
  case N_POSTFIX:
    if (!strcmp(n->text, "++") || !strcmp(n->text, "--")) {
      Node *target = frontend_reference(n->a);
      if (target->kind == N_NAME) {
        apply_update(scan, KIND_ASSIGN, target->symbol, n);
      } else if (target->kind == N_GET) {
        apply_update(scan, KIND_SIGNAL, NULL, n);
      }
    }
    break;
  }
  visit_children(scan, n, scan_kinds);
  scan->function = outer;
}

/* Whether `==` means the same as `===`: one side is a literal null, or both are
 * declared as the same primitive. */
static int identity_equality(unsigned a, unsigned b) {
  unsigned x = a & ~(unsigned)K_NOTHING, y = b & ~(unsigned)K_NOTHING;
  return x == y && (x == K_NUMBER || x == K_STRING || x == K_BOOL || x == K_BIGINT);
}

/* Whether a value that can be missing can be null, and not only undefined. */
static int null_type(Type *type) {
  if (!type) {
    return 1;
  }
  switch (type->kind) {
  case TYPE_UNION:
    return null_type(type->element) || null_type(type->result);
  case TYPE_LITERAL:
  case ZX_NUMBER:
  case ZX_STRING:
  case ZX_BOOLEAN:
  case ZX_VOID:
    return 0;
  default:
    return 1;
  }
}

static int nullable(SourceModule *m, Node *n, unsigned kinds) {
  while (n->kind == N_NON_NULL || n->kind == N_CAST) {
    n = n->a;
  }
  return kinds & K_NOTHING &&
         (frontend_javascript(m) || n->nullable || null_type(n->type));
}

static OperandRule node_rule(SourceModule *m, Node *n) {
  const char *op = n->text;
  if (n->kind == N_UNARY || n->kind == N_POSTFIX) {
    unsigned kinds = operand_kinds(m, n, n->a);
    if (!strcmp(op, "++") || !strcmp(op, "--")) {
      /* The old value becomes a number or a BigInt first. */
      return kinds & (K_OTHER | K_STRING | K_BIGINT)
                 ? (OperandRule){RULES_OPERATORS, "to_numeric"}
                 : unary_rule(2, kinds);
    }
    int id = !strcmp(op, "-") ? 1 : !strcmp(op, "+") ? 2 : !strcmp(op, "~") ? 3 : 0;
    return unary_rule(id, kinds);
  }
  if (n->kind != N_BINARY) {
    return (OperandRule){0};
  }
  char name[8] = {0};
  size_t length = strlen(op) - !!parse_assignment_operator(op);
  if (!length || length >= sizeof name) {
    return (OperandRule){0};
  }
  memcpy(name, op, length);
  int id = binary_id(name);
  if (id < 0 || id == 18) {
    return (OperandRule){0};
  }
  unsigned a = operand_kinds(m, n, n->a), b = expression_kinds(m, n->b);
  if (id > 18) {
    return a == K_NOTHING || b == K_NOTHING || identity_equality(a, b)
               ? (OperandRule){0}
               : (OperandRule){RULES_OPERATORS, "equal"};
  }
  OperandRule rule = binary_rule(id, a, b, n->b);
  if (rule.rules == RULES_OPERANDS && id >= 8 && id <= 11 && (a | b) & K_STRING &&
      (nullable(m, n->a, a) || nullable(m, n->b, b))) {
    /* Text has no order with undefined, but becomes a number beside null. */
    rule.rules = RULES_OPERATORS;
  }
  return rule;
}

/* An argument of an operation on Numbers becomes one, as with unary +. */
static OperandRule argument_rule(SourceModule *m, Node *argument) {
  return unary_rule(2, expression_kinds(m, argument));
}

static void scan_rules(KindScan *scan, Node *n) {
  if (scan->rules == (RULES_OPERANDS | RULES_OPERATORS)) {
    return;
  }
  scan->rules |= (unsigned)node_rule(scan->module, n).rules;
  if (n->kind == N_CALL && !scan->frontend->changes_math &&
      frontend_math_operation(n)) {
    for (Node *argument = n->items; argument; argument = argument->next) {
      scan->rules |= (unsigned)argument_rule(scan->module, argument).rules;
    }
  }
  visit_children(scan, n, scan_rules);
}

/* Python's rules are written in JavaScript, so its modules use the same operators. */
static int ecmascript_operators(SourceModule *m) {
  return m->tree && m->index >= 0;
}

/* The C units of the SDK import no application code. */
static int library_unit(Frontend *f, SourceModule *m) {
  const char *root =
      f->compiler_root && *f->compiler_root ? f->compiler_root : getenv("ZIRAN_ROOT");
  size_t length = root ? strlen(root) : 0;
  return length && !strncmp(m->path, root, length) &&
         !strncmp(m->path + length, "/modules/", 9);
}

/* A big integer that a literal or a declared type proves. */
static int known_bigint(SourceModule *m, Node *n) {
  Type *type = frontend_javascript(m) ? NULL : n->type;
  if (type && type->kind == TYPE_LITERAL) {
    type = type->element;
  }
  return frontend_reference(n)->kind == N_BIGINT || (type && type->kind == TYPE_BIGINT);
}

/* Whether console.log, info or debug prints its arguments as Node does without
 * the console module: texts, numbers, booleans, nothing and big integers,
 * separated by spaces. A first text followed by more arguments may hold %
 * directives, so it must be a literal without one. */
int frontend_console_direct(SourceModule *m, Node *call) {
  for (Node *item = call->items; item; item = item->next) {
    if (known_bigint(m, item)) {
      continue;
    }
    unsigned kinds = expression_kinds(m, item);
    if (kinds & ~(unsigned)(K_NUMBER | K_STRING | K_BOOL | K_NOTHING)) {
      return 0;
    }
    Node *text = frontend_reference(item);
    if (item == call->items && item->next && (kinds & K_STRING) &&
        (text->kind != N_STRING || strchr(text->text, '%'))) {
      return 0;
    }
  }
  return 1;
}

/* Calls console.log, info or debug that print by themselves leave the
 * console module out of a program that uses nothing else of it. */
static void console_calls(Node *n, SourceModule *m, int *direct) {
  if (frontend_console_call(n) && !frontend_console_direct(m, n)) {
    *direct = 0;
  }
  for (Node *child = n->a; child && *direct;
       child = n->kind == N_JSX ? child->next : NULL) {
    console_calls(child, m, direct);
  }
  Node *const rest[] = {n->b, n->c, n->d};
  for (int i = 0; i < 3 && *direct; i++) {
    if (rest[i]) {
      console_calls(rest[i], m, direct);
    }
  }
  for (Node *item = n->items; item && *direct; item = item->next) {
    console_calls(item, m, direct);
  }
}

int frontend_console_text_only(SourceModule *m) {
  int direct = 1;
  console_calls(m->tree, m, &direct);
  return direct;
}

unsigned frontend_operand_rules(Frontend *f) {
  KindScan scan = {.frontend = f};
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      mark_writes(m->tree);
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      narrow_names(m->tree, NULL);
    }
  }
  int foreign = !f->entry->tree;
  for (SourceModule *m = f->modules; m; m = m->next) {
    foreign |= m->index >= 0 && (m->lua || (m->c99 && !library_unit(f, m)));
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (!m->tree) {
      continue;
    }
    scan.module = m;
    if (foreign || m == f->entry || m->script || m->dynamic_target ||
        m->linked_target || m->script_entry) {
      escape_exports(&scan, m);
    }
    scan_escapes(&scan, m->tree);
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      scan.module = m;
      find_records(&scan, m->tree);
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      scan.module = m;
      record_uses(&scan, m->tree, NULL, NULL, NULL);
      find_arrays(&scan, m->tree);
    }
  }
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      scan.module = m;
      array_uses(&scan, m->tree, NULL);
    }
  }
  scan.changed = 0;
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      scan.module = m;
      scan_kinds(&scan, m->tree);
    }
  }
  update_records(&scan);
  update_arrays(&scan);
  while (scan.changed) {
    scan.changed = 0;
    for (KindBatch *batch = scan.first; batch; batch = batch->next) {
      for (size_t i = 0; i < batch->count; i++) {
        KindUpdate *update = &batch->updates[i];
        scan.module = update->module;
        run_update(&scan, update->action, update->symbol, update->node);
      }
    }
    update_records(&scan);
    update_arrays(&scan);
  }
  source_free(&scan.scratch);
  for (SourceModule *m = f->modules; m; m = m->next) {
    if (ecmascript_operators(m)) {
      scan.module = m;
      scan_rules(&scan, m->tree);
    }
  }
  return scan.rules;
}

#endif
