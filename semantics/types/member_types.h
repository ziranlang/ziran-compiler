/* Every constituent must be usable as a property key. A constrained type
 * parameter permits the same keys as its constraint. */
static int property_key_type(Type *key, unsigned depth) {
  if (!key || depth > 128) {
    return 0;
  }
  if (key->kind == TYPE_UNION) {
    return property_key_type(key->element, depth + 1) &&
           property_key_type(key->result, depth + 1);
  }
  if (key->syntax && key->syntax->kind == N_TYPE_PARAMETER) {
    return property_key_type(key->element, depth + 1);
  }
  int kind = frontend_kind(key);
  return key->kind == TYPE_SYMBOL || key->kind == TYPE_ANY || key->kind == TYPE_NEVER ||
         kind == ZX_NUMBER || kind == ZX_STRING;
}

int frontend_property_key(Type *key) {
  return property_key_type(key, 0);
}

/* A numeric property must round-trip through JavaScript's number formatting.
 * For example, '2.5' is a numeric name whereas '2.50' is just a string. */
int frontend_numeric_member_name(const char *name) {
  if (!*name) {
    return 0;
  }
  char *end;
  double value = strtod(name, &end);
  if (*end) {
    return 0;
  }
  char canonical[48];
  zx_format_number(value, canonical, sizeof canonical);
  return !strcmp(name, canonical);
}

/* A declared member takes precedence over an index signature. Numbers
 * use the string signature only if there is no numeric signature. */
static int readonly_key(Type *object, Type *key, const char *name) {
  if (key && key->kind == TYPE_UNION) {
    return readonly_key(object, key->element, name) ||
           readonly_key(object, key->result, name);
  }
  if (!name && key && key->kind == TYPE_LITERAL) {
    name = key->name;
  }
  int numeric =
      frontend_kind(key) == ZX_NUMBER || (name && frontend_numeric_member_name(name));
  if (object->kind == TYPE_UNION) {
    /* An invalid numeric access has no write constraint. A declared
     * property can supply a position even without a common index. */
    if (numeric && !check_index_signature(object, ZX_NUMBER) &&
        !check_index_signature(object, ZX_STRING) &&
        !(name && check_declared_member(object, name))) {
      return 0;
    }
    return readonly_key(object->element, key, name) ||
           readonly_key(object->result, key, name);
  }
  if (frontend_kind(object) == ZX_STRING) {
    return numeric;
  }
  for (Symbol *p = object->properties; name && p; p = p->next) {
    if (!strcmp(p->name, name)) {
      return 0;
    }
  }
  if (key && key->kind == TYPE_SYMBOL) {
    return object->readonly_symbol_index;
  }
  if (object->number_index && numeric) {
    return object->readonly_number_index;
  }
  return object->readonly_string_index;
}

int frontend_readonly_index(Type *object, Node *access) {
  if (object->mapped_readonly && access->kind == N_INDEX) {
    return 1;
  }
  if (object->kind != TYPE_UNION && frontend_kind(object) != ZX_STRING &&
      !object->readonly_string_index && !object->readonly_number_index &&
      !object->readonly_symbol_index) {
    return 0;
  }
  if (access->kind == N_GET) {
    return readonly_key(object, NULL, access->text);
  }
  Node *key = access->b;
  if (key->kind == N_NUMBER) {
    char name[48];
    zx_format_number(key->number, name, sizeof name);
    return readonly_key(object, key->type, name);
  }
  return readonly_key(object, key->type, key->kind == N_STRING ? key->text : NULL);
}

static void check_member_index(Frontend *f, Symbol *member, Type *index,
                               const char *kind, Node *location) {
  if (!index || !location) {
    return;
  }
  if (!check_assignable(member->type, index, 0) ||
      (member->optional && !check_assignable(frontend_undefined(f), index, 0))) {
    source_diagnostic(
        location->source, location->name_start ? location->name_start : location->start,
        "TS2411: Property '%s' is incompatible with the %s index signature.",
        member->name, kind);
  }
}

/* A union key declares an index for each constituent. Remember the first
 * declaration in each key domain so both ends of a collision are reported. */
static void record_index(Node **slot, Node *index) {
  if (*slot && *slot != index) {
    source_diagnostic((*slot)->source, (*slot)->start,
                      "TS2374: Duplicate index signature.");
    source_diagnostic(index->source, index->start,
                      "TS2374: Duplicate index signature.");
  } else {
    *slot = index;
  }
}

