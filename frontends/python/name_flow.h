/* Finds the reads of a name that may have no value yet, or no longer. Only these are
 * checked while the program runs. A read counts as safe when every way to it stores the
 * name, so a mistake here can only add a check. */
#ifndef PYTHON_NAME_FLOW_H
#define PYTHON_NAME_FLOW_H

/* The names that surely have a value: ENDED when nothing gets here, and one byte for
 * each binding of the scope. */
typedef struct Names {
  int ended;
  unsigned char *known;
} Names;

typedef struct NameFlow {
  Python *p;
  ScopePy *scope;
  size_t count;
  Names *breaks, *exit;
} NameFlow;

static Names names_copy(NameFlow *f, const Names *from) {
  Names copy = {from->ended, source_alloc(f->p->arena, f->count + 1)};
  memcpy(copy.known, from->known, f->count);
  return copy;
}

static void names_join(NameFlow *f, Names *into, const Names *from) {
  if (from->ended) {
    return;
  }
  for (size_t i = 0; i < f->count; i++) {
    into->known[i] = from->known[i] && (into->ended || into->known[i]);
  }
  into->ended = 0;
}

/* The function's own variable, without the names that it takes from outside. */
static Binding *flow_binding(NameFlow *f, const char *name) {
  Binding *b = lookup(f->scope, name);
  return b && (!b->outer || b->parameter) ? b : NULL;
}

static void flow_store(NameFlow *f, Names *names, const char *name, int known) {
  Binding *b = flow_binding(f, name);
  if (b) {
    names->known[b->index] = known;
  }
}

static void flow_read(NameFlow *f, Names *names, Tree *n, const char *name) {
  Binding *b = flow_binding(f, name);
  n->unset |= b && !names->ended && !names->known[b->index];
}

/* Leaves out the names that something inside N deletes. */
static void flow_deletions(NameFlow *f, Names *names, Tree *n) {
  for (; n; n = n->next) {
    if (is(n, "Name") && is(field(n, "ctx"), "Del")) {
      flow_store(f, names, text(n, "id"), 0);
    } else if (is(n, "ExceptHandler")) {
      flow_store(f, names, text(n, "name"), 0);
    }
    if (!function(n) && !is(n, "ClassDef")) {
      flow_deletions(f, names, n->child);
    }
  }
}

static void flow_expression(NameFlow *f, Names *names, Tree *n);

static void flow_children(NameFlow *f, Names *names, Tree *n) {
  for (Tree *child = n ? n->child : NULL; child; child = child->next) {
    flow_expression(f, names, child);
  }
}

static void flow_list(NameFlow *f, Names *names, Tree *n) {
  for (; n; n = more(n)) {
    flow_expression(f, names, n);
  }
}

static void flow_expression(NameFlow *f, Names *names, Tree *n) {
  if (!n) {
    return;
  }
  if (is(n, "Name")) {
    if (is(field(n, "ctx"), "Load")) {
      flow_read(f, names, n, text(n, "id"));
    } else {
      flow_store(f, names, text(n, "id"), 1);
    }
  } else if (is(n, "NamedExpr")) {
    flow_expression(f, names, field(n, "value"));
    flow_expression(f, names, field(n, "target"));
  } else if (is(n, "BoolOp")) {
    Tree *first = field(n, "values");
    flow_expression(f, names, first);
    Names rest = names_copy(f, names);
    flow_list(f, &rest, more(first));
  } else if (is(n, "IfExp")) {
    flow_expression(f, names, field(n, "test"));
    Names other = names_copy(f, names);
    flow_expression(f, names, field(n, "body"));
    flow_expression(f, &other, field(n, "orelse"));
    names_join(f, names, &other);
  } else if (is(n, "Lambda")) {
    Tree *args = field(n, "args");
    flow_list(f, names, field(args, "defaults"));
    flow_list(f, names, field(args, "kw_defaults"));
  } else if (field(n, "generators")) {
    /* The variables of a comprehension are its own. */
    Tree *first = field(n, "generators");
    flow_expression(f, names, field(first, "iter"));
    Names inner = names_copy(f, names);
    for (Tree *g = first; g; g = more(g)) {
      flow_expression(f, &inner, g == first ? NULL : field(g, "iter"));
      flow_expression(f, &inner, field(g, "target"));
      flow_list(f, &inner, field(g, "ifs"));
    }
    flow_expression(f, &inner, field(n, "key"));
    flow_expression(f, &inner, field(n, "value"));
    flow_expression(f, &inner, field(n, "elt"));
  } else {
    flow_children(f, names, n);
  }
}

