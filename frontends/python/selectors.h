#ifndef ZIRAN_PYTHON_SELECTORS_H
#define ZIRAN_PYTHON_SELECTORS_H

/* The generated module owns these private dispatchers. User code has separate
   $v_ bindings. Determine all possible selector strings before binding the
   helpers, including calls made by other generated helpers. Escapes, spread
   arguments and nonliteral calls (such as Tk dispatch) keep every branch. */
typedef struct {
  const char *function, *parameter;
  unsigned argument, count, budget;
  const Node *names[64];
} PythonSelectors;

static int same_selector(const Node *a, const Node *b) {
  return a && a->text_length == b->text_length &&
         !memcmp(a->text, b->text, a->text_length);
}

static const Node *tested_selector(const PythonSelectors *set, const Node *test) {
  if (test->kind == N_BINARY && !strcmp(test->text, "===") && test->a->kind == N_NAME &&
      !strcmp(test->a->text, set->parameter) && test->b->kind == N_STRING) {
    return test->b;
  }
  return NULL;
}

static int selector_present(const PythonSelectors *set, const Node *name) {
  for (unsigned i = 0; i < set->count; i++) {
    if (same_selector(set->names[i], name)) {
      return 1;
    }
  }
  return 0;
}

/* The helpers that take a selector and pass it on: arithmetic through its general and
   integer paths, including reversed repetition and augmented assignment, and methods
   through the helpers of each kind of value. Collect the union of their literal calls.
   A name is only a forwarded selector inside these helpers. */
static int dispatcher(const PythonSelectors *set, const char *name) {
  static const char *const families[][8] = {
      {"$binary", "$binaryGeneral", "$integer", "$inplace"},
      {"$method", "$textMethod", "$codecMethod", "$formatMethod", "$numberMethod",
       "$bytesMethod", "$setMethod"}};
  if (!name || !strcmp(name, set->function)) {
    return name != NULL;
  }
  for (size_t i = 0; i < sizeof families / sizeof *families; i++) {
    for (size_t j = 1; !strcmp(families[i][0], set->function) && families[i][j]; j++) {
      if (!strcmp(families[i][j], name)) {
        return 1;
      }
    }
  }
  return 0;
}

/* The names in `' a b c '.includes(' ' + name + ' ')`, or NULL. */
static const Node *listed_selectors(const PythonSelectors *set, const Node *test) {
  const Node *sum = test->kind == N_CALL ? test->items : NULL;
  if (!sum || sum->next || test->a->kind != N_GET ||
      strcmp(test->a->text, "includes") || test->a->a->kind != N_STRING ||
      sum->kind != N_BINARY || strcmp(sum->text, "+") || sum->a->kind != N_BINARY ||
      strcmp(sum->a->text, "+") || sum->a->b->kind != N_NAME ||
      strcmp(sum->a->b->text, set->parameter)) {
    return NULL;
  }
  return test->a->a;
}

static int selector_listed(const PythonSelectors *set, const Node *list) {
  for (unsigned i = 0; i < set->count; i++) {
    const Node *name = set->names[i];
    size_t n = name->text_length;
    for (size_t at = 1; at + n < list->text_length; at++) {
      if (list->text[at - 1] == ' ' && list->text[at + n] == ' ' &&
          !memcmp(list->text + at, name->text, n)) {
        return 1;
      }
    }
  }
  return 0;
}

/* What TEST is for the selectors found so far: -1 when it cannot hold. */
static int selector_truth(const PythonSelectors *set, const Node *test) {
  const Node *list = listed_selectors(set, test);
  if (list) {
    return selector_listed(set, list) ? 0 : -1;
  }
  if (test->kind != N_BINARY) {
    return 0;
  }
  const Node *name = tested_selector(set, test);
  if (name) {
    return selector_present(set, name) ? 0 : -1;
  }
  if (!strcmp(test->text, "&&")) {
    return selector_truth(set, test->a) < 0 || selector_truth(set, test->b) < 0 ? -1
                                                                                : 0;
  }
  return !strcmp(test->text, "||") && selector_truth(set, test->a) < 0 &&
                 selector_truth(set, test->b) < 0
             ? -1
             : 0;
}

