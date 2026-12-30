/* Annex B of ECMAScript. A function declared in a block of a sloppy function also
 * assigns a variable of that function, and a direct eval declares its variables in the
 * function that calls it. Both are written as ordinary syntax before names are bound.
 */

typedef struct AnnexPlace {
  Node *node;
  struct AnnexPlace *outer;
} AnnexPlace;

/* BODY is a function's or eval's own statements. SCOPE is the function that keeps the
 * variables, and NAMES collects them. */
typedef struct {
  Scope *scope;
  Node *body, *parameters, *names;
  Scope *caller;
} AnnexBody;

static Node *annex_node(Node *at, int kind, const char *text) {
  Node *n = source_node(at->source, kind, at->start);
  n->text = text;
  return n;
}

static Node *annex_binary(Node *at, const char *operator, Node * left, Node *right) {
  Node *n = annex_node(at, N_BINARY, operator);
  n->a = left;
  n->b = right;
  return n;
}

/* A name that is looked up as KEY from SCOPE, or from its place without one. It keeps
 * its text, which also names the functions that are assigned to it. */
static Node *annex_name(Node *at, const char *name, const char *key, Scope *scope) {
  Node *n = annex_node(at, N_NAME, name);
  n->b = annex_node(at, N_STRING, key);
  n->b->scope = scope;
  return n;
}

/* Whether N is the script of a sloppy direct eval, which is written as an arrow. */
static int eval_script(Node *n) {
  int flags = F_ANNEX_FUNCTION | F_ARROW;
  return n && n->kind == N_FUNCTION && (n->flags & flags) == flags;
}

static Symbol *find_name(Scope *scope, Node *n) {
  Symbol *s = n->b ? frontend_find(n->b->scope ? n->b->scope : scope, n->b->text, 0)
                   : frontend_find(scope, n->text, 0);
  while (s && export_name(s) && javascript_namespace_source(n->source->path)) {
    s = frontend_find(s->scope->parent, n->text, 0);
  }
  /* The script of an eval has other names for its caller's variables. */
  return s && s->alias && eval_script(s->scope->owner) ? s->alias : s;
}

static int annex_named(Node *names, const char *name) {
  for (; names; names = names->next) {
    if (!strcmp(names->text, name)) {
      return 1;
    }
  }
  return 0;
}

static void annex_add(Node **names, Node *at, const char *name) {
  if (!annex_named(*names, name)) {
    Node *n = annex_node(at, N_NAME, name);
    n->next = *names;
    *names = n;
  }
}

/* Whether the statements of LIST declare NAME for their block only. The functions at
 * the top of a function are variables of it. */
static int annex_lexical(Node *list, const char *name, int top) {
  for (Node *n = list; n; n = n->next) {
    if (n->kind == N_FUNCTION && !top && n->text && !strcmp(n->text, name)) {
      return 1;
    }
    if (n->kind == N_VARIABLES && !(n->flags & F_VAR)) {
      for (Node *b = n->items; b; b = b->next) {
        if (bound_name(b->a, name)) {
          return 1;
        }
      }
    }
  }
  return 0;
}

/* Whether a let, class, function or destructured catch parameter between CALLER and its
 * function already has NAME. A variable cannot pass it. */
static int annex_shadowed(Scope *caller, const char *name) {
  for (Scope *at = caller; at; at = at->parent) {
    int function =
        at->owner && at->owner->kind == N_FUNCTION && !eval_script(at->owner);
    Symbol *s = frontend_find(at, name, 0);
    if (s && s->scope == at && s->declaration) {
      Node *other = s->declaration;
      if ((other->kind == N_BIND && !(other->flags & F_VAR)) ||
          (other->kind == N_FUNCTION && !function) ||
          (other->kind == N_TRY && other->b && other->b->kind != N_NAME)) {
        return 1;
      }
    }
    if (function) {
      return 0;
    }
  }
  return 0;
}

/* Whether `var NAME` could stand in place of a function whose block is in OUTER. */
static int annex_allowed(AnnexBody *body, AnnexPlace *outer, const char *name) {
  if (!strcmp(name, "arguments")) {
    return 0;
  }
  for (; outer; outer = outer->outer) {
    Node *n = outer->node;
    if (n->kind == N_BLOCK ? annex_lexical(n->items, name, 0)
        : n->kind == N_TRY
            ? n->b && n->b->kind != N_NAME && bound_name(n->b, name) != NULL
        : n->a && n->a->kind == N_VARIABLES ? annex_lexical(n->a, name, 0)
                                            : 0) {
      return 0;
    }
  }
  for (Node *p = body->parameters; p; p = p->next) {
    if (bound_name(p->a, name)) {
      return 0;
    }
  }
  return !annex_lexical(body->body->items, name, 1) &&
         !(body->caller && annex_shadowed(body->caller, name));
}

