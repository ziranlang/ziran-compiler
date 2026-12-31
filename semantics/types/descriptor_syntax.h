/* Generic inference copies syntax and resolves parameter names in each new
 * scope. Build fresh nodes for every occurrence, even for shared offsets in
 * the descriptor DAG. Charge expansion against one budget per image. */
static Node *descriptor_syntax(TypeViews *, uint32_t);

static void syntax_spend(TypeViews *r, size_t amount) {
  if (amount > r->syntax_left) {
    zx_error("the types of this image are too large to bind");
  }
  r->syntax_left -= amount;
}

static Node *syntax_node(TypeViews *r, int kind, const char *name) {
  syntax_spend(r, 8);
  Node *n = source_node(r->source, kind, 0);
  n->text = name;
  return n;
}

static const char *syntax_text(TypeViews *r, uint32_t index) {
  const char *text = descriptor_text(r, index);
  syntax_spend(r, strlen(text));
  return text;
}

static Node *syntax_name(TypeViews *r, const char *name) {
  return syntax_node(r, N_TYPE_NAME, name);
}

static Node *syntax_parameters(TypeViews *r, const uint32_t *variables,
                               uint32_t count) {
  const uint32_t *words = r->p->descriptors;
  Node *head = NULL, **tail = &head;
  for (uint32_t i = 0; i < count; i++) {
    const uint32_t *v = words + variables[i];
    int variable = (*v & TYPE_RECORD_TAG_MASK) == ZX_TYPE_VARIABLE;
    Node *n = descriptor_syntax(r, variable ? v[1] : variables[i]);
    n->kind = N_TYPE_PARAMETER;
    if (variable && (v[2] & ZX_TYPE_VARIABLE_CONSTRAINT)) {
      n->annotation = descriptor_syntax(r, v[3]);
    }
    if (variable && (v[2] & ZX_TYPE_VARIABLE_DEFAULT)) {
      n->a = descriptor_syntax(r, v[3 + !!n->annotation]);
    }
    *tail = n;
    tail = &n->next;
  }
  return head;
}

static Node *syntax_function(TypeViews *r, uint32_t at, int properties) {
  const uint32_t *d = r->p->descriptors + at;
  Node *fn = syntax_node(r, N_TYPE_FUNCTION, NULL);
  if ((*d & TYPE_RECORD_TAG_MASK) == ZX_TYPE_GENERIC) {
    fn->type_parameters = syntax_parameters(r, d + 2, d[1]);
    at = d[2 + d[1]];
    d = r->p->descriptors + at;
  }
  uint32_t count = d[1], flags = d[3 + count];
  uint32_t optional = flags & ZX_TYPE_FN_PARAM_FLAGS ? d[4 + count] : 0;
  Node **tail = &fn->items;
  for (uint32_t i = 0; i < count; i++) {
    char *name = source_alloc(&r->f->arena, 16);
    snprintf(name, 16, "arg%u", i);
    Node *arg = *tail = syntax_node(r, N_PARAM, NULL);
    arg->a = syntax_node(r, N_NAME, name);
    arg->annotation = descriptor_syntax(r, d[2 + i]);
    if ((flags & ZX_TYPE_FN_REST) && i + 1 == count) {
      arg->flags = F_REST;
    } else if (type_parameter_optional(optional, i)) {
      arg->flags = F_OPTIONAL;
    }
    tail = &arg->next;
  }
  if (flags & 2) { /* Packed arguments. */
    Node *arg = *tail = syntax_node(r, N_PARAM, NULL);
    arg->flags = F_REST;
    arg->a = syntax_node(r, N_NAME, "args");
    arg->annotation = syntax_node(r, N_TYPE_ARRAY, NULL);
    arg->annotation->a = syntax_name(r, "any");
  }
  if (flags & ZX_TYPE_FN_GUARD) {
    const uint32_t *guard = d + 1 + count + zx_type_function_extra(flags);
    char *name = source_alloc(&r->f->arena, 16);
    snprintf(name, 16, "arg%u", guard[0]);
    fn->a = syntax_node(r, N_TYPE_PREDICATE, name);
    fn->a->flags = guard[1] ? F_ASSERTS : 0;
    if (guard[2] != UINT32_MAX) {
      fn->a->a = descriptor_syntax(r, guard[2]);
    }
  } else {
    fn->a = descriptor_syntax(r, d[2 + count]);
  }
  if (properties && (flags & ZX_TYPE_FN_PROPERTIES)) {
    Node *both = syntax_node(r, N_TYPE_INTERSECTION, NULL);
    both->a = fn;
    both->b = descriptor_syntax(r, view_function_properties(r->p, at));
    return both;
  }
  return fn;
}

