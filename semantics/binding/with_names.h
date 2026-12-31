/* The names in the body of a `with` statement. The parser writes `with (E) S` as
 *
 *   { const [[object]] = E; { const [[with]] = Object([[object]]); S } }
 *
 * and a name of S that is declared outside of it may be a property of that object. Each
 * use becomes a choice between the two in ordinary syntax. */

static int with_block(Node *n) {
  Node *first = n->items;
  return first && first->kind == N_VARIABLES && first->items &&
         first->items->a->kind == N_NAME &&
         !strcmp(first->items->a->text, "[[object]]");
}

static Node *with_text(Node *at, const char *text) {
  Node *n = annex_node(at, N_STRING, text);
  n->text_length = strlen(text);
  return n;
}

/* The scope of the innermost `with` that NAME passes from SCOPE to its declaration. */
static Scope *with_scope(Scope *scope, Node *name) {
  const char *key = !name || name->kind != N_NAME ? "[["
                    : name->b                     ? name->b->text
                                                  : name->text;
  if (!strncmp(key, "[[", 2) || !strcmp(key, "Function") || !strcmp(key, "import") ||
      (name->flags & F_INTRINSIC_OBJECT)) {
    return NULL;
  }
  if (name->b) {
    scope = name->b->scope ? name->b->scope : scope;
  }
  Symbol *with = frontend_find(scope, "[[with]]", 0);
  if (!with) {
    return NULL;
  }
  Symbol *s = find_name(scope, name);
  for (Scope *at = scope; at && at != with->scope; at = at->parent) {
    if (s && s->scope == at) {
      return NULL;
    }
  }
  return with->scope;
}

/* Declares a variable for the expression AT where every run of it has its own: in the
 * nearest function with statements, or in the block of the `with`. */
static const char *with_variable(Frontend *f, SourceModule *m, Scope *scope,
                                 Scope *with, Node *at, const char *part) {
  char *key = source_alloc(at->source->arena, 40);
  snprintf(key, 40, "[[%s%zu]]", part, ++f->with_variables);
  while (scope != with && !(scope->owner && scope->owner->kind == N_FUNCTION &&
                            !eval_script(scope->owner) && scope->owner->a &&
                            scope->owner->a->scope == scope)) {
    scope = scope->parent;
  }
  Node *body = scope == with ? with->owner : scope->owner->a;
  annex_variable(body, scope == with ? body : at, key);
  Node *statement = body->items, *rest = statement->next;
  statement->next = NULL;
  if (scope == with) {
    statement->flags &= ~(unsigned)F_VAR;
    predeclare(f, m, scope, statement, 0);
  } else {
    hoist_variables(f, m, scope, statement, 0);
  }
  bind_node(f, m, scope, statement);
  statement->next = rest;
  return key;
}

static Node *with_name(Node *at, const char *key) {
  return annex_node(at, N_NAME, key);
}

static Node *with_object(Node *at, Scope *with) {
  return annex_name(at, "[[with]]", "[[with]]", with);
}

static Node *with_choice(Node *at, Node *test, Node *yes, Node *no) {
  Node *n = annex_node(at, N_CONDITIONAL, NULL);
  n->a = test;
  n->b = yes;
  n->c = no;
  return n;
}

static Node *with_not(Node *value) {
  Node *n = annex_node(value, N_UNARY, "!");
  n->a = value;
  return n;
}

static Node *with_is(Node *at, Node *value, const char *kind) {
  Node *type = annex_node(at, N_UNARY, "typeof");
  type->a = value;
  return annex_binary(at, "===", type, with_text(at, kind));
}

static Node *with_member(Node *at, Scope *with, const char *name) {
  Node *n = annex_node(at, N_GET, name);
  n->a = with_object(at, with);
  return n;
}

static Node *with_has(Node *at, Scope *with, const char *name) {
  return annex_binary(at, "in", with_text(at, name), with_object(at, with));
}

/* HasBinding: the object has the property, and its @@unscopables do not hide it. */
static Node *with_test(Frontend *f, Node *at, Scope *with, const char *name) {
  Node *symbol = annex_node(at, N_GET, "unscopables");
  symbol->a = annex_name(at, "Symbol", "Symbol", f->builtins);
  Node *hidden = annex_node(at, N_INDEX, NULL);
  hidden->a = with_object(at, with);
  hidden->b = symbol;
  Node *set = annex_binary(
      at, "=", annex_name(at, "[[unscopables]]", "[[unscopables]]", with), hidden);
#define UNSCOPABLES annex_name(at, "[[unscopables]]", "[[unscopables]]", with)
  Node *object = annex_binary(
      at, "||",
      annex_binary(at, "&&", with_is(at, UNSCOPABLES, "object"),
                   annex_binary(at, "!==", UNSCOPABLES, annex_node(at, N_NULL, NULL))),
      with_is(at, UNSCOPABLES, "function"));
  Node *blocked = annex_node(at, N_GET, name);
  blocked->a = UNSCOPABLES;
#undef UNSCOPABLES
  Node *allowed = with_not(annex_binary(at, "&&", object, blocked));
  return annex_binary(at, "&&", with_has(at, with, name),
                      annex_binary(at, ",", set, allowed));
}