typedef struct PatternIndex {
  struct PatternIndex *next;
  Type *key;
  Node *declaration;
} PatternIndex;

static void record_index_keys(Frontend *f, Type *key, Node *index, Node **strings,
                              Node **numbers, Node **symbols, PatternIndex **patterns) {
  if (key->kind == TYPE_UNION) {
    record_index_keys(f, key->element, index, strings, numbers, symbols, patterns);
    record_index_keys(f, key->result, index, strings, numbers, symbols, patterns);
  } else if (key->kind == TYPE_SYMBOL) {
    record_index(symbols, index);
  } else if (key->kind == ZX_NUMBER) {
    record_index(numbers, index);
  } else if (key->kind == ZX_STRING && key->syntax &&
             key->syntax->kind == N_TYPE_TEMPLATE) {
    /* A template overlaps string but only repeats an equivalent pattern. */
    for (PatternIndex *p = *patterns; p; p = p->next) {
      if (check_assignable(key, p->key, 0) && check_assignable(p->key, key, 0)) {
        record_index(&p->declaration, index);
        return;
      }
    }
    PatternIndex *entry = source_alloc(&f->arena, sizeof *entry);
    *entry = (PatternIndex){*patterns, key, index};
    *patterns = entry;
  } else if (key->kind == ZX_STRING) {
    record_index(strings, index);
  }
}

/* Only repeated names need the declaration-order and source checks below.
 * Keep the original list order for diagnostics and overloads. */
typedef struct {
  const char *name;
  int repeated;
} MemberNameCount;

typedef struct {
  MemberNameCount *slots;
  size_t mask;
} MemberNames;

static MemberNameCount *member_name_slot(MemberNames names, const char *name) {
  uint32_t hash = 2166136261u;
  for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
    hash = (hash ^ *p) * 16777619u;
  }
  size_t i = hash & names.mask;
  while (names.slots[i].name && strcmp(names.slots[i].name, name)) {
    i = (i + 1) & names.mask;
  }
  return &names.slots[i];
}

/* Before resolution only fixed names can be counted. After resolution use
 * the actual symbol list, including inherited and computed properties. */
static MemberNames count_member_names(Frontend *f, Node *items, Symbol *properties) {
  size_t count = 0;
  for (Node *p = items; p; p = p->next) {
    if (!p->text || p->d || (p->flags & F_MAPPED)) {
      return (MemberNames){0};
    }
    ++count;
  }
  for (Symbol *p = properties; p; p = p->next) {
    ++count;
  }
  if (count < 32) {
    return (MemberNames){0};
  }
  size_t capacity = 64;
  while (capacity < count * 2) {
    capacity *= 2;
  }
  MemberNames names = {source_alloc(&f->arena, capacity * sizeof(MemberNameCount)),
                       capacity - 1};
  while (items || properties) {
    const char *name;
    if (items) {
      name = items->text;
      items = items->next;
    } else {
      name = properties->name;
      properties = properties->next;
    }
    MemberNameCount *slot = member_name_slot(names, name);
    slot->repeated = slot->name != NULL;
    slot->name = name;
  }
  return names;
}

static int may_repeat(MemberNames names, const char *name) {
  return !names.slots || member_name_slot(names, name)->repeated;
}

/* Check the resolved domain so aliases and reduced unions behave like the
 * equivalent inline key. Boolean literals are invalid keys (TS1268). */
static int finite_or_generic_index(Type *key) {
  if (key->kind == TYPE_UNION) {
    return finite_or_generic_index(key->element) ||
           finite_or_generic_index(key->result);
  }
  return (key->syntax && key->syntax->kind == N_TYPE_PARAMETER) ||
         (key->kind == TYPE_LITERAL &&
          (key->element->kind == ZX_STRING || key->element->kind == ZX_NUMBER));
}

/* A string index covers numeric names too, but never symbol properties. For
 * inherited members the offending declaration is the newly added index. */
