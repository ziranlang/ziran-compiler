/* Start code without side effects, which the linker leaves out when nothing reads what
 * it makes: functions, literals, empty tables and classes. */

/* Whether the comment right before START of the text has WORD. JavaScript bundlers read
 * PURE: what follows has no side effect. Our own PART says that a statement belongs to
 * the variable it starts with, and is only there for those who read that. */
static int annotated(const Source *source, size_t start, const char *word) {
  if (!source || !source->path || start > source->length) {
    return 0;
  }
  const char *text = source->text;
  size_t end = start, length = strlen(word);
  while (end && strchr(" \t\r\n", text[end - 1])) {
    end--;
  }
  if (end < 4 || text[end - 1] != '/' || text[end - 2] != '*') {
    return 0;
  }
  size_t at = end -= 2;
  while (at > 1 && (text[at - 2] != '/' || text[at - 1] != '*')) {
    at--;
  }
  for (; at + length < end; at++) {
    if ((text[at] == '@' || text[at] == '#') && !memcmp(text + at + 1, word, length)) {
      return 1;
    }
  }
  return 0;
}

/* The leftmost part of a chain of members and calls. */
static const Node *chain_start(const Node *n) {
  while (n->a && (n->kind == N_CALL || n->kind == N_GET || n->kind == N_INDEX ||
                  n->kind == N_CAST || n->kind == N_NON_NULL)) {
    n = n->a;
  }
  return n;
}

static int annotated_pure(const Node *n) {
  while (n && n->kind == N_CAST) {
    n = n->a;
  }
  if (!n || n->kind != N_CALL) {
    return 0;
  }
  const Node *first = chain_start(n);
  return annotated(first->source, first->start, "__PURE__");
}

static int pure_expression(Node *n);
static int pure_statement(Node *n);

static int pure_list(Node *n) {
  for (; n; n = n->next) {
    if ((n->flags & F_SPREAD) || !pure_expression(n)) {
      return 0;
    }
  }
  return 1;
}

/* A class of the language whose constructor only makes an object. */
static int plain_constructor(const Node *callee, const Node *argument) {
  static const char *const names[] = {"Map", "Set", "WeakMap", "WeakSet", "Object"};
  if (callee->kind != N_NAME || !callee->symbol || callee->symbol->module) {
    return 0;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (!strcmp(callee->text, names[i])) {
      return !argument;
    }
  }
  return !strcmp(callee->text, "Array") && (!argument || argument->kind == N_NUMBER);
}

static int pure_call(Node *n) {
  Node *callee = n->a;
  if (annotated_pure(n)) {
    return 1;
  }
  if (n->flags & F_CONSTRUCT) {
    return plain_constructor(callee, n->items);
  }
  if (callee->kind == N_GET && callee->a->kind == N_NAME &&
      (callee->a->flags & F_INTRINSIC_OBJECT)) {
    /* What a class definition does with its own constructor and prototype. */
    return pure_list(n->items);
  }
  /* The class of a JavaScript module stands in a function of its own. */
  return callee->kind == N_FUNCTION && callee->a && callee->a->kind == N_BLOCK &&
         (callee->a->flags & F_CLASS) && pure_list(n->items) &&
         pure_statement(callee->a);
}

