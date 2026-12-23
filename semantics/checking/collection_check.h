/* What is expected of the argument of a collection: entries with the types KEY and
 * VALUE, as far as they are known. A pair or function written there takes its type from
 * them, and a call such as array.map gives separate positions. */
static Type *entry_context(Check *c, Node *arg, int map, Type *key, Type *value) {
  if (map ? !key && !value && arg->kind == N_ARRAY : !key) {
    return NULL;
  }
  Type *entries = primitive(c, ZX_ARRAY);
  if (!map) {
    entries->element = key;
    return entries;
  }
  Node *pair = source_node(arg->source, N_TYPE_TUPLE, arg->start);
  pair->flags |= F_READONLY;
  pair->items = source_node(arg->source, N_TYPE_NAME, arg->start);
  pair->items->type = key ? key : primitive(c, TYPE_UNKNOWN);
  pair->items->next = source_node(arg->source, N_TYPE_NAME, arg->start);
  pair->items->next->type = value ? value : primitive(c, TYPE_UNKNOWN);
  entries->element = frontend_type(c->frontend, c->scope, pair);
  return entries;
}

typedef struct {
  Check *c;
  int map;
  Type *key, *value;   /* The types that are given, or NULL. */
  Type *keys, *values; /* Those of the entries. */
} CheckedEntries;

static void check_entry(void *state, Node *at, Type *key, Type *value) {
  CheckedEntries *e = state;
  Frontend *f = e->c->frontend;
  if (!key || !value) {
    source_error(at->source, at->start,
                 e->map ? "TS2769: expected a key-value pair"
                        : "TS2769: expected an iterable");
  }
  require_type(at, key, e->key);
  if (!e->key) {
    e->keys = check_union(f, e->keys, frontend_widen(f, key));
  }
  if (e->map) {
    require_type(at, value, e->value);
    if (!e->value) {
      e->values = check_union(f, e->values, frontend_widen(f, value));
    }
  }
}

static Type *collection_call(Check *c, Node *n, int id, Type *context) {
  Frontend *f = c->frontend;
  Node *arg = n->items, *annotation = n->a->annotation;
  int map = id == ZX_BUILTIN_MAP || id == ZX_BUILTIN_WEAK_MAP;
  int weak = id == ZX_BUILTIN_WEAK_MAP || id == ZX_BUILTIN_WEAK_SET;
  int group = id == FRONTEND_MAP_GROUP_BY || id == FRONTEND_OBJECT_GROUP_BY;
  int ref = id == ZX_BUILTIN_WEAK_REF,
      registry = id == ZX_BUILTIN_FINALIZATION_REGISTRY;
  if (group ? ((n->flags & F_CONSTRUCT) || !arg || !arg->next || arg->next->next)
            : (!(n->flags & F_CONSTRUCT) || (arg && arg->next) ||
               ((ref || registry) && !arg))) {
    source_error(n->source, n->start,
                 "TS2554: invalid collection constructor arguments");
  }
  if (annotation && !group &&
      (map ? (!annotation->next || annotation->next->next)
           : annotation->next != NULL)) {
    source_error(n->source, n->start,
                 "TS2558: wrong number of collection type arguments");
  }
  Type *key = annotation ? frontend_type(f, c->scope, annotation) : NULL;
  Type *value = annotation && annotation->next
                    ? frontend_type(f, c->scope, annotation->next)
                    : NULL;
  if (!annotation && !group && context) {
    Type *target = check_without(f, check_without(f, context, ZX_VOID), ZX_NULL);
    const char *name = target && target->collection_arguments ? target->name : "";
    if (!strcmp(strncmp(name, "Readonly", 8) ? name : name + 8, n->a->text)) {
      key = target->collection_arguments[0];
      value = target->collection_arguments[1];
    }
  }
  if (group) {
    Type *item = frontend_from_element(f, check_expression(c, arg, NULL));
    if (!item) {
      source_error(arg->source, arg->start, "TS2345: expected an iterable");
    }
    Type *callback = primitive(c, ZX_FUNCTION);
    callback->arity = 2;
    callback->parameters = source_alloc(&f->arena, 2 * sizeof *callback->parameters);
    callback->parameters[0] = item;
    callback->parameters[1] = primitive(c, ZX_NUMBER);
    callback->result = key ? key : primitive(c, TYPE_UNKNOWN);
    Type *select = check_expression(c, arg->next, callback);
    require_type(arg->next, select, callback);
    Type *bucket = primitive(c, ZX_ARRAY);
    bucket->element = item;
    if (id == FRONTEND_OBJECT_GROUP_BY) {
      Type *keys = check_union(
          f, check_union(f, primitive(c, ZX_STRING), primitive(c, ZX_NUMBER)),
          primitive(c, TYPE_SYMBOL));
      require_type(arg->next, select->result, keys);
      Type *record = primitive(c, ZX_OBJECT);
      record->element = check_union(f, bucket, frontend_undefined(f));
      return record;
    }
    return frontend_collection(f, "Map", key ? key : frontend_widen(f, select->result),
                               bucket);
  }
  if (registry) {
    Type *callback = primitive(c, ZX_FUNCTION);
    callback->arity = 1;
    callback->parameters = source_alloc(&f->arena, sizeof *callback->parameters);
    callback->parameters[0] = key ? key : primitive(c, TYPE_UNKNOWN);
    callback->result = primitive(c, ZX_VOID);
    require_type(arg, check_expression(c, arg, callback), callback);
  } else if (ref) {
    Type *target = check_expression(c, arg, key);
    require_type(arg, target, key);
    if (!key) {
      key = target;
    }
  } else if (!arg || arg->kind == N_NULL || arg->kind == N_UNDEFINED) {
    /* Without entries and types, a collection takes and gives anything. */
    key = key || weak ? key : primitive(c, TYPE_ANY);
    value = value ? value : primitive(c, TYPE_ANY);
  } else {
    check_expression(c, arg, entry_context(c, arg, map, key, value));
    CheckedEntries entries = {.c = c, .map = map, .key = key, .value = value};
    frontend_entries(f, c->scope, arg, map, check_entry, &entries);
    key = key ? key : entries.keys;
    value = value ? value : entries.values;
  }
  if ((ref || weak) && key) {
    require_type(
        n, key,
        check_union(f, primitive(c, TYPE_NON_PRIMITIVE), primitive(c, TYPE_SYMBOL)));
  }
  return frontend_collection(f, n->a->text, key, value);
}
