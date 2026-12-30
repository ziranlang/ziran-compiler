/* The text that a program gives to eval or Function, where the compiler can tell it.
 * No code of the program runs for this. */
#ifndef ZIRAN_SOURCE_TEXT_H
#define ZIRAN_SOURCE_TEXT_H

typedef struct SourceCall {
  Node *call;
  struct SourceCall *next;
} SourceCall;

static void keep_call(SourceCall **calls, Node *call) {
  if (*calls && (*calls)->call == call) {
    return;
  }
  SourceCall *entry = source_alloc(call->source->arena, sizeof *entry);
  entry->call = call;
  entry->next = *calls;
  *calls = entry;
}

/* The function of the program that CALL names, or NULL. */
static Node *called_function(Node *call) {
  Symbol *s = call->a->kind == N_NAME ? frontend_resolve(call->a->symbol) : NULL;
  Node *fn = s ? s->declaration : NULL;
  if (fn && fn->kind == N_BIND) {
    fn = fn->b;
  }
  return fn && fn->kind == N_FUNCTION ? fn : NULL;
}

static int known_text(Node *call) {
  for (Node *arg = call->items; arg; arg = arg->next) {
    if (arg->kind == N_STRING) {
      return called_function(call) != NULL;
    }
  }
  return 0;
}

/* What a name first holds: the initializer of a variable, or the argument that KNOWN
 * gives to a parameter. */
static Node *first_value(Node *name, Node *known) {
  Symbol *s = frontend_resolve(name->symbol);
  Node *decl = s ? s->declaration : NULL;
  if (!decl) {
    return NULL;
  }
  if (decl->kind == N_BIND) {
    return decl->a && decl->a->kind == N_NAME ? decl->b : NULL;
  }
  Node *fn = decl->kind == N_PARAM && known ? called_function(known) : NULL;
  if (!fn) {
    return NULL;
  }
  Node *arg = known->items;
  for (Node *param = fn->items; param && arg; param = param->next, arg = arg->next) {
    if ((param->flags | arg->flags) & F_SPREAD) {
      return NULL;
    }
    if (param == decl) {
      return arg;
    }
  }
  return NULL;
}

/* Joins string literals. With DEPTH, names stand for their first values, which makes
 * the text a guess. */
static int script_text(Node *n, char *out, size_t *offset, Node *known, int depth) {
  if (n->kind == N_BINARY && !strcmp(n->text, "+")) {
    return script_text(n->a, out, offset, known, depth) &&
           script_text(n->b, out, offset, known, depth);
  }
  if (n->kind == N_NAME && depth) {
    Node *value = first_value(n, known);
    return value && script_text(value, out, offset, known, depth - 1);
  }
  if (n->kind != N_STRING || n->text_length >= SIZE_MAX - *offset) {
    return 0;
  }
  if (out) {
    memcpy(out + *offset, n->text, n->text_length);
  }
  *offset += n->text_length;
  return 1;
}

static Node *joined_script(Node *arg, Node *known, int depth) {
  size_t length = 0;
  if (!arg || !script_text(arg, NULL, &length, known, depth)) {
    return NULL;
  }
  Node *literal = source_node(arg->source, N_STRING, arg->start);
  char *text = source_alloc(arg->source->arena, length + 1);
  script_text(arg, text, &literal->text_length, known, depth);
  literal->text = text;
  return literal;
}

/* The exact text of ARG, or NULL. */
static Node *constant_script(Node *arg) {
  return joined_script(arg, NULL, 0);
}

/* A text that ARG can have when KNOWN calls the function around it. Only for calls that
 * compare their text with the compiled ones when the program runs. */
static Node *guess_script(Node *arg, Node *known) {
  return joined_script(arg, known, 8);
}

/* Whether KNOWN gives CALL a text that is not in COMPILED yet, which then holds it. */
static int new_script(SourceCall **compiled, Node *call, Node *known) {
  Node *script = source_node(call->source, N_CALL, call->start), *tail = NULL;
  for (Node *arg = call->items; arg; arg = arg->next) {
    Node *text = guess_script(arg, known);
    if (!text) {
      return 0;
    }
    parse_append(&script->items, &tail, text);
  }
  for (SourceCall *old = *compiled; old; old = old->next) {
    Node *a = old->call->items, *b = script->items;
    while (a && b && a->text_length == b->text_length &&
           !memcmp(a->text, b->text, a->text_length)) {
      a = a->next;
      b = b->next;
    }
    if (!a && !b) {
      return 0;
    }
  }
  keep_call(compiled, script);
  return 1;
}

#endif