static void annex_statement(AnnexBody *body, Node *n, AnnexPlace *outer) {
  if (!n) {
    return;
  }
  AnnexPlace place = {n, outer};
  switch (n->kind) {
  case N_BLOCK:
    for (Node *item = n->items; item; item = item->next) {
      if (item->kind != N_FUNCTION) {
        annex_statement(body, item, &place);
      } else if ((item->flags & F_ANNEX_FUNCTION) && item->text &&
                 annex_allowed(body, outer, item->text)) {
        /* Evaluating the declaration copies the block's function to the variable. */
        annex_add(&body->names, item, item->text);
        Node *copy = annex_node(item, N_EXPR, NULL);
        Node *variable = annex_name(item, item->text, item->text, body->scope);
        copy->a =
            annex_binary(item, "=", variable, annex_node(item, N_NAME, item->text));
        copy->next = item->next;
        item->next = copy;
        item = copy;
      }
    }
    break;
  case N_IF:
    annex_statement(body, n->b, outer);
    annex_statement(body, n->c, outer);
    break;
  case N_SWITCH:
  case N_DO:
  case N_WHILE:
    annex_statement(body, n->b, outer);
    break;
  case N_TRY:
    annex_statement(body, n->a, outer);
    annex_statement(body, n->c, &place);
    annex_statement(body, n->d, outer);
    break;
  case N_FOR:
  case N_FOR_IN:
  case N_FOR_OF:
    annex_statement(body, n->d, &place);
    break;
  default:
    break;
  }
}

static void annex_functions(AnnexBody *body) {
  for (Node *n = body->body->items; n; n = n->next) {
    if (n->kind != N_FUNCTION) {
      annex_statement(body, n, NULL);
    }
  }
}

/* Declares NAME as a variable at the start of BODY. */
static void annex_variable(Node *body, Node *at, const char *name) {
  Node *statement = annex_node(at, N_VARIABLES, NULL);
  statement->flags |= F_VAR;
  Node *bind = statement->items = annex_node(at, N_BIND, NULL);
  bind->a = annex_node(at, N_NAME, name);
  bind->annotation = annex_node(at, N_TYPE_NAME, "any");
  statement->next = body->items;
  body->items = statement;
}

static void annex_block_functions(Scope *scope, Node *body) {
  AnnexBody annex = {scope, body, scope->owner->items, NULL, NULL};
  annex_functions(&annex);
  for (Node *n = annex.names; n; n = n->next) {
    annex_variable(body, n, n->text);
  }
}

/* A variable that only an eval declares does not exist before that eval runs. Its name
 * stands for the hidden value once the hidden flag is set, and for the outer binding of
 * the name until then. */
enum { EVAL_READY, EVAL_VALUE, EVAL_GIVEN };

static const char *eval_key(Source *s, int part, const char *name) {
  static const char *const parts[] = {"[[ready ", "[[value ", "[[given "};
  size_t length = strlen(name);
  char *text = source_alloc(s->arena, length + 11);
  memcpy(text, parts[part], 8);
  memcpy(text + 8, name, length);
  memcpy(text + 8 + length, "]]", 3);
  return text;
}

static Node *eval_part(Node *at, int part, const char *name) {
  return annex_name(at, name, eval_key(at->source, part, name), NULL);
}

static int eval_variable(Symbol *s) {
  Node *decl = s ? s->declaration : NULL;
  return decl && decl->kind == N_EMPTY && (decl->flags & F_ANNEX_FUNCTION);
}

static Node *eval_outer(Node *at, Symbol *s) {
  return annex_name(at, s->name, s->name, s->scope->parent);
}

static Node *eval_flag(Node *at, const char *name, int ready) {
  Node *value = annex_node(at, N_BOOL, ready ? "true" : "false");
  value->number = ready;
  return annex_binary(at, "=", eval_part(at, EVAL_READY, name), value);
}

/* Turns N into READY ? INNER : OUTER. */
static void eval_choice(Node *n, const char *name, Node *inner, Node *outer) {
  Node *next = n->next;
  *n = *source_node(n->source, N_CONDITIONAL, n->start);
  n->next = next;
  n->a = eval_part(n, EVAL_READY, name);
  n->b = inner;
  n->c = outer;
}

