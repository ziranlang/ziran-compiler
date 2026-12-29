/* ZX numbers share a representation, but Go selects division statically. */
typedef struct NumericBinding NumericBinding;

struct NumericBinding {
  Text id;
  int floating;
  NumericBinding *outer;
};

static void numeric_bind(Parser *p, Text id, int floating) {
  NumericBinding *b = source_alloc(p->src->arena, sizeof *b);
  *b = (NumericBinding){id, floating, p->numbers};
  p->numbers = b;
}

static int numeric_lookup(Parser *p, Text id) {
  for (NumericBinding *b = p->numbers; b; b = b->outer) {
    if (same(id, b->id)) {
      return b->floating;
    }
  }
  return 0;
}

static int floating_operand(Parser *p, GoToken *first, int nested) {
  Text s = first->text;
  if (word(s, "( - +")) {
    return nested;
  }
  if (same(s, "float64")) {
    return 1;
  }
  if (isdigit((unsigned char)*s) || *s == '.') {
    return strpbrk(s, *s == '0' && strchr("xX", s[1]) ? ".pP" : ".eE") != NULL;
  }
  GoImport *lib = imported(p, s);
  if (lib) {
    return same(lib->path, "math");
  }
  return numeric_lookup(p, format(p, "$go_%s", s));
}

/* Package functions are visible before their declaration, including in
 * earlier files. Record result kinds before choosing division operators. */
static void collect_results(Parser *p, GoToken *token) {
  int braces = 0;
  for (GoToken *t = token; t->next; t = t->next) {
    if (same(t->text, "{")) {
      braces++;
    }
    if (same(t->text, "}")) {
      braces--;
    }
    if (braces || !same(t->text, "func") || !letter(*t->next->text)) {
      continue;
    }
    GoToken *fn = t->next, *arg = fn->next;
    if (!same(arg->text, "(")) {
      continue;
    }
    int depth = 1;
    while (depth && arg->next) {
      arg = arg->next;
      if (same(arg->text, "(")) {
        depth++;
      }
      if (same(arg->text, ")")) {
        depth--;
      }
    }
    if (arg->next && same(arg->next->text, "float64")) {
      numeric_bind(p, format(p, "$go_%s", fn->text), 1);
    }
  }
}
