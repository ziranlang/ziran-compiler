static void routine(Parser *p) {
  int function = take(p, "function");
  if (!function) {
    need(p, "procedure");
  }
  Binding *r = declare(p, name(p));
  p->scope = p->routine = r;
  r->routine = 1;
  emit(p, fmt(p, "function %s(", r->id));
  Binding **tail = &r->params;
  if (take(p, "(") && !take(p, ")")) {
    do {
      int readonly = take(p, "const"),
          ref = !readonly && (take(p, "var") || take(p, "out"));
      Binding *args = group(p);
      for (Binding *a = args; a; a = a->next) {
        if (a->type->element && !readonly && !ref) {
          fail(p, "array parameter requires const or var");
        }
        a->readonly = readonly;
        a->reference = ref;
        emit(p,
             fmt(p, "%s%s:{v:%s}", r->params ? "," : "", a->id, a->type->normalized));
        *tail = a;
        tail = &a->next;
      }
    } while (take(p, ";"));
    need(p, ")");
  }
  if (function) {
    need(p, ":");
    r->type = type(p);
  } else {
    r->type = &nothing;
  }
  need(p, ";");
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
  p->names = r;
  p->scope = p->routine = p->result = NULL;
}
