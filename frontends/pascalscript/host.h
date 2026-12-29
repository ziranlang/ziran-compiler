/* Resolve only referenced imports. A shared descriptor may describe hundreds
 * of capabilities whose providers the current program never needs. */
static Kind *named_type(Parser *p, Text n);

static int host_conversion(Kind *t) {
  return t->element || eq(t->name, "record") || t == &ps_set;
}

static int host_wrapper(Binding *b) {
  if (host_conversion(b->type)) {
    return 1;
  }
  for (Binding *a = b->params; a; a = a->next) {
    if (host_conversion(a->type)) {
      return 1;
    }
  }
  return 0;
}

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
    b->declaration = fmt(p, "import {%s as %s} from '%s';\n", d->symbol,
                         host_wrapper(b) ? fmt(p, "%s_raw", b->id) : b->id, d->module);
    return b;
  }
  p->tok = saved;
  return NULL;
}

#define PS_HOST_TYPES 1
static Kind host_constants = {
    .name = "array of const", .normalized = "{tag:string,v:any}[]", .initial = "[]"};

static void host_types(Parser *p) {
  PsToken *saved = p->tok;
  for (PsBinding *d = p->bindings; d; d = d->next) {
    if (!d->definition) {
      continue;
    }
    size_t count;
    p->tok = ps_lex(d->definition, &count);
    Binding *b = declare(p, d->name);
    b->alias = 1;
    if (count >= 3 && at(p, "array") && eq(p->tok[1].text, "of") &&
        eq(p->tok[2].text, "const")) {
      p->tok += 3;
      b->type = &host_constants;
    } else {
      b->type = type(p);
    }
    take(p, ";");
    if (p->tok->kind != TOK_END) {
      fail(p, "unexpected text after binding type");
    }
  }
  p->tok = saved;
}

/* In an array parameter position brackets construct values, not a byte set. */
static Value host_argument(Parser *p, Kind *t) {
  if ((!t->element && t != &host_constants) || !take(p, "[")) {
    Value v = expression(p, 1);
    if (t->element && t->count < 0 && v.type->element == t->element &&
        v.type->count > 0) {
      return value(t, v.code);
    }
    return v;
  }
  enter(p);
  Text items = "";
  int n = 0;
  if (!take(p, "]")) {
    do {
      Value item = t->element ? host_argument(p, t->element) : expression(p, 1);
      if (t->element) {
        check(p, t->element, item.type);
        item.code = fmt(p, "{v:%s}", item.code);
      } else if (!numeric(item.type) && item.type != &boolean && item.type != &string) {
        fail(p, "array of const requires scalar elements");
      }
      if (t == &host_constants) {
        Text tag = item.type == &integer   ? "i"
                   : item.type == &real    ? "f"
                   : item.type == &boolean ? "b"
                                           : "s";
        item.code = fmt(p, "{tag:'%s',v:%s}", tag, item.code);
      }
      items = fmt(p, "%s%s%s", items, n ? "," : "", item.code);
      n++;
    } while (take(p, ","));
    need(p, "]");
  }
  p->depth--;
  if (t->count > 0 && n != t->count) {
    fail(p, "wrong array length");
  }
  return value(t, fmt(p, "[%s]", items));
}

/* Only emit conversions for layouts actually crossing the provider boundary.
 * Pascal cells stay internal. A provider sees ordinary arrays and records. */
typedef struct HostLayout {
  Kind *kind;
  Text raw;
  struct HostLayout *next;
} HostLayout;

static Text host_convert(Parser *p, Kind *t, Text x, int to_raw) {
  if (t == &ps_set) {
    return fmt(p, "$hostSet(%s)", x);
  }
  if (!host_conversion(t)) {
    return x;
  }
  return fmt(p, "$%s%u(%s)", to_raw ? "unbox" : "box", ((Aggregate *)t)->id, x);
}

