/* Utility types operate on resolved members. Never change the source type, which
 * may already be shared by a different instantiation or an imported alias. */
static Type *utility_select(Frontend *f, Node *use, Type *value, Type *constraint) {
  if (value->kind == TYPE_UNION) {
    return frontend_union(f, utility_select(f, use, value->element, constraint),
                          utility_select(f, use, value->result, constraint));
  }
  if (constraint) {
    if (value->kind == TYPE_ANY && constraint->kind != TYPE_ANY &&
        constraint->kind != TYPE_UNKNOWN) {
      return value;
    }
    /* An unresolved Extract still guarantees its filter. Keep the
     * parameter identity so the narrowed value can also flow back to T. */
    if (!strcmp(use->text, "Extract") && value->syntax &&
        value->syntax->kind == N_TYPE_PARAMETER && value->element &&
        !check_assignable(value, constraint, 0)) {
      Type *bound = value->element->kind == TYPE_UNKNOWN
                        ? constraint
                        : intersect_types(f, value->element, constraint, 0);
      if (bound->kind == TYPE_NEVER) {
        return NULL;
      }
      Type *view = frontend_primitive(f, value->kind);
      *view = *value;
      view->element = bound;
      return view;
    }
    int matches = check_assignable(value, constraint, 0) != 0;
    return matches == !strcmp(use->text, "Extract") ? value : NULL;
  }
  if (!strcmp(use->text, "NonNullable")) {
    /* NonNullable<T> is T & {}. Keep the dependency for writes, but
     * expose the non-null portion of the constraint on reads. */
    int parameter = value->syntax && value->syntax->kind == N_TYPE_PARAMETER;
    if (!value->nonnull_generic && (parameter || value->kind == TYPE_INDEXED)) {
      Type *bound = parameter ? value->element : NULL;
      if (bound && bound->kind != TYPE_UNKNOWN) {
        Type *present = check_without(f, check_without(f, bound, ZX_NULL), ZX_VOID);
        if (!present || present == bound || check_assignable(bound, present, 0)) {
          return present ? value : NULL;
        }
        bound = present;
      } else if (parameter) {
        bound = frontend_primitive(f, ZX_OBJECT);
        bound->syntax = source_node(use->source, N_TYPE_OBJECT, use->start);
      }
      Type *view = frontend_primitive(f, value->kind);
      *view = *value;
      view->nonnull_generic = 1;
      if (parameter) {
        view->element = bound;
      }
      return view;
    }
    return value->kind == ZX_NULL || value->kind == ZX_VOID ? NULL : value;
  }
  if (!strcmp(use->text, "Parameters") || !strcmp(use->text, "ConstructorParameters")) {
    if (value->kind == TYPE_NEVER) {
      return value;
    }
    if (value->kind == TYPE_ANY) {
      return array(f, frontend_primitive(f, TYPE_UNKNOWN));
    }
    if (value->syntax && value->syntax->kind == N_TYPE_PARAMETER && value->element &&
        value->element != value) {
      return utility_select(f, use, value->element, NULL);
    }
    /* Like conditional inference, take the last matching public overload.
     * Explicit receivers are stored separately from positional parameters. */
    int constructor = !strcmp(use->text, "ConstructorParameters");
    Type *selected = NULL;
    for (Type *sig = value; sig && sig->kind == ZX_FUNCTION; sig = sig->next) {
      if (sig->constructor == constructor &&
          (!sig->name || strcmp(sig->name, "Function"))) {
        selected = sig;
      }
    }
    if (!selected) {
      source_diagnostic(use->source, use->items->start,
                        "TS2344: %s requires a %s signature.", use->text,
                        constructor ? "construct" : "call");
      return frontend_primitive(f, TYPE_NEVER);
    }
    return frontend_parameter_tuple(f, use, selected, 0);
  }
  if (!strcmp(use->text, "ThisParameterType")) {
    if (value->kind == TYPE_NEVER) {
      return value;
    }
    /* Conditional inference uses the last overload. A receiver inserted
     * for a lowered method is not an explicit this parameter. */
    while (value->kind == ZX_FUNCTION && value->next) {
      value = value->next;
    }
    return value->kind == ZX_FUNCTION && !value->constructor && value->receiver &&
                   !value->implicit_receiver
               ? value->receiver
               : frontend_primitive(f, TYPE_UNKNOWN);
  }
  if (value->kind == TYPE_ANY || value->kind == TYPE_NEVER) {
    return value;
  }
  if (!strcmp(use->text, "InstanceType")) {
    /* Conditional inference selects the last construct signature, including
     * abstract constructors, without invoking it. */
    if (value->syntax && value->syntax->kind == N_TYPE_PARAMETER && value->element) {
      return utility_select(f, use, value->element, NULL);
    }
    Type *instance = NULL;
    for (Type *sig = value; sig && sig->kind == ZX_FUNCTION; sig = sig->next) {
      if (sig->constructor) {
        instance = sig->result;
      }
    }
    if (!instance) {
      source_error(use->source, use->items->start,
                   "TS2344: InstanceType requires a constructor type");
    }
    return instance;
  }
  if (value->kind != ZX_FUNCTION) {
    source_error(use->source, use->start,
                 "TS2344: ReturnType requires a callable type");
  }
  return value->result;
}