static void flow_block(NameFlow *f, Names *names, Tree *body);

static void flow_pattern(NameFlow *f, Names *names, Tree *n) {
  if (is(n, "MatchAs") || is(n, "MatchStar")) {
    flow_store(f, names, text(n, "name"), 1);
  } else if (is(n, "MatchMapping")) {
    flow_store(f, names, text(n, "rest"), 1);
  }
  for (Tree *child = n->child; child; child = child->next) {
    if (!strncmp(child->kind, "Match", 5)) {
      flow_pattern(f, names, child);
    } else {
      flow_expression(f, names, child);
    }
  }
}

static void flow_loop(NameFlow *f, Names *names, Tree *n) {
  Tree *test = field(n, "test"), *constant = field(test, "value");
  int forever = is(test, "Constant") && constant &&
                (!strcmp(constant->text, "true") || !strcmp(constant->text, "1"));
  Names *outer = f->breaks, breaks = {1, source_alloc(f->p->arena, f->count + 1)};
  flow_expression(f, names, field(n, "iter"));
  flow_deletions(f, names, field(n, "body"));
  flow_expression(f, names, test);
  f->breaks = &breaks;
  Names body = names_copy(f, names);
  flow_expression(f, &body, field(n, "target"));
  flow_block(f, &body, field(n, "body"));
  f->breaks = outer;
  names->ended |= forever;
  flow_block(f, names, field(n, "orelse"));
  names_join(f, names, &breaks);
}

static void flow_try(NameFlow *f, Names *names, Tree *n) {
  Tree *handlers = field(n, "handlers"), *final = field(n, "finalbody");
  Names raised = names_copy(f, names);
  flow_deletions(f, &raised, field(n, "body"));
  flow_block(f, names, field(n, "body"));
  flow_block(f, names, field(n, "orelse"));
  Names escaped = names_copy(f, &raised);
  flow_deletions(f, &escaped, field(n, "orelse"));
  for (Tree *h = handlers; h; h = more(h)) {
    Names handled = names_copy(f, &raised);
    flow_expression(f, &handled, field(h, "type"));
    flow_store(f, &handled, text(h, "name"), 1);
    flow_block(f, &handled, field(h, "body"));
    flow_store(f, &handled, text(h, "name"), 0);
    flow_store(f, &escaped, text(h, "name"), 0);
    flow_deletions(f, &escaped, field(h, "body"));
    names_join(f, names, &handled);
  }
  if (final) {
    flow_block(f, &escaped, final);
    flow_deletions(f, names, final);
    for (size_t i = 0; i < f->count; i++) {
      names->known[i] |= escaped.known[i];
    }
    names->ended |= escaped.ended;
  }
}