static Symbol *eval_target(Scope *scope, Node *target) {
  Symbol *s = target && target->kind == N_NAME ? find_name(scope, target) : NULL;
  /* In the script of an eval the name already leads to the hidden value. */
  if (s && !target->b && !strncmp(s->name, "[[value ", 8)) {
    s = frontend_find(s->scope, target->text, 0);
  }
  return eval_variable(s) ? s : NULL;
}

static Node *eval_entry(Node *at, const char *name, int index) {
  Node *entry = annex_node(at, N_INDEX, NULL);
  entry->a = eval_part(at, EVAL_GIVEN, name);
  entry->b = annex_node(at, N_NUMBER, index ? "1" : "0");
  entry->b->number = index;
  return entry;
}

static Node *eval_given(Node *at, const char *name, int entry) {
  return entry ? eval_entry(at, name, 1) : eval_part(at, EVAL_GIVEN, name);
}

static int contains_eval(Node *n, int depth) {
  for (; n && depth < 512; n = n->next) {
    if (n->kind == N_CALL && n->a->kind == N_NAME && !strcmp(n->a->text, "eval")) {
      return 1;
    }
    if (n->kind != N_FUNCTION &&
        (contains_eval(n->a, depth + 1) || contains_eval(n->b, depth + 1) ||
         contains_eval(n->c, depth + 1) || contains_eval(n->items, depth + 1))) {
      return 1;
    }
    if (!depth) {
      break;
    }
  }
  return 0;
}

/* Rewrites a read, an assignment, typeof or delete of a variable of an eval. Returns
 * whether N changed. */
static int bind_eval_variable(Scope *scope, Node *n) {
  Symbol *s;
  if (n->kind == N_NAME && (s = eval_target(scope, n))) {
    eval_choice(n, s->name, eval_part(n, EVAL_VALUE, s->name), eval_outer(n, s));
    return 1;
  }
  if ((n->kind == N_UNARY || n->kind == N_POSTFIX) && (s = eval_target(scope, n->a))) {
    if (!strcmp(n->text, "delete")) {
      Node *reset = annex_binary(n, "=", eval_part(n, EVAL_VALUE, s->name),
                                 annex_node(n, N_UNDEFINED, NULL));
      Node *gone = eval_flag(n, s->name, 0), *done = annex_node(n, N_BOOL, "true");
      done->number = 1;
      Node *next = n->next;
      *n = *annex_binary(n, ",", annex_binary(n, ",", reset, gone), done);
      n->next = next;
      return 1;
    }
    Node *inner = source_alloc(n->source->arena, sizeof *inner), *outer;
    *inner = *n;
    outer = source_alloc(n->source->arena, sizeof *outer);
    *outer = *n;
    inner->next = outer->next = NULL;
    inner->a = eval_part(n, EVAL_VALUE, s->name);
    outer->a = eval_outer(n, s);
    eval_choice(n, s->name, inner, outer);
    return 1;
  }
  if (n->kind == N_BINARY && parse_assignment_operator(n->text) &&
      (s = eval_target(scope, n->a))) {
    const char *operator= n->text;
    /* The value can itself run an eval that declares the variable. The variable that
     * was there before it still gets the value. */
    int evaluates = contains_eval(n->b, 0);
    Node *value = n->b;
    if (evaluates) {
      value = annex_node(n, N_ARRAY, NULL);
      value->items = eval_part(n, EVAL_READY, s->name);
      value->items->next = n->b;
    }
    Node *given = annex_binary(n, "=", eval_part(n, EVAL_GIVEN, s->name), value);
    Node *inner = annex_binary(n, operator, eval_part(n, EVAL_VALUE, s->name),
                               eval_given(n, s->name, evaluates));
    Node *outer =
        annex_binary(n, operator, eval_outer(n, s), eval_given(n, s->name, evaluates));
    Node *choice = source_node(n->source, N_CONDITIONAL, n->start);
    eval_choice(choice, s->name, inner, outer);
    if (evaluates) {
      choice->a = eval_entry(n, s->name, 0);
    }
    Node *next = n->next;
    *n = *annex_binary(n, ",", given, choice);
    n->next = next;
    return 1;
  }
  return 0;
}

static void eval_pattern_names(Node **names, Node *pattern) {
  if (pattern->kind == N_NAME) {
    annex_add(names, pattern, pattern->text);
    return;
  }
  for (Node *b = pattern->items; b; b = b->next) {
    if (b->kind != N_EMPTY) {
      eval_pattern_names(names, b->a);
    }
  }
}

