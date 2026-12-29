/* A directive may appear anywhere a comment can appear, including inside an
 * included declaration section. Resolve names after all routines are known. */
typedef struct Registration Registration;

struct Registration {
  PsToken token;
  Text name, spelling, handler;
  Binding *target;
  Registration *next;
};

static void skip_spaces(Text *s) {
  while (**s && strchr(" \n\r\t", **s)) {
    (*s)++;
  }
}

static Text directive_name(PsToken *t, Text *s, int fold) {
  skip_spaces(s);
  Text start = *s;
  while (**s) {
    char c = **s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
        (*s != start && c >= '0' && c <= '9')) {
      (*s)++;
    } else {
      break;
    }
  }
  if (*s == start) {
    source_error(t->source, t->start, "Pascal Script: expected callback identifier");
  }
  char *n = source_text(t->source->arena, start, *s - start);
  if (fold) {
    for (char *c = n; *c; c++) {
      if (*c >= 'A' && *c <= 'Z') {
        *c += 32;
      }
    }
  }
  skip_spaces(s);
  return n;
}

static Registration *registrations(Parser *p, size_t count) {
  Registration *head = NULL, **tail = &head;
  PsToken *out = p->tok;
  for (size_t i = 0; i < count; i++) {
    PsToken *t = p->tok + i;
    if (t->kind != PS_EVENT && t->kind != PS_COMMAND) {
      *out++ = *t;
      continue;
    }
    Registration *r = source_alloc(p->src->arena, sizeof *r);
    r->token = *t;
    *tail = r;
    tail = &r->next;
    Text s = t->text;
    Text n = directive_name(t, &s, 0);
    if (*s != ':') {
      source_error(t->source, t->start,
                   "Pascal Script: expected ':' in callback directive");
    }
    s++;
    r->handler = directive_name(t, &s, 1);
    if (*s) {
      source_error(t->source, t->start,
                   "Pascal Script: unexpected callback directive text");
    }
    Text key = n;
    Text lower = directive_name(t, &key, 1);
    if (t->kind == PS_EVENT) {
      if (strncmp(lower, "evt", 3) || !lower[3]) {
        source_error(t->source, t->start,
                     "Pascal Script: event name must begin with evt");
      }
      r->name = fmt(p, "on%s", lower + 3);
      r->spelling = fmt(p, "On%s", n + 3);
    } else {
      r->name = fmt(p, "oncommand_%s", lower);
      r->spelling = fmt(p, "OnCommand_%s", lower);
    }
  }
  *out = p->tok[count];
  return head;
}

static void dispatch_to(Parser *p, Binding *event, Binding *target) {
  Binding *a = event->params, *b = target->params;
  Text args = "";
  while (a && b && same_type(a->type, b->type) && a->reference == b->reference) {
    Text arg =
        a->reference ? a->id : fmt(p, "{v:%s}", aggregate_copy(p, variable(p, a)));
    args = fmt(p, "%s%s%s", args, a == event->params ? "" : ",", arg);
    a = a->next;
    b = b->next;
  }
  if (a || b || target->type != &nothing) {
    fail(p, fmt(p, "event signature mismatch for %s", event->spelling));
  }
  emit(p, fmt(p, "%s(%s);", target->id, args));
}

static void dispatchers(Parser *p, Registration *head) {
  PsToken *saved = p->tok;
  for (Registration *r = head; r; r = r->next) {
    p->tok = &r->token;
    r->target = find(p, r->handler);
    if (!r->target || !r->target->routine || r->target->type != &nothing) {
      fail(p, fmt(p, "expected callback procedure %s", r->handler));
    }
    if (r->token.kind == PS_COMMAND) {
      Binding *a = r->target->params;
      if (!a || a->type != &integer) {
        fail(p, "command requires an integer player parameter");
      }
      for (; a; a = a->next) {
        if (a->reference ||
            (!numeric(a->type) && a->type != &boolean && a->type != &string)) {
          fail(p, "invalid command parameter");
        }
      }
    }
  }
  for (Registration *r = head; r; r = r->next) {
    if (!r->target) {
      continue;
    }
    p->tok = &r->token;
    Binding *original = find(p, r->name);
    if (original && (!original->routine || r->token.kind == PS_COMMAND)) {
      fail(p, "duplicate callback declaration");
    }
    Binding *event = source_alloc(p->src->arena, sizeof *event);
    event->name = r->name;
    event->spelling = r->spelling;
    event->id = fmt(p, "$dispatch%u", ++p->serial);
    event->routine = 1;
    event->type = &nothing;
    event->params = original ? original->params : r->target->params;
    event->outer = p->names;
    p->names = event;
    emit(p, fmt(p, "function %s(", event->id));
    for (Binding *a = event->params; a; a = a->next) {
      emit(p, fmt(p, "%s%s:{v:%s}", a == event->params ? "" : ",", a->id,
                  a->type->normalized));
    }
    emit(p, "):void{");
    /* Preserve calls made by name inside script bodies. Only the exported
     * entry point fans out to all handlers in registration order. */
    if (original) {
      original->routine = 0;
      dispatch_to(p, event, original);
    }
    for (Registration *q = r; q; q = q->next) {
      if (!eq(q->name, r->name)) {
        continue;
      }
      p->tok = &q->token;
      if (q->target == original || (q != r && q->token.kind == PS_COMMAND)) {
        fail(p, "duplicate callback registration");
      }
      for (Registration *prior = r; prior != q; prior = prior->next) {
        if (eq(prior->name, q->name) && eq(prior->handler, q->handler)) {
          fail(p, "duplicate callback registration");
        }
      }
      dispatch_to(p, event, q->target);
      q->target = NULL;
    }
    emit(p, "}\n");
  }
  p->tok = saved;
}
