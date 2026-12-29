static void routine(Parser *p) {
  int function = take(p, "function");
  if (!function) {
    need(p, "procedure");
  }
  PsToken *token = p->tok;
  Text n = name(p);
  Binding *r = find(p, n);
  int completing = r && r->forward;
  if (!completing) {
    r = declare(p, n);
  }
  r->spelling = source_text(p->src->arena, token->source->text + token->start,
                            token->end - token->start);
  Binding *previous = r->params;
  Kind *result = r->type;
  p->scope = p->names;
  p->routine = r;
  int shorthand = completing && at(p, ";");
  r->params = NULL;
  r->routine = 1;

  Binding **tail = &r->params;
  if (take(p, "(") && !take(p, ")")) {
    do {
      int readonly = take(p, "const"),
          ref = !readonly && (take(p, "var") || take(p, "out"));
      Binding *args = group(p);
      for (Binding *a = args; a; a = a->next) {
        a->readonly = readonly;
        a->reference = ref;

        *tail = a;
        tail = &a->next;
      }
    } while (take(p, ";"));
    need(p, ")");
  }
  if (shorthand) {
    if (function != (result != &nothing)) {
      fail(p, "forward signature mismatch");
    }
    r->params = previous;
    for (Binding *a = previous; a; a = a->next) {
      a->outer = p->names;
      p->names = a;
    }
  } else if (function) {
    need(p, ":");
    r->type = type(p);
  } else {
    r->type = &nothing;
  }
  need(p, ";");
  if (completing) {
    Binding *a = r->params, *b = previous;
    while (a && b && same_type(a->type, b->type) && a->reference == b->reference &&
           a->readonly == b->readonly) {
      a = a->next;
      b = b->next;
    }
    if (a || b || !same_type(result, r->type)) {
      fail(p, "forward signature mismatch");
    }
    r->forward = 0;
  } else if (take(p, "forward")) {
    need(p, ";");
    r->forward = 1;
    p->names = p->scope;
    p->scope = p->routine = NULL;
    return;
  }
  emit(p, fmt(p, "function %s(", r->id));
  for (Binding *a = r->params; a; a = a->next) {
    emit(p,
         fmt(p, "%s%s:{v:%s}", a == r->params ? "" : ",", a->id, a->type->normalized));
  }
  emit(p, fmt(p, "):%s{\n", r->type->normalized));
  if (function) {
    p->result = declare(p, "result");
    p->result->type = r->type;
    storage(p, p->result, r->type->initial);
  }
  declarations(p);
  need(p, "begin");
  sequence(p, "end");
  need(p, ";");
  if (function) {
    emit(p, fmt(p, "return %s.v;", p->result->id));
  }
  emit(p, "}\n");
  p->names = p->scope;
  p->scope = p->routine = p->result = NULL;
}