static int utility_key(Type *keys, const char *name, int kind) {
  if (keys->kind == TYPE_UNION) {
    return utility_key(keys->element, name, kind) ||
           utility_key(keys->result, name, kind);
  }
  if (keys->kind == TYPE_LITERAL) {
    return name && !strcmp(keys->name, name);
  }
  return keys->kind == TYPE_ANY || keys->kind == kind;
}

/* In a generic declaration keyof T is symbolic. Extract and Exclude
 * can only narrow that key set, even if the filter is still unknown.
 * A concrete application resolves the copied syntax with its own keys. */
static int dependent_keys(Node *key, Type *object) {
  while (key && key->kind == N_TYPE_NAME && key->items &&
         (!strcmp(key->text, "Exclude") || !strcmp(key->text, "Extract"))) {
    key = key->items;
  }
  Type *bound = key ? key->type : NULL;
  for (int i = 0;
       i < 64 && bound && bound->syntax && bound->syntax->kind == N_TYPE_PARAMETER;
       i++) {
    bound = bound->element;
  }
  return bound && bound->syntax && bound->syntax->kind == N_TYPE_KEYOF &&
         frontend_key_subset(bound->syntax->a->type, object);
}

static int pick_keys(Frontend *f, Type *object, Type *keys, Type *out) {
  if (keys->kind == TYPE_UNION) {
    int left = pick_keys(f, object, keys->element, out);
    int right = pick_keys(f, object, keys->result, out);
    return left && right;
  }
  if (keys->kind == TYPE_NEVER) {
    return 1;
  }
  if (keys->kind == TYPE_LITERAL) {
    for (Symbol *p = object->properties; p; p = p->next) {
      if (!strcmp(p->name, keys->name)) {
        property(f, out, p->name, p->type, p->optional)->declaration = p->declaration;
        return 1;
      }
    }
    Type *value =
        object->kind == TYPE_ANY ? object : check_property(f, object, keys->name);
    if (value) {
      property(f, out, keys->name, value, 0);
      return 1;
    }
  } else if (object->kind == TYPE_ANY &&
             (keys->kind == ZX_STRING || keys->kind == ZX_NUMBER ||
              keys->kind == TYPE_SYMBOL)) {
    if (keys->kind == ZX_STRING) {
      out->element = object;
    } else if (keys->kind == ZX_NUMBER) {
      out->number_index = object;
    } else {
      out->symbol_index = object;
    }
    return 1;
  } else if (keys->kind == ZX_STRING && object->element) {
    out->element = object->element;
    out->readonly_string_index = object->readonly_string_index;
    return 1;
  } else if (keys->kind == ZX_NUMBER && (object->number_index || object->element)) {
    out->number_index = object->number_index ? object->number_index : object->element;
    out->readonly_number_index = object->number_index ? object->readonly_number_index
                                                      : object->readonly_string_index;
    return 1;
  } else if (keys->kind == TYPE_SYMBOL && object->symbol_index) {
    out->symbol_index = object->symbol_index;
    out->readonly_symbol_index = object->readonly_symbol_index;
    return 1;
  }
  return 0;
}