static void check_member_indexes(Frontend *f, Node *shape, Type *type, Type *base) {
  if (!type->symbol_index && !type->element && !type->number_index) {
    return;
  }
  Node *strings = NULL, *numbers = NULL, *symbols = NULL;
  PatternIndex *patterns = NULL;
  for (Node *index = shape->items; index; index = index->next) {
    if (!index->text || strcmp(index->text, "[]") || !index->a || !index->a->type) {
      continue;
    }
    if (index->flags & F_INVALID_INDEX_PARAMETER) {
      continue;
    }
    Type *key = index->a->type;
    if (index->a->kind == N_TYPE_NAME && !strcmp(index->a->text, "unique symbol")) {
      source_diagnostic(index->source, index->a->start,
                        "TS1335: 'unique symbol' types are not allowed here.");
      continue;
    }
    if (finite_or_generic_index(key)) {
      source_diagnostic(
          index->source, index->a->name_start,
          "TS1337: An index signature parameter type cannot be a literal "
          "type or generic type. Consider using a mapped object type instead.");
      continue;
    }
    if (key->kind != TYPE_SYMBOL && key->kind != ZX_NUMBER && key->kind != ZX_STRING &&
        !(key->kind == TYPE_UNION && frontend_property_key(key))) {
      source_diagnostic(index->source, index->a->name_start,
                        "TS1268: An index signature parameter type must be string, "
                        "number, symbol, or a template literal type.");
      continue;
    }
    if (index->flags & F_MISSING_INDEX_TYPE) {
      source_diagnostic(index->source, index->start,
                        "TS1021: An index signature must have a type annotation.");
    }
    record_index_keys(f, key, index, &strings, &numbers, &symbols, &patterns);
  }
  /* Retain the broad index independently of declaration order. Narrower
   * signatures must satisfy it, just like a numeric index. */
  if (strings && patterns && strings->annotation && strings->annotation->type) {
    type->element = strings->annotation->type;
    type->readonly_string_index = !!(strings->flags & F_READONLY);
    for (PatternIndex *p = patterns; p; p = p->next) {
      Node *decl = p->declaration;
      if (decl->annotation && decl->annotation->type &&
          !check_assignable(decl->annotation->type, type->element, 0)) {
        source_diagnostic(
            decl->source, decl->start,
            "TS2413: Template index type is not assignable to string index type.");
      }
    }
  }
  if (base && (shape->flags & F_CLASS) &&
      ((numbers && base->number_index &&
        !check_assignable(type->number_index, base->number_index, 0)) ||
       (strings && base->element &&
        !check_assignable(type->element, base->element, 0)) ||
       (symbols && base->symbol_index &&
        !check_assignable(type->symbol_index, base->symbol_index, 0)))) {
    source_diagnostic(shape->source, shape->name_start,
                      "TS2415: Class incorrectly extends its base class. Index "
                      "signatures are incompatible.");
  }
  /* Arrays and promises also store their payload in element. Only an
   * inherited object index applies to named properties. */
  int string_index = strings || (base && base->kind == ZX_OBJECT && base->element);
  Type *numeric = type->kind == ZX_ARRAY ? type->element : type->number_index;
  if (numbers && string_index && type->element &&
      !check_assignable(type->number_index, type->element, 0)) {
    source_diagnostic(
        numbers->source, numbers->start,
        "TS2413: Number index type is not assignable to string index type.");
  }
  MemberNames names = count_member_names(f, NULL, type->properties);
  for (Symbol *member = type->properties; member; member = member->next) {
    Node *decl = member->declaration;
    if (!decl || !member->type) {
      continue;
    }
    int duplicate = 0;
    for (Symbol *other = may_repeat(names, member->name) ? type->properties : NULL;
         other; other = other->next) {
      Node *first = other->declaration;
      if (first && first->source == decl->source && first->start < decl->start &&
          !strcmp(other->name, member->name)) {
        duplicate = 1;
        break;
      }
    }
    if (duplicate) {
      continue;
    }
    int inherited = 0;
    for (Symbol *p = base ? base->properties : NULL; p; p = p->next) {
      if (p->declaration == decl) {
        inherited = 1;
        break;
      }
    }
    Type *key = decl->d ? decl->d->type : NULL;
    if (key && key->kind == TYPE_SYMBOL) {
      check_member_index(f, member, type->symbol_index, "symbol",
                         inherited ? symbols : decl);
    } else {
      if ((key && frontend_kind(key) == ZX_NUMBER) ||
          frontend_numeric_member_name(member->name)) {
        check_member_index(f, member, numeric, "number", inherited ? numbers : decl);
      }
      if (patterns) {
        Type *name = frontend_literal(f, &(Node){.text = member->name}, ZX_STRING);
        for (PatternIndex *p = patterns; p; p = p->next) {
          Node *annotation = p->declaration->annotation;
          if (annotation && annotation->type && check_assignable(name, p->key, 0)) {
            check_member_index(f, member, annotation->type, "template",
                               inherited ? p->declaration : decl);
          }
        }
      }
      if (string_index) {
        check_member_index(f, member, type->element, "string",
                           inherited ? strings : decl);
      }
    }
  }
}

