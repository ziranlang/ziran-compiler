/* Inspect only leading documentation trivia identified by the lexer. Types
 * need not resolve to establish whether a parameter was explicitly typed. */
static const char *doc_space(const char *at, const char *end) {
  /* Asterisks decorate continuation lines, but on the same line they
   * can be a wildcard type or malformed text after a tag. */
  int continuation = 0;
  while (at < end && (isspace((unsigned char)*at) || (continuation && *at == '*'))) {
    continuation |= *at == '\r' || *at == '\n';
    at++;
  }
  return at;
}

static const char *doc_name(const char *at, const char *end) {
  while (at < end && (isalnum((unsigned char)*at) || *at == '_' || *at == '$')) {
    at++;
  }
  return at;
}

static const char *doc_close(const char *at, const char *end) {
  int depth = 1;
  char quote = 0;
  for (; at < end; at++) {
    if (quote) {
      if (*at == '\\' && at + 1 < end) {
        at++;
      } else if (*at == quote) {
        quote = 0;
      }
    } else if (*at == '\'' || *at == '"' || *at == '`') {
      quote = *at;
    } else if (*at == '{') {
      depth++;
    } else if (*at == '}' && !--depth) {
      break;
    }
  }
  return at;
}

static void jsdoc_declaration(Node *fn, size_t offset, int method) {
  if (!fn) {
    return;
  }
  Source *s = fn->source;
  /* A named function expression is scoped by a synthetic call. */
  if (fn->kind == N_CALL && fn->a && fn->a->kind == N_FUNCTION && fn->a->a &&
      fn->a->a->kind == N_BLOCK) {
    Node *vars = fn->a->a->items;
    if (vars && vars->kind == N_VARIABLES && vars->items && vars->items->text &&
        !strcmp(vars->items->text, "[[FunctionName]]")) {
      fn = vars->items->b;
    }
  }
  if (!fn || fn->kind != N_FUNCTION || (fn->flags & F_CLASS)) {
    return;
  }
  int receiver = method || (fn->flags & F_ARROW);
  int contextual = 0;
  const char *at = s->text + offset, *end = offset ? strstr(at, "*/") : NULL;
  while (end && at < end) {
    const char *tag = memchr(at, '@', end - at);
    if (!tag) {
      break;
    }
    at = tag + 1;
    if (tag != s->text + offset && !isspace((unsigned char)tag[-1]) && tag[-1] != '*') {
      continue;
    }
    const char *after = doc_name(at, end);
    const char *name = source_text(s->arena, at, after - at);
    at = doc_space(after, end);
    if (!strcmp(name, "callback")) {
      break;
    }
    int param =
        !strcmp(name, "param") || !strcmp(name, "arg") || !strcmp(name, "argument");
    /* The type may follow the parameter name instead. */
    const char *key = NULL;
    if (param && at < end && *at != '{') {
      key = at;
      at = doc_space(doc_name(at, end), end);
    }
    if (at == end || *at != '{') {
      continue;
    }
    const char *begin = at + 1, *close = doc_close(begin, end);
    if (close == end) {
      break;
    }
    at = doc_space(close + 1, end);
    if (doc_space(begin, close) == close) {
      continue;
    }
    if (!strcmp(name, "type") || !strcmp(name, "satisfies")) {
      contextual = 1;
    } else if (!strcmp(name, "this")) {
      receiver = 1;
    } else if (param) {
      if (!key) {
        key = at + (at < end && *at == '[');
      }
      const char *last = doc_name(key, end);
      if (key == last || (last < end && *last == '.')) {
        continue;
      }
      for (Node *p = fn->items; p; p = p->next) {
        if (p->a->kind == N_NAME && strlen(p->a->text) == (size_t)(last - key) &&
            !memcmp(key, p->a->text, last - key)) {
          p->flags |= F_JS_DOCUMENTED;
          break;
        }
      }
    }
  }
  if (!receiver && !contextual && s->arena->no_implicit_this) {
    fn->flags |= F_JS_IMPLICIT_THIS;
  }
  if (!contextual && s->arena->no_implicit_any) {
    for (Node *p = fn->items; p; p = p->next) {
      if (!p->annotation && !p->b && !(p->flags & F_JS_DOCUMENTED) &&
          p->a->kind == N_NAME && strcmp(p->a->text, "this")) {
        source_diagnostic(
            s, p->start,
            p->flags & F_REST
                ? "TS7019: Rest parameter '%s' implicitly has an 'any[]' type."
                : "TS7006: Parameter '%s' implicitly has an 'any' type.",
            p->a->text);
      }
    }
  }
}