static void flow_statement(NameFlow *f, Names *names, Tree *n) {
  if (is(n, "Expr") || is(n, "TypeAlias")) {
    flow_expression(f, names, is(n, "Expr") ? field(n, "value") : field(n, "name"));
  } else if (is(n, "Assign") || is(n, "AnnAssign")) {
    flow_expression(f, names, field(n, "value"));
    flow_expression(f, names, field(n, "annotation"));
    if (field(n, "value")) {
      flow_expression(f, names, field(n, "target"));
      flow_list(f, names, field(n, "targets"));
    }
  } else if (is(n, "AugAssign")) {
    Tree *target = field(n, "target");
    if (is(target, "Name")) {
      flow_read(f, names, target, text(target, "id"));
    } else {
      flow_expression(f, names, target);
    }
    flow_expression(f, names, field(n, "value"));
    flow_expression(f, names, target);
  } else if (is(n, "Delete")) {
    for (Tree *a = field(n, "targets"); a; a = more(a)) {
      if (is(a, "Name")) {
        flow_read(f, names, a, text(a, "id"));
        flow_store(f, names, text(a, "id"), 0);
      } else {
        flow_expression(f, names, a);
      }
    }
  } else if (is(n, "If")) {
    flow_expression(f, names, field(n, "test"));
    Names other = names_copy(f, names);
    flow_block(f, names, field(n, "body"));
    flow_block(f, &other, field(n, "orelse"));
    names_join(f, names, &other);
  } else if (is(n, "For") || is(n, "AsyncFor") || is(n, "While")) {
    flow_loop(f, names, n);
  } else if (is(n, "Break") || is(n, "Continue")) {
    if (is(n, "Break") && f->breaks && !names->ended) {
      names_join(f, f->breaks, names);
    }
    names->ended = 1;
  } else if (is(n, "Return") || is(n, "Raise")) {
    flow_children(f, names, n);
    if (is(n, "Return")) {
      names_join(f, f->exit, names);
    }
    names->ended = 1;
  } else if (is(n, "Try") || is(n, "TryStar")) {
    flow_try(f, names, n);
  } else if (is(n, "With") || is(n, "AsyncWith")) {
    /* A context manager can swallow an exception of the body. */
    Names swallowed = names_copy(f, names);
    for (Tree *item = field(n, "items"); item; item = more(item)) {
      flow_expression(f, names, field(item, "context_expr"));
      flow_expression(f, names, field(item, "optional_vars"));
    }
    flow_deletions(f, &swallowed, field(n, "body"));
    flow_block(f, names, field(n, "body"));
    names_join(f, names, &swallowed);
  } else if (is(n, "Match")) {
    flow_expression(f, names, field(n, "subject"));
    Names after = {1, source_alloc(f->p->arena, f->count + 1)};
    for (Tree *c = field(n, "cases"); c; c = more(c)) {
      Tree *pattern = field(c, "pattern");
      Names chosen = names_copy(f, names);
      flow_pattern(f, &chosen, pattern);
      flow_expression(f, &chosen, field(c, "guard"));
      flow_block(f, &chosen, field(c, "body"));
      names_join(f, &after, &chosen);
      names->ended |=
          is(pattern, "MatchAs") && !field(pattern, "pattern") && !field(c, "guard");
    }
    names_join(f, names, &after);
  } else if (function(n) || is(n, "ClassDef")) {
    flow_list(f, names, field(n, "decorator_list"));
    flow_list(f, names, field(n, "bases"));
    flow_list(f, names, field(n, "keywords"));
    Tree *args = field(n, "args");
    flow_children(f, names, args);
    flow_store(f, names, text(n, "name"), 1);
  } else if (is(n, "Import") || is(n, "ImportFrom")) {
    for (Tree *a = field(n, "names"); a; a = more(a)) {
      const char *raw = field(a, "asname") ? text(a, "asname") : text(a, "name");
      size_t length = strcspn(raw, ".");
      flow_store(f, names, source_text(f->p->arena, raw, length), 1);
      if (!strcmp(raw, "*")) {
        memset(names->known, 1, f->count);
      }
    }
  } else {
    flow_children(f, names, n);
  }
}

static void flow_block(NameFlow *f, Names *names, Tree *body) {
  for (Tree *n = body; n; n = more(n)) {
    flow_statement(f, names, n);
  }
}

/* Whether something in N deletes NAME, also in an inner function. */
static int deletes(Tree *n, const char *name) {
  for (; n; n = n->next) {
    if ((is(n, "Name") && is(field(n, "ctx"), "Del") && !strcmp(text(n, "id"), name)) ||
        deletes(n->child, name)) {
      return 1;
    }
  }
  return 0;
}

/* Marks the reads in BODY that need a check, and the names that inner functions check.
 */
static void name_flow(Python *p, Tree *body) {
  NameFlow f = {.p = p, .scope = p->scope};
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    b->index = f.count++;
  }
  Names names = {0, source_alloc(p->arena, f.count + 1)};
  Names left = {1, source_alloc(p->arena, f.count + 1)};
  f.exit = &left;
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    names.known[b->index] = b->parameter || !strcmp(b->name, "__annotations__");
  }
  flow_block(&f, &names, body);
  names_join(&f, &left, &names);
  for (Binding *b = p->scope->bindings; b; b = b->next) {
    b->unset = (!b->outer || b->parameter) &&
               ((!left.ended && !left.known[b->index]) || deletes(body, b->name));
  }
}

#endif
