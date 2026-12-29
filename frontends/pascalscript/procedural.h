/* Routine definitions, procedure values and forward signatures share the
 * same parameter passing convention. Intern equivalent procedural types. */
static Binding *group(Parser *p);

static Binding *parameters(Parser *p) {
  Binding *first = NULL, **tail = &first;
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
  return first;
}

static int matching_params(Binding *a, Binding *b) {
  while (a && b && same_type(a->type, b->type) && a->reference == b->reference &&
         a->readonly == b->readonly) {
    a = a->next;
    b = b->next;
  }
  return !a && !b;
}

typedef struct Callback {
  Kind kind;
  Binding *params;
  Kind *result;
  struct Callback *next;
} Callback;

static Kind *callback_kind(Parser *p, Binding *params, Kind *result) {
  for (Callback *c = p->callbacks; c; c = c->next) {
    if (same_type(c->result, result) && matching_params(c->params, params)) {
      return &c->kind;
    }
  }
  Callback *c = source_alloc(p->src->arena, sizeof *c);
  c->next = p->callbacks;
  p->callbacks = c;
  c->params = params;
  c->result = result;
  Text args = "";
  for (Binding *a = params; a; a = a->next) {
    args = fmt(p, "%s%s%s:{v:%s}", args, a == params ? "" : ",", a->id,
               a->type->normalized);
  }
  c->kind.name = "callback";
  c->kind.normalized = fmt(p, "((%s)=>%s)", args, result->normalized);
  c->kind.initial = "(()=>{throw 'unassigned callback';})";
  return &c->kind;
}

static Kind *procedural_type(Parser *p) {
  enter(p);
  int function = take(p, "function");
  if (!function) {
    need(p, "procedure");
  }
  Binding *scope = p->scope;
  p->scope = p->names;
  Binding *params = parameters(p);
  p->names = p->scope;
  p->scope = scope;
  Kind *result = &nothing;
  if (function) {
    need(p, ":");
    result = type(p);
  }
  p->depth--;
  return callback_kind(p, params, result);
}

static Value indirect_call(Parser *p, Value v) {
  Callback *c = (Callback *)v.type;
  Binding target = {.id = v.code, .params = c->params, .type = c->result};
  return call(p, &target);
}