static int selector_calls(PythonSelectors *set, const Node *node, unsigned depth,
                          int forwarding) {
  for (const Node *n = node; n; n = n->next) {
    if (depth > 256 || !set->budget ||
        (n->kind == N_NAME && (!n->text || dispatcher(set, n->text)))) {
      return 0;
    }
    set->budget--;
    if (n->kind == N_CALL && n->a && n->a->kind == N_NAME &&
        dispatcher(set, n->a->text)) {
      const Node *arg = n->items;
      /* Arguments behind the selector may be spread. */
      int spread = arg && (arg->flags & F_SPREAD);
      if (arg && set->argument) {
        arg = arg->next;
        spread |= arg && (arg->flags & F_SPREAD);
      }
      if (spread || (n->flags & F_CONSTRUCT) || !arg) {
        return 0;
      }
      if (arg->kind != N_STRING) {
        if (!forwarding || arg->kind != N_NAME || !arg->text ||
            strcmp(arg->text, set->parameter)) {
          return 0;
        }
      } else if (!selector_present(set, arg)) {
        if (set->count == sizeof set->names / sizeof *set->names) {
          return 0;
        }
        set->names[set->count++] = arg;
      }
    } else {
      int body =
          n->kind == N_FUNCTION ? depth == 1 && dispatcher(set, n->text) : forwarding;
      if (!selector_calls(set, n->a, depth + 1, body)) {
        return 0;
      }
    }
    /* A recursive call under op === "*" cannot introduce multiplication
       into a module that never requests it. */
    int reached = !(forwarding && n->kind == N_IF && selector_truth(set, n->a) < 0);
    if (!selector_calls(set, n->items, depth + 1, forwarding) ||
        (reached && !selector_calls(set, n->b, depth + 1, forwarding)) ||
        !selector_calls(set, n->c, depth + 1, forwarding) ||
        !selector_calls(set, n->d, depth + 1, forwarding)) {
      return 0;
    }
  }
  return 1;
}

/* Only fold conditions in boolean context. A known result (-1 for false,
   1 for true) is safe to discard. An unknown left operand must still run
   even when the right operand would determine the result. */
static int selector_condition(const PythonSelectors *set, Node **condition) {
  Node *test = *condition;
  const Node *list = listed_selectors(set, test);
  if (list) {
    return selector_listed(set, list) ? 0 : -1;
  }
  if (test->kind != N_BINARY) {
    return 0;
  }
  const Node *name = tested_selector(set, test);
  if (name) {
    return !selector_present(set, name) ? -1 : set->count == 1;
  }
  int stop = !strcmp(test->text, "&&") ? -1 : !strcmp(test->text, "||") ? 1 : 0;
  if (!stop) {
    return 0;
  }
  int left = selector_condition(set, &test->a);
  if (left == stop) {
    return stop;
  }
  int right = selector_condition(set, &test->b);
  if (left) {
    *condition = test->b;
    return right;
  }
  if (right == -stop) {
    *condition = test->a;
  }
  return 0;
}

/* These private dispatchers never reassign the parameter. Retain lexical
   blocks when folding an if/else chain. Stop at nested functions. */
static void prune_dispatch(const PythonSelectors *set, Node **link) {
  while (*link) {
    Node *n = *link;
    if (n->kind == N_IF) {
      int result = selector_condition(set, &n->a);
      if (result) {
        Node *branch = result > 0 ? n->b : n->c;
        if (branch) {
          branch->next = n->next;
          *link = branch;
          continue;
        }
        n->kind = N_EMPTY;
        n->a = n->b = NULL;
      } else {
        prune_dispatch(set, &n->b);
        prune_dispatch(set, &n->c);
      }
    } else if (n->kind == N_BLOCK) {
      prune_dispatch(set, &n->items);
    }
    link = &n->next;
  }
}

/* A selector found late can reach a branch that was skipped before it. */
static int collect_selectors(PythonSelectors *set, const Node *root) {
  unsigned count;
  do {
    count = set->count;
    if (!selector_calls(set, root, 0, 0)) {
      return 0;
    }
  } while (set->count != count);
  return count > 0;
}