/* The names that `var` declares at or below statement N. */
static void eval_var_names(Node **names, Node *n) {
  if (!n) {
    return;
  }
  switch (n->kind) {
  case N_VARIABLES:
    for (Node *b = n->flags & F_VAR ? n->items : NULL; b; b = b->next) {
      eval_pattern_names(names, b->a);
    }
    break;
  case N_BLOCK:
    for (Node *item = n->items; item; item = item->next) {
      eval_var_names(names, item);
    }
    break;
  case N_IF:
    eval_var_names(names, n->b);
    eval_var_names(names, n->c);
    break;
  case N_SWITCH:
  case N_DO:
  case N_WHILE:
    eval_var_names(names, n->b);
    break;
  case N_TRY:
    eval_var_names(names, n->a);
    eval_var_names(names, n->c);
    eval_var_names(names, n->d);
    break;
  case N_FOR:
  case N_FOR_IN:
  case N_FOR_OF:
    eval_var_names(names, n->a);
    eval_var_names(names, n->d);
    break;
  default:
    break;
  }
}

/* The variables and functions that the script of an eval declares. */
static Node *eval_names(Node *body) {
  Node *names = NULL;
  eval_var_names(&names, body);
  for (Node *n = body->items; n; n = n->next) {
    if (n->kind == N_FUNCTION && n->text) {
      annex_add(&names, n, n->text);
    }
  }
  return names;
}

/* Whether an eval in a parameter's default declares another parameter of FUNCTION, or
 * the arguments that all functions but arrows have. */
static int eval_default_conflict(Node *function, Node *script) {
  for (Node *n = eval_names(script); n; n = n->next) {
    if (!strcmp(n->text, "arguments") && !(function->flags & F_ARROW)) {
      return 1;
    }
    for (Node *p = function->items; p; p = p->next) {
      if (bound_name(p->a, n->text)) {
        return 1;
      }
    }
  }
  return 0;
}

static Scope *eval_function_scope(Scope *scope) {
  while (scope && (!scope->owner || scope->owner->kind != N_FUNCTION ||
                   eval_script(scope->owner))) {
    scope = scope->parent;
  }
  return scope;
}

/* Inside the script of an eval its variables are those of the calling function. */
static void bind_eval_names(Frontend *f, Scope *scope, Node *body) {
  Scope *function = eval_function_scope(scope);
  for (Node *n = function ? eval_names(body) : NULL; n; n = n->next) {
    Symbol *target = frontend_find(function, n->text, 0);
    if (!target || target->scope != function || !target->declaration) {
      continue;
    }
    if (eval_variable(target)) {
      target = frontend_find(function, eval_key(n->source, EVAL_VALUE, n->text), 0);
    } else if (target->declaration->kind == N_BIND &&
               !(target->declaration->flags & F_VAR)) {
      continue;
    }
    Node *bind = annex_node(n, N_BIND, NULL);
    bind->flags |= F_VAR;
    bind->a = annex_node(n, N_NAME, n->text);
    bind->annotation = annex_node(n, N_TYPE_NAME, "any");
    frontend_declare(f, scope, n->text, bind, 0)->alias = target;
  }
}

/* Whether SCOPE is that of the script of an indirect eval. Function makes functions
 * with the same parent, but their own variables. The script is an arrow. */
static int indirect_script(SourceModule *m, Scope *scope) {
  Symbol *eval = frontend_find(scope, "eval", 0);
  return scope->parent && scope->parent == m->scope->parent && eval &&
         (scope->owner->flags & F_ARROW) && eval->builtin == FRONTEND_WINDOW_MEMBER;
}

static void eval_declare(Frontend *f, SourceModule *m, Scope *scope, Node *body,
                         Node *script, Node *names) {
  for (Node *n = names; n; n = n->next) {
    Symbol *s = frontend_find(scope, n->text, 0);
    if (!strcmp(n->text, "arguments") ||
        (s && s->scope == scope && !eval_variable(s))) {
      continue;
    }
    if (indirect_script(m, scope)) {
      /* A variable of the script, which is one of the global object. */
      annex_variable(body, n, n->text);
      hoist_variables(f, m, scope, body->items, 0);
      continue;
    }
    if (!s || s->scope != scope) {
      for (int part = EVAL_READY; part <= EVAL_GIVEN; part++) {
        annex_variable(body, n, eval_key(n->source, part, n->text));
        hoist_variables(f, m, scope, body->items, 0);
      }
      Node *marker = annex_node(n, N_EMPTY, n->text);
      marker->flags |= F_ANNEX_FUNCTION;
      frontend_declare(f, scope, n->text, marker, 0);
    }
    Node *ready = annex_node(n, N_EXPR, NULL);
    ready->a = eval_flag(n, n->text, 1);
    ready->next = script->items;
    script->items = ready;
  }
}