static int bindable_class_key(Node *key) {
  /* A private read is lowered to a lookup in a receiver-specific slot. It
   * does not denote a stable property path for an inferred class index. */
  if (key->kind == N_GET) {
    Node *base = key->a;
    if (base->kind == N_CAST) {
      base = base->a;
    }
    if (base->kind == N_CALL && (base->flags & F_PRIVATE_RECEIVER)) {
      return 0;
    }
  }
  return key->kind == N_NAME || key->kind == N_GET || key->kind == N_INDEX;
}

/* A class member named by a variable of broad key type creates an implicit
 * index. Its value includes the other fields reachable through that key.
 * Check non-bindable expressions against that index after collecting all
 * valid declarations, independently of their order in the class. */
static void infer_class_indexes(Frontend *f, Type *type) {
  int strings = 0, numbers = 0;
  for (Symbol *p = type->properties; p; p = p->next) {
    Node *decl = p->declaration;
    Node *key = decl ? decl->d : NULL;
    if (!key || !bindable_class_key(key) || !key->type) {
      continue;
    }
    strings |= key->type->kind == ZX_STRING;
    numbers |= key->type->kind == ZX_NUMBER || key->type->kind == TYPE_ANY;
  }
  strings &= !type->element;
  numbers &= !type->number_index;
  if (!strings && !numbers) {
    return;
  }
  for (Symbol *p = type->properties; p; p = p->next) {
    Node *decl = p->declaration;
    if (!decl || !p->type || (decl->flags & (F_PRIVATE | F_PROTECTED))) {
      continue;
    }
    Node *key = decl->d;
    if (key &&
        (!bindable_class_key(key) || !key->type || key->type->kind == TYPE_SYMBOL)) {
      continue;
    }
    int numeric =
        key ? frontend_kind(key->type) == ZX_NUMBER || key->type->kind == TYPE_ANY
            : frontend_numeric_member_name(p->name);
    if (strings) {
      type->element = frontend_union(f, type->element, p->type);
    }
    if (numbers && numeric) {
      type->number_index = frontend_union(f, type->number_index, p->type);
    }
  }
  for (Symbol *p = type->properties; p; p = p->next) {
    Node *decl = p->declaration;
    Node *key = decl ? decl->d : NULL;
    if (!key || !key->type || !p->type || bindable_class_key(key) ||
        key->type->kind == TYPE_SYMBOL) {
      continue;
    }
    if (numbers && frontend_kind(key->type) == ZX_NUMBER) {
      check_member_index(f, p, type->number_index, "number", decl);
    }
    if (strings) {
      check_member_index(f, p, type->element, "string", decl);
    }
  }
}

/* A base member can refer to its own subclass, resolving the subclass
 * before the base has installed all its members. Keep these edges
 * until the base is complete, including chains of dependent subclasses. */
typedef struct ClassIndexResolution {
  Type *type, *base;
  struct ClassIndexResolution *next;
  Scope *field_scope;
} ClassIndexResolution;

static void inherit_class_indexes(Type *type, Type *base) {
  if (!type->element) {
    type->element = base->element;
    type->readonly_string_index = base->readonly_string_index;
  }
  if (!type->number_index) {
    type->number_index = base->number_index;
    type->readonly_number_index = base->readonly_number_index;
  }
  if (!type->symbol_index) {
    type->symbol_index = base->symbol_index;
    type->readonly_symbol_index = base->readonly_symbol_index;
  }
}

static void inherit_class_member(Frontend *, Type *, Type *, Symbol *);

