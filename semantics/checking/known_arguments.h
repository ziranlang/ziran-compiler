#ifndef ZIRAN_KNOWN_ARGUMENTS_H
#define ZIRAN_KNOWN_ARGUMENTS_H

/* An overload and the type arguments of a call are chosen before its arguments are
 * checked. A variable in them must already have the type that a condition or a write
 * has left it: after `if (typeof v === "string")`, f(v) is a call with a string. */

/* Whether N is a variable or a member of one that the flow knows more about than its
 * declaration, or knew when N was checked in an earlier turn of a loop. */
static int known_reference(Check *c, Node *n) {
  int known = 0;
  for (;; n = n->a) {
    known |= n->type || check_known(c, n);
    if (n->kind == N_INDEX && n->b->kind != N_NUMBER && n->b->kind != N_STRING &&
        n->b->kind != N_NAME) {
      return 0;
    }
    if (n->kind != N_GET && n->kind != N_INDEX && n->kind != N_NON_NULL) {
      return known && n->kind == N_NAME;
    }
  }
}

static int written_operator(const Node *n) {
  size_t length = strlen(n->text);
  return n->text[length - 1] == '=' && strcmp(n->text, "==") && strcmp(n->text, "!=") &&
         strcmp(n->text, "===") && strcmp(n->text, "!==") && strcmp(n->text, "<=") &&
         strcmp(n->text, ">=");
}

/* Whether N only reads variables and calculates, so that it can be checked twice. */
static int only_reads(const Node *n) {
  switch (n->kind) {
  case N_NAME:
  case N_NUMBER:
  case N_STRING:
  case N_BOOL:
  case N_NULL:
  case N_UNDEFINED:
    return 1;
  case N_GET:
  case N_NON_NULL:
    return only_reads(n->a);
  case N_UNARY:
    return (!strcmp(n->text, "!") || !strcmp(n->text, "typeof") ||
            !strcmp(n->text, "-")) &&
           only_reads(n->a);
  case N_BINARY:
    return !written_operator(n) && only_reads(n->a) && only_reads(n->b);
  case N_INDEX:
    return only_reads(n->a) && only_reads(n->b);
  case N_CONDITIONAL:
    return only_reads(n->a) && only_reads(n->b) && only_reads(n->c);
  default:
    return 0;
  }
}

/* Gives the variables in N their known types. Returns 0 at a write, after which other
 * types can hold. */
static int settle_references(Check *c, Node *n) {
  if (!n) {
    return 1;
  }
  switch (n->kind) {
  case N_NAME:
  case N_GET:
  case N_INDEX:
  case N_NON_NULL:
    if (known_reference(c, n)) {
      check_expression(c, n, NULL);
      return 1;
    }
    return n->kind == N_NAME || (settle_references(c, n->a) &&
                                 (n->kind != N_INDEX || settle_references(c, n->b)));
  case N_CONDITIONAL:
  case N_BINARY:
    if (only_reads(n)) {
      check_expression(c, n, NULL);
      return 1;
    }
    /* What a condition says about the variables of its branches is not known here. */
    return n->kind == N_CONDITIONAL || !strcmp(n->text, "&&") ||
           !strcmp(n->text, "||") || !strcmp(n->text, "??") ||
           (!written_operator(n) && settle_references(c, n->a) &&
            settle_references(c, n->b));
  case N_CALL:
  case N_ARRAY:
  case N_OBJECT:
    if (n->kind == N_CALL && !settle_references(c, n->a)) {
      return 0;
    }
    for (Node *item = n->items; item; item = item->next) {
      if (!settle_references(c, item)) {
        return 0;
      }
    }
    return 1;
  case N_PROPERTY:
  case N_CAST:
  case N_AWAIT:
    return settle_references(c, n->a);
  case N_POSTFIX:
    return 0;
  case N_UNARY:
    return strcmp(n->text, "++") && strcmp(n->text, "--") && settle_references(c, n->a);
  default:
    return 1;
  }
}

static void settle_arguments(Check *c, Node *arguments) {
  Arena *arena = &c->frontend->arena;
  size_t before = arena->diagnostic_count;
  for (Node *arg = arguments; arg; arg = arg->next) {
    if (!settle_references(c, arg->flags & F_SPREAD ? arg->a : arg)) {
      break;
    }
  }
  /* The walk over the arguments reports the same errors in their order. */
  source_discard_diagnostics(arena, before);
}

#endif