/* Whether evaluating N only makes its value. */
static int pure_expression(Node *n) {
  if (!n) {
    return 1;
  }
  switch (n->kind) {
  case N_NUMBER:
  case N_BIGINT:
  case N_STRING:
  case N_BOOL:
  case N_NULL:
  case N_UNDEFINED:
  case N_FUNCTION:
    return 1;
  case N_NAME:
    return n->symbol != NULL;
  case N_CAST:
  case N_NON_NULL:
    return pure_expression(n->a);
  case N_ARRAY:
    return pure_list(n->items);
  case N_OBJECT:
    for (Node *item = n->items; item; item = item->next) {
      if (item->kind != N_PROPERTY || (item->flags & F_SPREAD) || item->b || item->d ||
          !pure_expression(item->a)) {
        return 0;
      }
      for (Node *part = item->c ? item->c->items : NULL; part; part = part->next) {
        if (!part->a || part->a->kind != N_FUNCTION) {
          return 0;
        }
      }
    }
    return 1;
  case N_CONDITIONAL:
    return pure_expression(n->a) && pure_expression(n->b) && pure_expression(n->c);
  case N_UNARY:
    if (!strcmp(n->text, "!") || !strcmp(n->text, "typeof") ||
        !strcmp(n->text, "void") || !strcmp(n->text, "[[ClassParent]]")) {
      return pure_expression(n->a);
    }
    return (!strcmp(n->text, "-") || !strcmp(n->text, "[[ToPropertyKey]]")) &&
           (n->a->kind == N_NUMBER || n->a->kind == N_STRING);
  case N_BINARY:
    return (!strcmp(n->text, "===") || !strcmp(n->text, "!==") ||
            !strcmp(n->text, "&&") || !strcmp(n->text, "||") ||
            !strcmp(n->text, "??")) &&
           pure_expression(n->a) && pure_expression(n->b);
  case N_GET:
    return !(n->flags & F_OPTIONAL) && n->a->kind == N_NAME && n->a->symbol &&
           (!strcmp(n->text, "prototype") ||
            (n->a->symbol->builtin && !n->a->symbol->module));
  case N_CALL:
    return pure_call(n);
  default:
    return 0;
  }
}

static int pure_statement(Node *n) {
  switch (n->kind) {
  case N_EMPTY:
  case N_FUNCTION:
    return 1;
  case N_RETURN:
    return pure_expression(n->a);
  case N_VARIABLES:
    for (Node *b = n->items; b; b = b->next) {
      if (b->a->kind != N_NAME || !pure_expression(b->b)) {
        return 0;
      }
    }
    return !n->text;
  case N_BLOCK:
    for (Node *item = n->items; item; item = item->next) {
      if (!pure_statement(item)) {
        return 0;
      }
    }
    return 1;
  case N_EXPR: {
    Node *e = n->a;
    if (n->flags & (F_GENERATOR | F_PRIVATE_RECEIVER)) {
      return 0;
    }
    /* A static member, or a method of the prototype. */
    return e->kind == N_BINARY && !strcmp(e->text, "=")
               ? (e->a->kind == N_GET || e->a->kind == N_INDEX) &&
                     e->a->a->kind == N_NAME && !strcmp(e->a->a->text, "this") &&
                     (e->a->kind == N_GET || e->a->b->kind == N_NAME) &&
                     pure_expression(e->b)
               : pure_expression(e);
  }
  default:
    return 0;
  }
}

/* Whether the class that N declares can be left out with the statements after N that
 * belong to it. */
static int pure_class(Node *n) {
  Node *b = n->items;
  if (n->kind != N_VARIABLES || n->text || !b || b->next || b->a->kind != N_NAME ||
      !b->b || b->b->kind != N_FUNCTION || !(b->b->flags & F_CLASS)) {
    return 0;
  }
  const char *text = b->a->source->text;
  size_t start = b->a->start;
  while (start && strchr(" \t\r\n", text[start - 1])) {
    start--;
  }
  if (start >= 5 && !memcmp(text + start - 5, "class", 5) &&
      annotated(b->a->source, start - 5, "__PURE__")) {
    return 1;
  }
  for (Node *part = n->next; part && (part->flags & F_CLASS_PART); part = part->next) {
    if (!pure_statement(part)) {
      return 0;
    }
  }
  return 1;
}

/* The variable of this module that the statement N belongs to, or NULL. */
static Symbol *owning_variable(Function *f, const Node *n) {
  if (n->kind != N_EXPR || !n->a) {
    return NULL;
  }
  const Node *e = n->a->kind == N_BINARY && !strcmp(n->a->text, "=") ? n->a->a : n->a;
  const Node *first = chain_start(e);
  Symbol *symbol = first->kind == N_NAME ? frontend_resolve(first->symbol) : NULL;
  return symbol && symbol->module == f->module &&
                 annotated(first->source, first->start, "__PART__")
             ? symbol
             : NULL;
}