static Type *utility_members(Frontend *f, Node *use, Type *base, Type *keys) {
  int partial = !strcmp(use->text, "Partial"),
      required = !strcmp(use->text, "Required"),
      readonly = !strcmp(use->text, "Readonly");
  if (base->kind == TYPE_UNION && (partial || required || readonly)) {
    return frontend_union(f, utility_members(f, use, base->element, NULL),
                          utility_members(f, use, base->result, NULL));
  }
  if ((partial || required || readonly) && base->syntax &&
      base->syntax->kind == N_TYPE_PARAMETER) {
    Type *view = frontend_primitive(f, base->kind);
    *view = *base;
    if (readonly) {
      view->mapped_readonly = use;
    } else {
      view->mapped_presence = use;
    }
    view->element = utility_members(f, use, base->element, NULL);
    return view;
  }
  if ((partial || required || readonly) && base->kind != ZX_OBJECT &&
      base->kind != ZX_ARRAY) {
    return base;
  }
  Type *out = frontend_primitive(f, ZX_OBJECT);
  if (readonly) {
    /* A shallow mapped view retains tuple slots and array element types.
     * Clone declarations so that writes through the original remain legal. */
    *out = *base;
    out->properties = NULL;
    out->readonly_array |= base->kind == ZX_ARRAY;
    out->readonly_number_index |= base->number_index != NULL;
    out->readonly_string_index |= base->kind == ZX_OBJECT && base->element != NULL;
    out->readonly_symbol_index |= base->symbol_index != NULL;
    for (Symbol *p = base->properties; p; p = p->next) {
      Node *decl = source_node(use->source, N_PROPERTY, use->start);
      if (p->declaration) {
        *decl = *p->declaration;
      }
      decl->flags |= F_READONLY;
      property(f, out, p->name, p->type, p->optional)->declaration = decl;
    }
    return out;
  }
  if (!strcmp(use->text, "Pick")) {
    if (keys->syntax && keys->syntax->kind == N_TYPE_PARAMETER && keys->element &&
        base->kind == ZX_OBJECT &&
        check_assignable(keys->element, type_keys(f, base, use, 0), 0)) {
      out->syntax = use;
      return out;
    }
    if (base->syntax &&
        (base->syntax->kind == N_TYPE_PARAMETER ||
         base->syntax->kind == N_TYPE_INTERSECTION) &&
        dependent_keys(use->items->next, base)) {
      out->syntax = use;
      return out;
    }
    if (base->syntax && base->syntax->kind == N_TYPE_PARAMETER) {
      /* The element of a type parameter is its constraint, not a string
       * index signature. Only its declared members can justify other keys. */
      base = base->element;
    }
    if (!pick_keys(f, base, keys, out)) {
      Node *arg = use->items->next;
      source_diagnostic(arg->source, arg->start,
                        "TS2344: Key type does not satisfy the constraint of Pick.");
    }
    return out;
  }
  if (base->kind == ZX_ARRAY && !keys) {
    out->kind = ZX_ARRAY;
    out->readonly_array = base->readonly_array;
  }
  if (!keys || !utility_key(keys, NULL, ZX_STRING)) {
    out->element = base->element;
    out->readonly_string_index = base->readonly_string_index;
    out->present_element = base->present_element;
    if (partial && out->element && !out->present_element) {
      out->present_element = out->element;
      out->element = frontend_union(f, out->element, frontend_undefined(f));
    } else if (required && out->present_element) {
      out->element = out->present_element;
      out->present_element = NULL;
    }
  }
  if (!keys || !utility_key(keys, NULL, ZX_NUMBER)) {
    out->number_index = base->number_index;
    out->readonly_number_index = base->readonly_number_index;
  }
  if (!keys || !utility_key(keys, NULL, TYPE_SYMBOL)) {
    out->symbol_index = base->symbol_index;
    out->readonly_symbol_index = base->readonly_symbol_index;
  }
  for (Symbol *p = base->properties; p; p = p->next) {
    if (keys && utility_key(keys, p->name, ZX_STRING)) {
      continue;
    }
    Type *value = p->type;
    if (required && p->optional) {
      value = check_without(f, value, ZX_VOID);
      if (!value) {
        value = frontend_primitive(f, TYPE_NEVER);
      }
    }
    property(f, out, p->name, value, partial || (p->optional && !required))
        ->declaration = p->declaration;
  }
  return out;
}