static PythonSelectors selector_set(const char *function, const char *parameter,
                                    unsigned argument) {
  return (PythonSelectors){.function = function,
                           .parameter = parameter,
                           .argument = argument,
                           .budget = 1u << 20};
}

static void prune_selectors(const PythonSelectors *set, Node *root) {
  for (Node *n = root->items; n; n = n->next) {
    if (n->kind == N_FUNCTION && dispatcher(set, n->text)) {
      prune_dispatch(set, &n->a);
    }
  }
}

static void python_selectors(Node *root, const char *function, const char *parameter,
                             unsigned argument) {
  PythonSelectors set = selector_set(function, parameter, argument);
  if (collect_selectors(&set, root)) {
    prune_selectors(&set, root);
  }
}

/* Selector folding can remove the last use of a whole family of private
   helpers. Keep every initializer and all user code as roots. References
   include first-class values and callbacks, not just direct calls. */
typedef struct {
  const Node **functions;
  unsigned count, live, budget;
} PythonHelpers;

static int private_helper(const Node *n, size_t prefix) {
  return n->start < prefix && n->kind == N_FUNCTION && n->text && n->text[0] == '$' &&
         !(n->flags & (F_EXPORT | F_DEFAULT | F_CLASS));
}

/* A property that a private helper gets at the start, such as its name in Python.
   It matters only where the helper itself is used. */
static const Node *helper_property(const Node *n, size_t prefix) {
  const Node *set = n->kind == N_EXPR && n->start < prefix ? n->a : NULL;
  if (!set || set->kind != N_BINARY || strcmp(set->text, "=") ||
      set->a->kind != N_GET || set->a->a->kind != N_NAME) {
    return NULL;
  }
  int value = set->b->kind;
  return value == N_STRING || value == N_BOOL || value == N_NAME || value == N_FUNCTION
             ? set->a->a
             : NULL;
}

static int live_helper(const PythonHelpers *set, const Node *name) {
  for (unsigned i = 0; i < set->count; ++i) {
    if (!strcmp(name->text, set->functions[i]->text)) {
      return i < set->live;
    }
  }
  return 1;
}

static int helper_references(PythonHelpers *set, const Node *n, unsigned depth) {
  if (depth > 256 || !set->budget) {
    return 0;
  }
  set->budget--;
  if (n->kind == N_NAME && n->text && n->text[0] == '$') {
    for (unsigned i = set->live; i < set->count; ++i) {
      const Node *fn = set->functions[i];
      if (!strcmp(n->text, fn->text)) {
        set->functions[i] = set->functions[set->live];
        set->functions[set->live++] = fn;
        break;
      }
    }
  }
  const Node *children[] = {n->a, n->b, n->c, n->d, n->items};
  for (unsigned i = 0; i < sizeof children / sizeof *children; ++i) {
    for (const Node *child = children[i]; child; child = child->next) {
      if (!helper_references(set, child, depth + 1)) {
        return 0;
      }
    }
  }
  return 1;
}

/* An event that the program can't cause leaves `undefined` in the place of the helper
   for it. The names are constants of the helper that hold such a value. */
typedef struct {
  const char *names[16];
  unsigned count;
} PythonAbsent;

static int absent_value(const PythonAbsent *set, const Node *n) {
  if (!n) {
    return 0;
  }
  if (n->kind == N_NAME && n->text) {
    for (unsigned i = 0; i < set->count; i++) {
      if (!strcmp(n->text, set->names[i])) {
        return 1;
      }
    }
    return !strcmp(n->text, "undefined");
  }
  /* The rest of an optional chain is skipped with its start. */
  return n->kind == N_UNDEFINED ||
         ((n->kind == N_CALL || n->kind == N_GET) &&
          ((n->flags & F_OPTIONAL) || (n->a && n->a->kind == N_CALL)) &&
          absent_value(set, n->a));
}

