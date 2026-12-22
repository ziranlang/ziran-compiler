/* The methods every iterator inherits, such as `map` and `take`, are in
 * ziran/javascript/iterator. A program links it when it names Iterator, or when it
 * both keeps an iterator and names one of the methods. Types are not known yet, so
 * a name alone would link it into every program that maps an array. */
static int named_call(Node *n, const char *const *names) {
  if (n->kind != N_CALL) {
    return 0;
  }
  for (; *names; names++) {
    if (literal_member(frontend_reference(n->a), *names)) {
      return 1;
    }
  }
  return 0;
}

static int symbol_key(Node *n, const char *name) {
  return n && n->kind == N_GET && !strcmp(n->text, name) && n->a->kind == N_NAME &&
         !strcmp(n->a->text, "Symbol");
}

/* A value that is an array, a string or a plain object whatever the program does. */
static int plain_source(Node *n) {
  n = frontend_reference(n);
  if (n->kind == N_CALL) {
    Node *callee = frontend_reference(n->a);
    n = callee->kind == N_GET ? callee->a : n;
    return n->kind == N_NAME &&
           (!strcmp(n->text, "Object") || !strcmp(n->text, "Array"));
  }
  return n->kind == N_ARRAY || n->kind == N_STRING;
}

static int makes_iterator(SourceModule *m, Node *n) {
  static const char *const names[] = {"values", "keys", "entries", "matchAll", NULL};
  if (n->kind == N_FUNCTION) {
    return (n->flags & (F_GENERATOR | F_ASYNC)) == F_GENERATOR &&
           frontend_javascript(m);
  }
  return (named_call(n, names) && !plain_source(n)) ||
         (n->kind == N_INDEX && symbol_key(n->b, "iterator"));
}

static int names_iterator_method(Node *n) {
  static const char *const names[] = {"chunks",  "windows",  "drop",    "take",
                                      "some",    "every",    "find",    "forEach",
                                      "reduce",  "map",      "flatMap", "filter",
                                      "toArray", "includes", "join"};
  if (symbol_key(n, "dispose")) {
    return 1;
  }
  if ((n->kind != N_GET && n->kind != N_INDEX) || plain_source(n->a)) {
    return 0;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (literal_member(n, names[i])) {
      return 1;
    }
  }
  return 0;
}

/* The methods of Map, Set and WeakMap in ziran/javascript/collections. */
static int names_collection_method(Node *n) {
  static const char *const names[] = {"union",
                                      "intersection",
                                      "difference",
                                      "symmetricDifference",
                                      "isSubsetOf",
                                      "isSupersetOf",
                                      "isDisjointFrom",
                                      "getOrInsert",
                                      "getOrInsertComputed"};
  if (n->kind != N_GET && n->kind != N_INDEX) {
    return 0;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (literal_member(n, names[i])) {
      return 1;
    }
  }
  Node *owner = frontend_reference(n->a);
  return owner->kind == N_NAME &&
         ((!strcmp(owner->text, "Map") && literal_member(n, "groupBy")) ||
          ((!strcmp(owner->text, "Map") || !strcmp(owner->text, "Set") ||
            !strcmp(owner->text, "WeakMap")) &&
           literal_member(n, "prototype")));
}

/* A text method of a number whose operand may need conversion first, which a
 * number literal never does, or the object that holds these methods. */
static int converts_number_operand(Node *n) {
  static const char *const names[] = {"toFixed", "toExponential", "toPrecision",
                                      "toString"};
  if (n->kind == N_GET || n->kind == N_INDEX) {
    Node *owner = frontend_reference(n->a);
    return literal_member(n, "prototype") && owner->kind == N_NAME &&
           !strcmp(owner->text, "Number");
  }
  if (n->kind != N_CALL || !n->items || n->items->kind == N_NUMBER) {
    return 0;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (literal_member(n->a, names[i])) {
      return 1;
    }
  }
  return 0;
}

/* The operand that N reads to its end or steps itself, so that no method of the
 * iterator can be called on it. */
static Node *iterated_operand(Node *n) {
  static const char *const readers[] = {"from", "fromEntries", NULL};
  switch (n->kind) {
  case N_FOR_OF:
    return n->b;
  case N_GET:
    return !strcmp(n->text, "next") ? n->a : NULL;
  case N_CALL:
    return (n->flags & F_CONSTRUCT) || named_call(n, readers) ? n->items : NULL;
  default:
    return NULL;
  }
}

static void note_iterators(SourceModule *m, Node *n) {
  if (symbol_key(n, "asyncDispose")) {
    m->needs_javascript_promise = m->needs_javascript_async_disposable = 1;
  }
  if (n != m->iterated && !(n->flags & F_SPREAD) && makes_iterator(m, n)) {
    m->iterators |= ITERATORS_KEPT;
  }
  if (names_iterator_method(n)) {
    m->iterators |= ITERATOR_METHODS;
  }
  Node *operand = iterated_operand(n);
  if (operand) {
    m->iterated = frontend_reference(operand);
  }
}