static Node *syntax_object(TypeViews *r, const uint32_t *d) {
  Node *object = syntax_node(r, N_TYPE_OBJECT, NULL);
  Node **tail = &object->items, **calls = &object->a;
  const uint32_t *field = d + 3;
  for (uint32_t i = 0; i < d[2]; i++, field += 3) {
    const char *name = syntax_text(r, field[0]);
    const uint32_t *member = r->p->descriptors + field[1];
    uint32_t tag = *member & TYPE_RECORD_TAG_MASK;
    if (!strcmp(name, "new") && (tag == ZX_TYPE_FUNCTION || tag == ZX_TYPE_GENERIC ||
                                 tag == ZX_TYPE_OVERLOAD)) {
      int multiple = tag == ZX_TYPE_OVERLOAD;
      for (uint32_t j = 0; j < (multiple ? member[1] : 1); j++) {
        Node *fn = *calls = syntax_function(r, multiple ? member[2 + j] : field[1], 0);
        fn->flags |= F_CONSTRUCT;
        calls = &fn->next;
      }
      continue;
    }
    Node *prop = *tail = syntax_node(r, N_PROPERTY, name);
    prop->flags = F_TYPE_ONLY | (field[2] & 2 ? F_READONLY : 0);
    int key = read_indexer(name);
    if (key >= 0) {
      prop->text = "[]";
      prop->a = syntax_name(r, key == ZX_NUMBER     ? "number"
                               : key == TYPE_SYMBOL ? "symbol"
                                                    : "string");
    } else if (field[2] & 1) {
      prop->flags |= F_OPTIONAL;
    }
    if (type_views_bracket(name) == TYPE_VIEWS_SYMBOL) {
      prop->d =
          syntax_node(r, N_GET, source_text(&r->f->arena, name + 8, strlen(name) - 9));
      prop->d->a = syntax_node(r, N_NAME, "Symbol");
    }
    prop->annotation = descriptor_syntax(r, field[1]);
    tail = &prop->next;
  }
  return object;
}

static Node *descriptor_syntax(TypeViews *r, uint32_t at) {
  const uint32_t *d = r->p->descriptors + at;
  uint32_t tag = *d & TYPE_RECORD_TAG_MASK;
  switch (tag) {
  case ZX_TYPE_PARAMETER: {
    const char *name = syntax_text(r, d[1]);
    if (view_reserved_word(name)) {
      zx_error("the keyword %s names a type of an imported image", name);
    }
    view_check_type_name(name);
    return syntax_name(r, name);
  }
  case ZX_TYPE_FUNCTION:
  case ZX_TYPE_GENERIC:
    return syntax_function(r, at, 1);
  case ZX_TYPE_OBJECT:
    if (d[1] == UINT32_MAX) {
      return syntax_object(r, d);
    }
    /* fall through */
  case ZX_TYPE_ALIAS:
  case ZX_TYPE_NAMED: {
    const char *name = r->records[d[1]] ? syntax_text(r, d[1]) : "unknown";
    return syntax_name(r, !strcmp(name, "default") ? "_kw_default" : name);
  }
  case ZX_TYPE_APPLICATION: {
    const char *name = syntax_text(r, d[1]);
    int builtin = type_views_builtin(name);
    if (!builtin && !r->records[d[1]]) {
      return syntax_name(r, "any");
    }
    Node *use = syntax_name(r, name);
    use->flags = builtin == TYPE_VIEWS_HOST ? F_TYPE_ONLY : 0;
    Node **tail = &use->items;
    for (uint32_t i = 0; i < d[2]; i++) {
      *tail = descriptor_syntax(r, d[3 + i]);
      tail = &(*tail)->next;
    }
    return use;
  }
  case ZX_TYPE_NOTE: {
    Node *inner = descriptor_syntax(r, d[1]);
    if (d[2] == ZX_TYPE_NOTE_READONLY) {
      inner->flags |= F_READONLY;
    }
    return inner;
  }
  case ZX_TYPE_ARRAY: {
    Node *array = syntax_node(r, N_TYPE_ARRAY, NULL);
    array->a = descriptor_syntax(r, d[1]);
    return array;
  }
  case ZX_TYPE_TUPLE: {
    Node *tuple = syntax_node(r, N_TYPE_TUPLE, NULL);
    Node **tail = &tuple->items;
    for (uint32_t i = 0; i < d[1]; i++) {
      unsigned kinds = 0;
      uint32_t item = type_views_position(r->p, d[2 + i], &kinds, NULL);
      Node *value = descriptor_syntax(r, item);
      if (kinds) {
        *tail = syntax_node(r, N_TYPE_TUPLE_ITEM, NULL);
        (*tail)->flags = kinds & (1u << ZX_TYPE_NOTE_REST) ? F_REST : F_OPTIONAL;
        (*tail)->a = value;
      } else {
        *tail = value;
      }
      tail = &(*tail)->next;
    }
    return tuple;
  }
  case ZX_TYPE_OVERLOAD:
  case ZX_TYPE_INTERSECTION:
  case ZX_TYPE_UNION: {
    if (!d[1]) {
      zx_error("empty composite type in a generic declaration");
    }
    Node *result = descriptor_syntax(r, d[2]);
    for (uint32_t i = 1; i < d[1]; i++) {
      Node *op = syntax_node(
          r, tag == ZX_TYPE_UNION ? N_TYPE_UNION : N_TYPE_INTERSECTION, NULL);
      op->a = result;
      op->b = descriptor_syntax(r, d[2 + i]);
      result = op;
    }
    return result;
  }
  case ZX_TYPE_LITERAL: {
    Node *literal = syntax_node(r, N_TYPE_LITERAL, syntax_text(r, d[2]));
    literal->flags = d[1] == ZX_STRING   ? TOK_STRING
                     : d[1] == ZX_NUMBER ? TOK_NUMBER
                                         : TOK_NAME;
    if (d[1] == ZX_NUMBER) {
      literal->number = strtod(literal->text, NULL);
    }
    return literal;
  }
  case ZX_TYPE_PROMISE: {
    Node *promise = syntax_name(r, "Promise");
    promise->items = descriptor_syntax(r, d[1]);
    return promise;
  }
  case ZX_TYPE_SCALAR:
    switch (d[1]) {
    case ZX_VOID:
      return syntax_name(r, "void");
    case ZX_NUMBER:
      return syntax_name(r, "number");
    case ZX_BOOLEAN:
      return syntax_name(r, "boolean");
    case ZX_STRING:
      return syntax_name(r, "string");
    case ZX_NULL:
      return syntax_name(r, "null");
    case ZX_TYPE_BYTES:
      return syntax_name(r, "Uint8Array");
    case ZX_TYPE_UNDEFINED:
      return syntax_name(r, "undefined");
    case ZX_TYPE_TOP:
      return syntax_name(r, "unknown");
    case ZX_TYPE_BIGINT:
      return syntax_name(r, "bigint");
    case ZX_TYPE_NEVER:
      return syntax_name(r, "never");
    case ZX_TYPE_NON_PRIMITIVE:
      return syntax_name(r, "object");
    case ZX_TYPE_SYMBOL:
      return syntax_name(r, "symbol");
    case ZX_PROMISE: {
      Node *promise = syntax_name(r, "Promise");
      promise->items = syntax_name(r, "unknown");
      return promise;
    }
    default:
      return syntax_name(r, "any");
    }
  default:
    zx_error("invalid type in a generic declaration");
  }
}