/* What the condition N is: 1 or -1 when the absent values decide it. */
static int absent_truth(const PythonAbsent *set, const Node *n) {
  if (absent_value(set, n)) {
    return -1;
  }
  if (n->kind == N_UNARY && n->text && !strcmp(n->text, "!")) {
    return -absent_truth(set, n->a);
  }
  if (n->kind != N_BINARY) {
    return 0;
  }
  int same = !strcmp(n->text, "==="), other = !strcmp(n->text, "!==");
  if ((same || other) && absent_value(set, n->a) && absent_value(set, n->b)) {
    return same ? 1 : -1;
  }
  int stop = !strcmp(n->text, "&&") ? -1 : !strcmp(n->text, "||") ? 1 : 0;
  int left = stop ? absent_truth(set, n->a) : 0;
  return !left ? 0 : left == stop ? stop : absent_truth(set, n->b);
}

static void replace_node(Node *n, const Node *value) {
  Node *next = n->next;
  *n = *value;
  n->next = next;
}

static void prune_absent(PythonAbsent *set, Node *list) {
  for (Node *n = list; n; n = n->next) {
    if (n->kind == N_BIND && n->a && n->a->kind == N_NAME && n->b &&
        absent_value(set, n->b) &&
        set->count < sizeof set->names / sizeof *set->names) {
      set->names[set->count++] = n->a->text;
    }
    if (n->kind == N_IF) {
      int result = absent_truth(set, n->a);
      Node *branch = result > 0 ? n->b : n->c;
      if (result && branch) {
        replace_node(n, branch);
      } else if (result) {
        n->kind = N_EMPTY;
        n->a = n->b = n->c = NULL;
      }
    } else if (n->kind == N_CONDITIONAL) {
      int result = absent_truth(set, n->a);
      if (result) {
        replace_node(n, result > 0 ? n->b : n->c);
      }
    } else if (n->kind == N_BINARY && !strcmp(n->text, "??") &&
               absent_value(set, n->a)) {
      replace_node(n, n->b);
    } else if (n->kind == N_BINARY && !strcmp(n->text, "&&") &&
               absent_truth(set, n->a) > 0) {
      replace_node(n, n->b);
    }
    prune_absent(set, n->a);
    prune_absent(set, n->b);
    prune_absent(set, n->c);
    prune_absent(set, n->d);
    prune_absent(set, n->items);
  }
}

static void python_prune_absent(Node *root, size_t prefix) {
  for (Node *n = root->items; n; n = n->next) {
    if (n->start < prefix) {
      PythonAbsent set = {0};
      Node *next = n->next;
      n->next = NULL;
      prune_absent(&set, n);
      n->next = next;
    }
  }
}

static void python_prune_helpers(Arena *arena, Node *root, size_t prefix) {
  PythonHelpers set = {.budget = 1u << 20};
  size_t count = 0;
  for (Node *n = root->items; n; n = n->next) {
    if (private_helper(n, prefix)) {
      count++;
    }
  }
  if (!count) {
    return;
  }
  set.functions = source_alloc(arena, count * sizeof *set.functions);
  for (Node *n = root->items; n; n = n->next) {
    if (private_helper(n, prefix)) {
      set.functions[set.count++] = n;
    }
  }
  for (Node *n = root->items; n; n = n->next) {
    if (!private_helper(n, prefix) && !helper_property(n, prefix) &&
        !helper_references(&set, n, 0)) {
      return;
    }
  }
  /* The live prefix doubles as a queue, including mutually recursive groups. The
     properties of a helper can reach further ones. */
  unsigned done = 0, before;
  do {
    before = set.live;
    for (; done < set.live; ++done) {
      if (!helper_references(&set, set.functions[done], 0)) {
        return;
      }
    }
    for (Node *n = root->items; n; n = n->next) {
      const Node *owner = private_helper(n, prefix) ? NULL : helper_property(n, prefix);
      if (owner && live_helper(&set, owner) && !helper_references(&set, n, 0)) {
        return;
      }
    }
  } while (set.live != before || done < set.live);
  Node **link = &root->items;
  while (*link) {
    unsigned i = set.live;
    while (i < set.count && set.functions[i] != *link) {
      ++i;
    }
    const Node *owner = i < set.count ? NULL : helper_property(*link, prefix);
    if (i < set.count || (owner && !live_helper(&set, owner))) {
      *link = (*link)->next;
    } else {
      link = &(*link)->next;
    }
  }
}
#endif