/* Parses the sloppy direct evals below N that name their script, and declares their
 * variables in the function whose scope is SCOPE and whose statements BODY holds. */
static void eval_declarations(Frontend *f, SourceModule *m, Scope *scope, Node *body,
                              Node *n, int depth) {
  for (; n && depth < 512; n = n->next) {
    if (n->kind == N_FUNCTION) {
      continue;
    }
    if (n->kind == N_CALL && n->a->kind == N_NAME && !strcmp(n->a->text, "eval") &&
        !(n->flags & (F_STRICT_EVAL | F_CONSTRUCT)) && one_text(n)) {
      Node *literal = n->items->kind == N_BINARY ? constant_script(n->items) : n->items;
      Node *script = literal && literal->kind == N_STRING && !literal->c
                         ? literal_script(n, literal, 0)
                         : NULL;
      if (script) {
        n->items = literal;
        literal->c = script;
        if (!(script->flags & F_STRICT_BODY)) {
          script->flags |= F_ANNEX_FUNCTION | F_ARROW;
          AnnexBody annex = {scope, script->a, NULL, eval_names(script->a), scope};
          annex_functions(&annex);
          eval_declare(f, m, scope, body, script->a, annex.names);
        }
        eval_declarations(f, m, scope, body, script->a->items, depth + 1);
        continue;
      }
    }
    eval_declarations(f, m, scope, body, n->a, depth + 1);
    eval_declarations(f, m, scope, body, n->b, depth + 1);
    eval_declarations(f, m, scope, body, n->c, depth + 1);
    eval_declarations(f, m, scope, body, n->d, depth + 1);
    eval_declarations(f, m, scope, body, n->items, depth + 1);
  }
}

/* The same for an eval in the default value or the pattern of parameter P. */
static void eval_parameters(Frontend *f, SourceModule *m, Scope *scope, Node *body,
                            Node *p) {
  eval_declarations(f, m, scope, body, p->b, 1);
  if (p->a->kind != N_NAME) {
    eval_declarations(f, m, scope, body, p->a, 1);
  }
}

/* Whether the block N has no names of its own. */
static int nameless_block(const Node *n) {
  for (const Node *s = n->items; s; s = s->next) {
    if (s->kind == N_VARIABLES) {
      for (const Node *item = s->items; item; item = item->next) {
        if (!(item->flags & F_VAR)) {
          return 0;
        }
      }
    } else if (s->kind != N_EXPR && s->kind != N_IF && s->kind != N_TRY &&
               s->kind != N_BLOCK && s->kind != N_THROW) {
      return 0;
    }
  }
  return 1;
}

/* Makes a direct eval outside the functions and the named blocks of a script an
 * indirect one: both have the names and the variables of the script. */
static void eval_globally(Node *n) {
  if (!n) {
    return;
  }
  switch (n->kind) {
  case N_CALL:
    if (n->a->kind == N_NAME && !strcmp(n->a->text, "eval") &&
        !(n->flags & (F_STRICT_EVAL | F_CONSTRUCT | F_OPTIONAL))) {
      n->a = annex_binary(n, ",", annex_node(n, N_NUMBER, "0"), n->a);
    }
    break;
  case N_BLOCK:
    if (!nameless_block(n)) {
      return;
    }
    break;
  case N_TRY:
    eval_globally(n->a);
    eval_globally(n->b ? NULL : n->c);
    eval_globally(n->d);
    return;
  case N_IF:
    eval_globally(n->c);
    break;
  case N_VARIABLES:
  case N_BIND:
  case N_EXPR:
  case N_BINARY:
  case N_UNARY:
  case N_GET:
  case N_INDEX:
    break;
  default:
    return;
  }
  eval_globally(n->a);
  eval_globally(n->b);
  for (Node *item = n->items; item; item = item->next) {
    eval_globally(item);
  }
}

static int source_evaluates(Source *s) {
  if (!s->evaluates) {
    s->evaluates = s->text && strstr(s->text, "eval") ? 2 : 1;
  }
  return s->evaluates == 2;
}