static void finish_class_indexes(Frontend *f, ClassIndexResolution *entry, Type *base) {
  for (ClassIndexResolution *p = f->class_indexes; p; p = p->next) {
    if (p->type == base && p != entry) {
      entry->base = base;
      return;
    }
  }
  ClassIndexResolution **link = &f->class_indexes;
  while (*link != entry) {
    link = &(*link)->next;
  }
  *link = entry->next;
  Type *type = entry->type;
  if (entry->base) {
    inherit_class_indexes(type, base);
    /* A receiver predicate such as `this is Derived` can force Derived
     * while its own declaration is still missing from Base. Complete the
     * inherited shape without replacing overrides or earlier copies. */
    for (Symbol *p = base->properties; p; p = p->next) {
      Symbol *own = type->properties;
      while (own && strcmp(own->name, p->name)) {
        own = own->next;
      }
      if (!own) {
        inherit_class_member(f, type, base, p);
      }
    }
  }
  check_member_indexes(f, type->syntax, type, base);
  infer_class_indexes(f, type);
  /* Finishing a child can also remove its descendants from the list. */
  for (ClassIndexResolution *p = f->class_indexes; p;) {
    if (p->base == type) {
      finish_class_indexes(f, p, type);
      p = f->class_indexes;
    } else {
      p = p->next;
    }
  }
}

static Node *indexed_field(Node *shape, const char *name) {
  for (Node *field = shape->items; field; field = field->next) {
    if (field->text && !strcmp(field->text, name)) {
      return field;
    }
  }
  return NULL;
}

static int indexed_domain(Node *shape, Type *key) {
  if (key->kind == TYPE_UNION) {
    return indexed_domain(shape, key->element) && indexed_domain(shape, key->result);
  }
  return key->kind == TYPE_LITERAL && key->name && indexed_field(shape, key->name);
}

/* A member can index its own containing type before the property table has
 * been populated. Resolve the declaration, not the incomplete table. */
static Type *recursive_member_index(Frontend *f, Scope *scope, Node *shape,
                                    Type *object, Node *field) {
  Node *read = field->annotation;
  if (!read || read->kind != N_TYPE_INDEX || read->a->kind != N_TYPE_NAME) {
    return NULL;
  }
  Node *base = read->a;
  int polymorphic = !strcmp(base->text, "this");
  if (!polymorphic) {
    Symbol *s = frontend_find(scope, base->text, 1);
    Node *decl = s ? s->declaration : NULL;
    if (decl && decl->kind == N_TYPE_PARAMETER) {
      Node *bound = decl->annotation;
      if (!bound || bound->kind != N_TYPE_NAME) {
        return NULL;
      }
      s = frontend_find(scope, bound->text, 1);
      decl = s ? s->declaration : NULL;
      polymorphic = 1;
    }
    Node *body = decl ? decl->annotation : NULL;
    if (!body || body->source != shape->source || body->start != shape->start) {
      return NULL;
    }
    if (!polymorphic) {
      Node *arg = base->items, *param = decl->type_parameters;
      for (; arg && param; arg = arg->next, param = param->next) {
        if (!bare_parameter(arg, param->text)) {
          return NULL;
        }
      }
      if (arg || param) {
        return NULL;
      }
    }
  }
  Symbol *key_binding =
      read->b->kind == N_TYPE_NAME ? frontend_find(scope, read->b->text, 1) : NULL;
  int dependent = key_binding && key_binding->declaration &&
                  key_binding->declaration->kind == N_TYPE_PARAMETER;
  Type *key = frontend_type(f, scope, read->b);
  if (key->kind == TYPE_LITERAL && key->name) {
    Node *target = indexed_field(shape, key->name);
    if (!target) {
      return NULL;
    }
    /* Follow fixed keys only. The selected field of a generic projection
     * can change between instantiations. */
    if (!polymorphic && !dependent) {
      Node *next = target;
      for (Node *budget = shape->items; next && budget; budget = budget->next) {
        if (next == field) {
          source_diagnostic(field->source, field->start,
                            "TS2502: '%s' is referenced in its own type annotation.",
                            field->text);
          return frontend_primitive(f, TYPE_ANY);
        }
        Node *link = next->annotation;
        if (!link || link->kind != N_TYPE_INDEX ||
            !bare_parameter(link->a, base->text) || link->b->kind != N_TYPE_LITERAL) {
          break;
        }
        next = indexed_field(shape, link->b->text);
      }
    }
    if (!polymorphic && target != field && target->annotation &&
        target->annotation->kind != N_TYPE_INDEX) {
      Type *value = frontend_type(f, scope, target->annotation);
      return target->flags & F_OPTIONAL
                 ? frontend_union(f, value, frontend_undefined(f))
                 : value;
    }
  } else if (!dependent || !key->element || !indexed_domain(shape, key->element)) {
    return NULL;
  }
  /* A polymorphic receiver or key can be specialized later. */
  Type *slot = frontend_primitive(f, TYPE_INDEXED);
  slot->element = object;
  slot->result = key;
  slot->syntax = read;
  return slot;
}