static Node *read_declaration(TypeViews *r, uint32_t at) {
  const uint32_t *d = r->p->descriptors + at;
  Node *alias = syntax_node(r, N_TYPE, syntax_text(r, d[1]));
  view_check_type_name(alias->text);
  alias->flags = F_EXPORT;
  alias->type_parameters = syntax_parameters(r, d + 3, d[2]);
  alias->annotation = descriptor_syntax(r, d[3 + d[2]]);
  return alias;
}

#ifndef ZIRAN_WITHOUT_TREE
/* Reuse the editor's reachability walk, but bind its records as declarations.
 * Qualified names are the aliases a type-only namespace makes visible. */
Node *type_records_declarations(Frontend *f, ZxRuntime *runtime, const uint32_t *roots,
                                uint32_t count, Source *source) {
  Views view;
  if (!view_start(&view, runtime, roots, count)) {
    return NULL;
  }
  TypeViews reader = {.f = f,
                      .runtime = runtime,
                      .p = view.p,
                      .records = view.found,
                      .source = source,
                      .syntax_left = TYPE_VIEWS_TEXT};
  TypeViews *r = &reader;
  Node *tree = syntax_node(r, N_BLOCK, NULL);
  Node **tail = &tree->items;
  for (uint32_t i = 0; i < view.count; i++) {
    NamedRecord *record = &view.records[i];
    const uint32_t *d = view.p->descriptors + record->at;
    const char *name = syntax_text(r, d[1]);
    view_check_type_name(name);
    Node *n;
    if (record->tag == ZX_TYPE_TEMPLATE) {
      n = read_declaration(r, record->at);
    } else if (record->tag == ZX_TYPE_ALIAS) {
      n = syntax_node(r, N_TYPE, name);
      n->annotation = descriptor_syntax(r, d[2]);
    } else {
      n = syntax_node(r, N_INTERFACE, name);
      n->annotation = syntax_object(r, d);
    }
    n->flags = strchr(name, '.') ? F_NAMESPACE : F_EXPORT;
    if (!strcmp(name, "default")) {
      n->text = "_kw_default";
      n->flags = 0;
    }
    *tail = n;
    tail = &n->next;
  }
  ZxModule *module = &view.p->modules[view.p->root];
  for (uint32_t i = 0; i < module->export_count; i++) {
    ZxExport *e = &module->exports[i];
    const char *name = syntax_text(r, e->name);
    Node *vars = *tail = syntax_node(r, N_VARIABLES, "const");
    vars->flags = F_CONST | F_AMBIENT | F_EXPORT;
    Node *binding = vars->items = syntax_node(r, N_BIND, NULL);
    binding->flags = F_CONST | F_AMBIENT;
    binding->a =
        syntax_node(r, N_NAME, !strcmp(name, "default") ? "_kw_default" : name);
    binding->annotation = descriptor_syntax(r, e->descriptor);
    tail = &vars->next;
  }
  view_finish(&view);
  return tree;
}
#endif