static Type *utility_type(Frontend *f, Scope *scope, Node *use) {
  const char *name = use->text;
  int pair = !strcmp(name, "Pick") || !strcmp(name, "Omit") ||
             !strcmp(name, "Extract") || !strcmp(name, "Exclude");
  if (!pair && strcmp(name, "Partial") && strcmp(name, "Required") &&
      strcmp(name, "Readonly") && strcmp(name, "NonNullable") &&
      strcmp(name, "Parameters") && strcmp(name, "ConstructorParameters") &&
      strcmp(name, "ReturnType") && strcmp(name, "InstanceType") &&
      strcmp(name, "Awaited") && strcmp(name, "NoInfer") &&
      strcmp(name, "ThisParameterType")) {
    return NULL;
  }
  Node *args = use->items;
  if (!args || (pair ? !args->next || args->next->next : args->next != NULL)) {
    source_error(use->source, use->start, "TS2314: %s requires %d type argument(s)",
                 name, 1 + pair);
  }
  Type *base = frontend_type(f, scope, args);
  Type *keys = pair ? frontend_type(f, scope, args->next) : NULL;
  /* Inference follows the written parameter pattern. Once arguments have
   * been inferred, NoInfer<T> is checked as T with no additional wrapper. */
  if (!strcmp(name, "NoInfer")) {
    return base;
  }
  if (!strcmp(name, "Awaited")) {
    return frontend_awaited(f, base);
  }
  if (!strcmp(name, "Extract") || !strcmp(name, "Exclude") ||
      !strcmp(name, "Parameters") || !strcmp(name, "ConstructorParameters") ||
      !strcmp(name, "NonNullable") || !strcmp(name, "ReturnType") ||
      !strcmp(name, "InstanceType") || !strcmp(name, "ThisParameterType")) {
    Type *result = utility_select(f, use, base, keys);
    if (result && base->kind == TYPE_UNION && !strcmp(name, "NonNullable") &&
        args->kind == N_TYPE_INDEX && args->a->type && args->a->type->syntax &&
        args->a->type->syntax->kind == N_TYPE_PARAMETER &&
        !check_assignable(base, result, 0)) {
      Type *view = frontend_primitive(f, result->kind);
      *view = *result;
      view->nonnull_generic = 1;
      return view;
    }
    /* Both filters return a subset of the original keys. Preserve their
     * owner when distributing over an open keyof, so a mapped parameter
     * still permits T[K]. Concrete literal keys retain their own syntax. */
    if (result && base->syntax && base->syntax->kind == N_TYPE_KEYOF &&
        (!strcmp(name, "Extract") || !strcmp(name, "Exclude")) &&
        (result->kind == TYPE_UNION || result->kind == ZX_STRING ||
         result->kind == ZX_NUMBER || result->kind == TYPE_SYMBOL)) {
      Type *filtered = frontend_primitive(f, result->kind);
      *filtered = *result;
      filtered->syntax = base->syntax;
      return filtered;
    }
    return result ? result : frontend_primitive(f, TYPE_NEVER);
  }
  return utility_members(f, use, base, keys);
}
