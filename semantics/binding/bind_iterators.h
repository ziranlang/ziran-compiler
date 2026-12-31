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

static int names_table(Node *n) {
  return n->kind == N_NAME &&
         (!strcmp(n->text, "Map") || !strcmp(n->text, "Set") ||
          !strcmp(n->text, "WeakMap") || !strcmp(n->text, "WeakSet"));
}

/* Making a plain table from entries needs no function of the language, except for pairs
 * that are not arrays. A subclass, a prototype and a class passed on as a value can add
 * entries in ways of their own. */
static void note_tables(SourceModule *m, Node *n) {
  Node *table = NULL;
  if (n->kind == N_CALL && (n->flags & F_CONSTRUCT)) {
    table = frontend_reference(n->a);
    m->required_libraries[LIBRARY_TABLES] |=
        n->items && names_table(table) && strstr(table->text, "Map");
  } else if (n->kind == N_BINARY && !strcmp(n->text, "instanceof")) {
    table = frontend_reference(n->b);
  } else if (literal_member(n, "groupBy")) {
    table = frontend_reference(n->a);
  }
  if (table && names_table(table)) {
    m->known_table = table;
  } else if (names_table(n) && n != m->known_table) {
    m->required_libraries[LIBRARY_TABLES] = m->changes_tables = 1;
  }
}

/* Whether N names a typed array or something else that gives one. */
static int names_view(Node *n) {
  if (literal_member(n, "bytes")) {
    return 1;
  }
  const char *name = n->kind == N_NAME ? n->text : "";
  for (int kind = ZX_TA_I8; *name && kind < ZX_TA_COUNT; kind++) {
    if (!zx_buffer_or_data_view(kind) && !strcmp(name, zx_view_names[kind])) {
      return 1;
    }
  }
  return !strcmp(name, "TextEncoder");
}

/* A method that may get a pattern, whose function is in ziran/javascript/regexp. */
enum { PATTERN_OPERANDS = 1 << SOURCE_METHOD_KINDS };

/* Whether N can lead to an array that has a class of its own, that is a proxy or that
 * says how it takes part in concat. */
/* Whether N can make an object whose parent is an array: Object.create of anything but
 * null, a literal object or a prototype, or that function as a value. */
static int inherits_array(const SourceModule *m, Node *n) {
  Node *member = n->kind == N_CALL ? n->a : n;
  if (!literal_member(member, "create") ||
      member == (n->kind == N_CALL ? NULL : m->called_member)) {
    return 0;
  }
  Node *owner = frontend_reference(member->a);
  if (owner->kind != N_NAME || strcmp(owner->text, "Object")) {
    return 0;
  }
  Node *parent = n->kind == N_CALL ? n->items : NULL;
  return !parent || (parent->kind != N_NULL && parent->kind != N_OBJECT &&
                     !literal_member(parent, "prototype"));
}

/* new Array(...), Array(...) or Array.of(...). */
static int makes_array(const Node *call) {
  Node *made = frontend_reference(call->a);
  if (made->kind == N_GET) {
    made = frontend_reference(made->a);
  }
  return made->kind == N_NAME && !strcmp(made->text, "Array");
}

static int unusual_array(const SourceModule *m, Node *n) {
  static const char *const names[] = {"species", "isConcatSpreadable", "setPrototypeOf",
                                      "__proto__"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if ((n->kind == N_STRING && !strcmp(n->text, names[i])) ||
        literal_member(n, names[i])) {
      return 1;
    }
  }
  if (n->kind == N_NAME) {
    return !strcmp(n->text, "Proxy");
  }
  if (n->kind == N_UNARY && !strcmp(n->text, "[[ClassHeritage]]")) {
    Node *base = frontend_reference(n->a);
    return base->kind == N_NAME && !strcmp(base->text, "Array");
  }
  if (n->kind == N_CALL && n->items && n->items->next) {
    /* As in Object.defineProperty(list, "constructor", ...). */
    Node *key = n->items->next;
    if (key->kind == N_STRING && !strcmp(key->text, "constructor") &&
        !literal_member(frontend_reference(n->items), "prototype")) {
      return 1;
    }
  }
  if (n->kind == N_BINARY && !strcmp(n->text, "=")) {
    return (literal_member(n->a, "prototype") && n->b->kind != N_OBJECT &&
            (n->b->kind != N_CALL || makes_array(n->b)) &&
            !literal_member(n->b, "prototype")) ||
           (literal_member(n->a, "constructor") &&
            !literal_member(frontend_reference(n->a->a), "prototype"));
  }
  return inherits_array(m, n);
}

/* The kinds of plain value whose method in the call may need its operands converted,
 * which literals of the right type never do, or whose prototype or method the code
 * reads as a value, which can be called with any receiver. */
static unsigned converts_operand(SourceModule *m, Node *n) {
  unsigned kinds = 0;
  if (n->kind == N_GET || n->kind == N_INDEX) {
    Node *owner = frontend_reference(n->a);
    if (n->a->kind == N_GET && !strcmp(n->a->text, "prototype") &&
        (n->kind == N_GET || n->b->kind == N_STRING || symbol_key(n->b, n->b->text))) {
      n->a->flags |= F_NAMED_MEMBER;
    }
    for (int kind = 0; kind < SOURCE_VIEW_METHOD; kind++) {
      if (owner->kind == N_NAME && literal_member(n, "prototype") &&
          !strcmp(owner->text, source_method_owners[kind])) {
        kinds |= 1u << kind;
        if (kind == SOURCE_TEXT_METHOD) {
          kinds |= PATTERN_OPERANDS;
        }
      }
    }
    for (size_t i = 0; n != m->called_member && i < SOURCE_METHOD_COUNT; i++) {
      if (source_methods[i].export && literal_member(n, source_methods[i].name) &&
          source_methods[i].core / SOURCE_METHOD_KIND != SOURCE_VIEW_METHOD) {
        kinds |= source_pattern_method(&source_methods[i])
                     ? PATTERN_OPERANDS
                     : 1u << (source_methods[i].core / SOURCE_METHOD_KIND);
      }
    }
    return kinds;
  }
  if (n->kind != N_CALL || !n->a || (n->a->kind != N_GET && n->a->kind != N_INDEX)) {
    return 0;
  }
  m->called_member = n->a;
  for (size_t i = 0; i < SOURCE_METHOD_COUNT; i++) {
    const SourceMethod *method = &source_methods[i];
    /* A module that names no typed array leaves them to those that do. */
    if (!method->export || !literal_member(n->a, method->name) ||
        method->core / SOURCE_METHOD_KIND == SOURCE_VIEW_METHOD) {
      continue;
    }
    Node *operand = n->items;
    const char *takes = method->operands;
    while (operand && *takes && *takes != '-' &&
           (*takes == '+' || (*takes == 'a' && !(operand->flags & F_SPREAD)) ||
            operand->kind == (*takes == 'n' ? N_NUMBER : N_STRING))) {
      operand = operand->next;
      takes += *takes != '*' && *takes != '+';
    }
    if (*takes == '-' || *takes == 't' || *takes == 'p' || *takes == 'f' ||
        (operand && *takes)) {
      kinds |= source_pattern_method(method)
                   ? PATTERN_OPERANDS
                   : 1u << (method->core / SOURCE_METHOD_KIND);
    }
  }
  return kinds;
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
    m->required_libraries[LIBRARY_PROMISE] =
        m->required_libraries[LIBRARY_ASYNC_DISPOSABLE] = 1;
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