static Text host_layout(Parser *p, HostLayout **layouts, Kind *t) {
  if (!host_conversion(t)) {
    return t->normalized;
  }
  for (HostLayout *l = *layouts; l; l = l->next) {
    if (l->kind == t) {
      return l->raw;
    }
  }
  HostLayout *l = source_alloc(p->src->arena, sizeof *l);
  l->kind = t;
  l->next = *layouts;
  *layouts = l;
  if (t == &ps_set) {
    l->raw = t->normalized;
    emit(
        p,
        "function $hostSet(x:boolean[]):boolean[]{if(x.length!==256)throw 'invalid set "
        "length';const r:boolean[]=[];for(let i=0;i<256;i++)r.push(x[i]);return r;}\n");
    return l->raw;
  }
  Aggregate *a = (Aggregate *)t;
  if (t->element) {
    l->raw = fmt(p, "%s[]", host_layout(p, layouts, t->element));
  } else {
    Text fields = "";
    for (Binding *f = a->fields; f; f = f->next) {
      fields = fmt(p, "%s%s%s:%s", fields, f == a->fields ? "" : ",", f->name,
                   host_layout(p, layouts, f->type));
    }
    l->raw = fmt(p, "{%s}", fields);
  }
  for (int raw = 0; raw <= 1; raw++) {
    Text out = raw ? l->raw : t->normalized;
    emit(p, fmt(p, "function $%s%u(x:%s):%s{", raw ? "unbox" : "box", a->id,
                raw ? t->normalized : l->raw, out));
    if (t->element) {
      if (t->count > 0) {
        emit(p,
             fmt(p, "if(x.length!==%d)throw 'invalid fixed array length';", t->count));
      }
      Text item = host_convert(p, t->element, raw ? "x[i].v" : "x[i]", raw);
      emit(p, fmt(p, "const r:%s=[];for(let i=0;i<x.length;i++){r.push(%s);}return r;",
                  out, raw ? item : fmt(p, "{v:%s}", item)));
    } else {
      emit(p, "return {");
      for (Binding *f = a->fields; f; f = f->next) {
        Text x = raw ? fmt(p, "x.%s.v", f->id) : fmt(p, "x.%s", f->name);
        Text item = host_convert(p, f->type, x, raw);
        emit(p, fmt(p, "%s%s:%s", f == a->fields ? "" : ",", raw ? f->name : f->id,
                    raw ? item : fmt(p, "{v:%s}", item)));
      }
      emit(p, "};");
    }
    emit(p, "}\n");
  }
  return l->raw;
}

/* The wrapper's input is raw for an event and boxed for an import. Keep
 * identical var arguments aliased while converting across the boundary. */
static void host_adapter(Parser *p, HostLayout **layouts, Binding *b, Text event) {
  int importing = !event;
  Text result = host_layout(p, layouts, b->type);
  Text signature = "", args = "", before = "", after = "";
  unsigned i = 0;
  for (Binding *a = b->params; a; a = a->next, i++) {
    Kind *t = a->type;
    Text raw = host_layout(p, layouts, t);
    Text input = importing ? t->normalized : raw;
    Text comma = i ? "," : "";
    Text id = fmt(p, "a%u", i);
    signature = fmt(p, "%s%s%s:%s", signature, comma, id,
                    a->reference ? fmt(p, "{v:%s}", input) : input);
    Text arg = id;
    if (!a->reference) {
      arg = host_convert(p, t, id, importing);
      if (!importing) {
        arg = fmt(p, "{v:%s}", arg);
      }
    } else if (host_conversion(t)) {
      arg = fmt(p, "b%u", i);
      Text init = fmt(p, "{v:%s}", host_convert(p, t, fmt(p, "%s.v", id), importing));
      unsigned j = 0;
      for (Binding *prev = b->params; prev != a; prev = prev->next, j++) {
        if (prev->reference && prev->type == t) {
          init = fmt(p, "%s===a%u?b%u:%s", id, j, j, init);
        }
      }
      before = fmt(p, "%sconst %s:{v:%s}=%s;", before, arg,
                   importing ? raw : t->normalized, init);
      after = fmt(p, "%s%s.v=%s;", after, id,
                  host_convert(p, t, fmt(p, "%s.v", arg), !importing));
    }
    args = fmt(p, "%s%s%s", args, comma, arg);
  }
  Text target = importing ? fmt(p, "%s_raw", b->id) : b->id;
  emit(p, fmt(p, "%sfunction %s(%s):%s{%s%s%s(%s);%s", importing ? "" : "export ",
              importing ? b->id : event, signature,
              importing ? b->type->normalized : result, before,
              b->type == &nothing ? "" : "const result=", target, args, after));
  if (b->type != &nothing) {
    emit(p, fmt(p, "return %s;", host_convert(p, b->type, "result", !importing)));
  }
  emit(p, "}\n");
}

static void host_events(Parser *p, int standalone) {
  HostLayout *layouts = NULL;
  for (Binding *b = p->imports; b; b = b->outer) {
    emit(p, b->declaration);
    if (host_wrapper(b)) {
      host_adapter(p, &layouts, b, NULL);
    }
  }
  int exported = 0;
  for (Binding *b = p->names; b; b = b->outer) {
    if (!b->routine) {
      continue;
    }
    PsBinding *d = p->bindings;
    while (d && (d->module || d->definition || !eq(b->name, d->name))) {
      d = d->next;
    }
    if (!d && (standalone || strncmp(b->name, "on", 2))) {
      continue;
    }
    if (d) {
      if (b->type != (d->result ? named_type(p, d->result) : &nothing)) {
        fail(p, fmt(p, "event signature mismatch for %s", b->name));
      }
      PsParam *param = d->params;
      for (Binding *a = b->params; a; a = a->next) {
        if (!param || a->reference != param->reference ||
            a->type != named_type(p, param->type)) {
          fail(p, fmt(p, "event signature mismatch for %s", b->name));
        }
        param = param->next;
      }
      if (param) {
        fail(p, fmt(p, "event signature mismatch for %s", b->name));
      }
    }
    host_adapter(p, &layouts, b, d ? d->symbol : b->spelling);
    exported++;
  }
  if (!standalone && !exported) {
    fail(p, "expected a begin/end body or an event handler");
  }
}
