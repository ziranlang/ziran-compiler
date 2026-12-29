/* Resolve only referenced imports. A shared descriptor may describe hundreds
 * of capabilities whose providers the current program never needs. */
static Kind *named_type(Parser *p, Text n);

static Binding *host_import(Parser *p, Text n) {
  PsToken *saved = p->tok;
  while (take(p, ".")) {
    n = fmt(p, "%s.%s", n, name(p));
  }
  for (PsBinding *d = p->bindings; d; d = d->next) {
    if (!d->module || !eq(n, d->name)) {
      continue;
    }
    for (Binding *b = p->imports; b; b = b->outer) {
      if (eq(b->name, n)) {
        return b;
      }
    }
    Binding *b = source_alloc(p->src->arena, sizeof *b);
    b->outer = p->imports;
    p->imports = b;
    b->name = n;
    b->id = fmt(p, "$host%u", ++p->serial);
    b->routine = b->host = 1;
    b->type = d->result ? named_type(p, d->result) : &nothing;
    Binding **tail = &b->params;
    for (PsParam *a = d->params; a; a = a->next) {
      Binding *arg = source_alloc(p->src->arena, sizeof *arg);
      arg->type = named_type(p, a->type);
      arg->reference = a->reference;
      *tail = arg;
      tail = &arg->next;
    }
    b->declaration =
        fmt(p, "import {%s as %s} from '%s';\n", d->symbol, b->id, d->module);
    return b;
  }
  p->tok = saved;
  return NULL;
}

/* Export adapters receive scalar values directly and preserve the caller's
 * cells for var arguments. Missing optional handlers have no export. */
static void host_events(Parser *p, int standalone) {
  for (Binding *b = p->imports; b; b = b->outer) {
    emit(p, b->declaration);
  }
  int exported = 0;
  for (Binding *b = p->names; b; b = b->outer) {
    if (!b->routine) {
      continue;
    }
    PsBinding *d = p->bindings;
    while (d && (d->module || !eq(b->name, d->name))) {
      d = d->next;
    }
    if (!d && (standalone || strncmp(b->name, "on", 2))) {
      continue;
    }
    if (d && b->type != (d->result ? named_type(p, d->result) : &nothing)) {
      fail(p, fmt(p, "event signature mismatch for %s", b->name));
    }
    PsParam *param = d ? d->params : NULL;
    Text args = "";
    emit(p, fmt(p, "export function %s(", d ? d->symbol : b->spelling));
    for (Binding *a = b->params; a; a = a->next) {
      if (d) {
        if (!param || a->reference != param->reference ||
            a->type != named_type(p, param->type)) {
          fail(p, fmt(p, "event signature mismatch for %s", b->name));
        }
        param = param->next;
      }
      Text comma = a == b->params ? "" : ",";
      emit(p, fmt(p, "%s%s:%s", comma, a->id,
                  a->reference ? fmt(p, "{v:%s}", a->type->normalized)
                               : a->type->normalized));
      args =
          fmt(p, "%s%s%s", args, comma, a->reference ? a->id : fmt(p, "{v:%s}", a->id));
    }
    if (param) {
      fail(p, fmt(p, "event signature mismatch for %s", b->name));
    }
    emit(p, fmt(p, "):%s{%s%s(%s);}\n", b->type->normalized,
                b->type == &nothing ? "" : "return ", b->id, args));
    exported++;
  }
  if (!standalone && !exported) {
    fail(p, "expected a begin/end body or an event handler");
  }
}