/* What strict code does when the property has left since the test. No scope or object
 * has this name, so that its use is the ReferenceError. */
static Node *with_missing(Node *at, const char *name) {
  size_t size = strlen(name) + sizeof " is not defined";
  char *text = source_alloc(at->source->arena, size);
  snprintf(text, size, "%s is not defined", name);
  Node *missing = annex_name(at, text, "[[missing]]", NULL);
  missing->missing_with_name = 1;
  return missing;
}

/* GetBindingValue: the property may have left since the test. */
static Node *with_read(Node *at, Scope *with, const char *name, int strict) {
  return with_choice(at, with_has(at, with, name), with_member(at, with, name),
                     strict ? with_missing(at, name)
                            : annex_node(at, N_UNDEFINED, NULL));
}

/* SetMutableBinding asks for the property again, and only strict code minds. */
static Node *with_write(Node *at, Scope *with, const char *name, Node *value,
                        int strict) {
  Node *has = with_has(at, with, name);
  Node *set = annex_binary(at, "=", with_member(at, with, name), value);
  return strict ? with_choice(at, has, set, with_missing(at, name))
                : annex_binary(at, ",", has, set);
}

static Node *with_outer(Node *name, Scope *with) {
  return annex_name(name, name->text, name->b ? name->b->text : name->text,
                    with->parent);
}

static void with_replace(Node *n, Node *value) {
  Node *next = n->next;
  int spread = n->flags & F_SPREAD;
  *n = *value;
  n->next = next;
  n->flags |= spread;
}

static Node *with_copy(Node *n, Node *operand) {
  Node *copy = source_alloc(n->source->arena, sizeof *copy);
  *copy = *n;
  copy->next = NULL;
  copy->a = operand;
  copy->flags &= ~(unsigned)F_SPREAD;
  return copy;
}

/* The place of the write is chosen before the value is made. */
static void with_assignment(Frontend *f, SourceModule *m, Scope *scope, Scope *with,
                            Node *n) {
  const char *name = n->a->text, *op = n->text;
  int strict = !sloppy_scope(m, scope);
  const char *known = with_variable(f, m, scope, with, n, "found");
  const char *given = with_variable(f, m, scope, with, n, "given");
  Node *value = n->b,
       *test = annex_binary(n, "=", with_name(n, known), with_test(f, n, with, name));
  Node *kept = annex_name(n, name, given, NULL);
  Node *write = with_choice(
      n, with_name(n, known), with_write(n, with, name, with_name(n, given), strict),
      annex_binary(n, "=", with_outer(n->a, with), with_name(n, given)));
  if (strcmp(op, "=")) {
    size_t length = strlen(op) - 1;
    char *plain = source_alloc(n->source->arena, length + 1);
    memcpy(plain, op, length);
    const char *old = with_variable(f, m, scope, with, n, "old");
    Node *read = annex_binary(n, "=", with_name(n, old),
                              with_choice(n, with_name(n, known),
                                          with_read(n, with, name, strict),
                                          with_outer(n->a, with)));
    if (!strcmp(plain, "&&") || !strcmp(plain, "||") || !strcmp(plain, "??")) {
      Node *rest = annex_binary(n, ",", annex_binary(n, "=", kept, value), write);
      write = annex_binary(n, plain, with_name(n, old), rest);
    } else {
      Node *result = annex_binary(n, plain, with_name(n, old), value);
      write = annex_binary(n, ",", annex_binary(n, "=", kept, result), write);
    }
    write = annex_binary(n, ",", read, write);
  } else {
    write = annex_binary(n, ",", annex_binary(n, "=", kept, value), write);
  }
  with_replace(n, annex_binary(n, ",", test, write));
}

/* `++` and `--` read the property and write it back. */
static void with_step(Frontend *f, SourceModule *m, Scope *scope, Scope *with,
                      Node *n) {
  const char *name = n->a->text;
  int strict = !sloppy_scope(m, scope);
  const char *stepped = with_variable(f, m, scope, with, n, "stepped");
  const char *result = with_variable(f, m, scope, with, n, "result");
  Node *read =
      annex_binary(n, "=", with_name(n, stepped), with_read(n, with, name, strict));
  Node *step =
      annex_binary(n, "=", with_name(n, result), with_copy(n, with_name(n, stepped)));
  Node *write = with_write(n, with, name, with_name(n, stepped), strict);
  Node *steps = annex_binary(n, ",", annex_binary(n, ",", read, step),
                             annex_binary(n, ",", write, with_name(n, result)));
  with_replace(n, with_choice(n, with_test(f, n, with, name), steps,
                              with_copy(n, with_outer(n->a, with))));
}

/* A function that the object holds is called on it. */
static void with_call(Frontend *f, SourceModule *m, Scope *scope, Scope *with,
                      Node *n) {
  const char *name = n->a->text;
  const char *known = with_variable(f, m, scope, with, n, "found");
  const char *callee = with_variable(f, m, scope, with, n, "callee");
  Node *test = annex_binary(n, "=", with_name(n, known), with_test(f, n, with, name));
  Node *get =
      annex_binary(n, "=", with_name(n, callee),
                   with_choice(n, with_name(n, known),
                               with_read(n, with, name, !sloppy_scope(m, scope)),
                               with_outer(n->a, with)));
  Node *apply = annex_node(n, N_CALL, NULL);
  apply->a = annex_node(n, N_GET, "apply");
  apply->a->a = with_name(n, "[[Object]]");
  Node *list = annex_node(n, N_ARRAY, NULL);
  list->items = n->items;
  apply->items = with_name(n, callee);
  apply->items->next = with_choice(n, with_name(n, known), with_object(n, with),
                                   annex_node(n, N_UNDEFINED, NULL));
  apply->items->next->next = list;
  with_replace(n, annex_binary(n, ",", test, annex_binary(n, ",", get, apply)));
}

/* An eval that the object does not hold stays a direct one. */
static void with_eval(Frontend *f, Node *n, Scope *with) {
  Node *held = annex_node(n, N_CALL, NULL), *text = with_copy(n->items, NULL);
  held->a = with_member(n, with, "eval");
  held->items = text;
  text->c = NULL;
  Node *name = with_copy(n->a, NULL);
  name->flags |= F_INTRINSIC_OBJECT;
  with_replace(n,
               with_choice(n, with_test(f, n, with, "eval"), held, with_copy(n, name)));
}

/* Rewrites a use of a name that a `with` may hold. */
static void bind_with_name(Frontend *f, SourceModule *m, Scope *scope, Node *n) {
  Scope *with;
  if (n->kind == N_NAME && (with = with_scope(scope, n))) {
    with_replace(n, with_choice(n, with_test(f, n, with, n->text),
                                with_read(n, with, n->text, !sloppy_scope(m, scope)),
                                with_outer(n, with)));
  } else if ((n->kind == N_UNARY || n->kind == N_POSTFIX) &&
             (!strcmp(n->text, "typeof") || !strcmp(n->text, "delete") ||
              !strcmp(n->text, "++") || !strcmp(n->text, "--")) &&
             (with = with_scope(scope, n->a))) {
    const char *name = n->a->text;
    Node *inner;
    if (!strcmp(n->text, "typeof")) {
      inner = with_read(n, with, name, 0);
    } else if (!strcmp(n->text, "delete")) {
      inner = with_member(n, with, name);
    } else {
      with_step(f, m, scope, with, n);
      return;
    }
    with_replace(n, with_choice(n, with_test(f, n, with, name), with_copy(n, inner),
                                with_copy(n, with_outer(n->a, with))));
  } else if (n->kind == N_BINARY && parse_assignment_operator(n->text) &&
             (with = with_scope(scope, n->a))) {
    with_assignment(f, m, scope, with, n);
  } else if (n->kind == N_CALL && !(n->flags & (F_CONSTRUCT | F_OPTIONAL)) &&
             (with = with_scope(scope, n->a))) {
    if (!strcmp(n->a->text, "eval") && n->items && !n->items->next &&
        n->items->kind == N_STRING) {
      with_eval(f, n, with);
    } else {
      with_call(f, m, scope, with, n);
    }
  }
}

/* The initializers of `var` below a `with` are assignments, for it may hold the names.
 */
static int with_initializers(Scope *scope, Node *n) {
  if (!(n->flags & F_VAR) || !frontend_find(scope, "[[with]]", 0)) {
    return 0;
  }
  Node *all = NULL;
  for (Node *b = n->items; b; b = b->next) {
    if (b->b) {
      Node *set = annex_binary(b, "=", b->a, b->b);
      all = all ? annex_binary(b, ",", all, set) : set;
    }
  }
  if (!all) {
    return 0;
  }
  Node *next = n->next;
  *n = *annex_node(n, N_EXPR, NULL);
  n->next = next;
  n->a = all;
  return 1;
}
