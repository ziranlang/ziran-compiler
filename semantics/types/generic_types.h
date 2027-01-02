/* A union does not break a constraint cycle. Crossing a property, array
 * or function boundary does, as in T extends { next?: T }. */
typedef struct ConstraintPath {
  Type *type;
  const struct ConstraintPath *previous;
} ConstraintPath;

static void check_constraint_path(Frontend *f, Type *type, const ConstraintPath *path) {
  for (; type && type->kind == TYPE_UNION; type = type->element) {
    check_constraint_path(f, type->result, path);
  }
  if (type && type->kind == TYPE_INDEXED && type->syntax &&
      type->syntax->kind == N_TYPE_INDEX) {
    type = type->element;
  }
  if (!type || !type->syntax || type->syntax->kind != N_TYPE_PARAMETER) {
    return;
  }
  if (type->constraint_state == CONSTRAINT_CHECKED) {
    return;
  }
  if (type->constraint_state == CONSTRAINT_ACTIVE) {
    for (; path; path = path->previous) {
      Node *member = path->type->syntax;
      source_diagnostic(member->source, member->annotation->start,
                        "TS2313: Type parameter '%s' has a circular constraint.",
                        member->text);
      path->type->element = frontend_primitive(f, TYPE_UNKNOWN);
      if (path->type == type) {
        break;
      }
    }
    return;
  }
  ConstraintPath current = {type, path};
  type->constraint_state = CONSTRAINT_ACTIVE;
  check_constraint_path(f, type->element, &current);
  type->constraint_state = CONSTRAINT_CHECKED;
}

/* Keep the structural edge for recursive comparisons, and retain the
 * actual arguments so a property read can expand the next layer. */
typedef struct DeferredApplication {
  struct DeferredApplication *next;
  Type *type;
  Scope *scope;
} DeferredApplication;

/* The scope of such an edge, whose owner is the N_TYPE_NAME that applies the type. A
 * comparison of two types has no frontend, but can need the members of the edge. */
typedef struct {
  Scope scope;
  Frontend *frontend;
} DeferredScope;

/* A child reached through a parent member can extend the still incomplete
 * parent. Copy inherited members once the parent shape is complete. */
typedef struct PendingBase {
  struct PendingBase *next;
  Scope *scope;
  Node *decl, *clause;
  Type *child;
} PendingBase;

/* A recursive object can point to the type currently being assembled. Keep
 * applications separate: Pair<A, B> and Pair<B, A> need distinct members. */
typedef struct GenericExpansion {
  struct GenericExpansion *previous;
  Node *declaration, *use;
  Scope *scope;
  Type *result;
  struct PendingConstraint *pending;
  DeferredApplication *deferred;
  PendingBase *children;
  int resolving;
  struct ReturnInference *inferring;
  struct Application **applications; /* Of the outermost expansion: all made in it. */
} GenericExpansion;

/* Both sides of a recursive constraint can still be under construction,
 * e.g. interface B extends A<A<B>>. Compare after its members are present. */
typedef struct PendingConstraint {
  struct PendingConstraint *next;
  Node *param, *arg;
  Type *value, *bound;
} PendingConstraint;

static int satisfies_constraint(Type *value, Type *bound) {
  /* The empty object constraint accepts every non-nullish primitive. */
  if (bound->kind == ZX_OBJECT && !bound->properties && !bound->name &&
      !bound->library_name && !bound->element && !bound->number_index &&
      !bound->symbol_index) {
    if (value->kind == TYPE_UNION) {
      return satisfies_constraint(value->element, bound) &&
             satisfies_constraint(value->result, bound);
    }
    if (value->syntax && value->syntax->kind == N_TYPE_PARAMETER) {
      return value->element && satisfies_constraint(value->element, bound);
    }
    return value->kind != ZX_VOID && value->kind != ZX_NULL &&
           value->kind != TYPE_UNKNOWN;
  }
  return check_assignable(value, bound, 0);
}

static int verify_constraint(Node *param, Node *arg, Type *value, Type *bound) {
  if (satisfies_constraint(value, bound)) {
    return 1;
  }
  if ((arg->kind == N_TYPE_NAME && !strcmp(arg->text, "this")) ||
      !check_missing_properties(arg, value, bound)) {
    source_diagnostic(arg->source, arg->start,
                      "TS2344: Type argument violates the constraint on '%s'.",
                      param->text);
  }
  return 0;
}

static void finish_expansion(Frontend *f, GenericExpansion *current) {
  f->expansions = current->previous;
  for (PendingConstraint *p = current->pending; p; p = p->next) {
    verify_constraint(p->param, p->arg, p->value, p->bound);
  }
}

void frontend_declare_type_parameters(Frontend *f, Scope *scope, Node *n) {
  GenericExpansion bounds = {.previous = f->expansions};
  f->expansions = &bounds;
  for (Node *param = n->type_parameters; param; param = param->next) {
    Symbol *previous = frontend_find(scope, param->text, 1);
    if (previous && previous->scope == scope && previous->declaration == param) {
      continue;
    }
    Type *type = frontend_primitive(f, TYPE_UNKNOWN);
    type->syntax = param;
    type->element = frontend_primitive(f, TYPE_UNKNOWN);
    frontend_declare(f, scope, param->text, param, 1)->type = type;
  }
  /* All names are visible in every constraint, including <T extends U, U>. */
  for (Node *param = n->type_parameters; param; param = param->next) {
    Type *type = frontend_find(scope, param->text, 1)->type;
    type->constraint_state = CONSTRAINT_UNCHECKED;
    if (param->annotation) {
      type->element = frontend_type(f, scope, param->annotation);
    }
  }
  for (Node *param = n->type_parameters; param; param = param->next) {
    check_constraint_path(f, frontend_find(scope, param->text, 1)->type, NULL);
  }
  finish_expansion(f, &bounds);
}

typedef enum {
  TYPE_USE,
  CALL_ARGUMENTS,
  PROBE_ARGUMENTS,
  SHARED_ARGUMENTS
} ArgumentCheck;

/* Bind the complete argument list before evaluating constraints. A bound
 * can refer to the parameter itself or to a later parameter in the list. */
/* A homomorphic constraint maps each union constituent separately. The
 * common keys of a union alone can be empty, losing every checked slot. */
static Type *mapped_constraint(Frontend *f, Scope *scope, Node *param, Type *value) {
  if (value->kind == TYPE_UNION) {
    Type *left = mapped_constraint(f, scope, param, value->element);
    Type *right = mapped_constraint(f, scope, param, value->result);
    return frontend_union(f, left, right);
  }
  Scope *local = frontend_scope(f, scope, param);
  frontend_declare(f, local, param->text, param, 1)->type = value;
  return frontend_type(f, local, copy_type_syntax(f, param->annotation));
}

static int check_type_arguments(Frontend *f, Scope *scope, Node *params, Node *args,
                                ArgumentCheck mode) {
  for (; params && args; params = params->next, args = args->next) {
    if (!params->annotation) {
      continue;
    }
    Type *value = frontend_find(scope, params->text, 1)->type;
    Node *map =
        params->annotation->kind == N_TYPE_OBJECT ? params->annotation->items : NULL;
    int self_map = map && !map->next && (map->flags & F_MAPPED) && !map->d &&
                   map->a->kind == N_TYPE_KEYOF && map->a->a->kind == N_TYPE_NAME &&
                   !strcmp(map->a->a->text, params->text);
    if (self_map && value->kind == TYPE_INDEXED && value->result->syntax &&
        value->result->syntax->kind == N_TYPE_PARAMETER && value->result->element) {
      Type *possible = frontend_indexed(f, value->element, value->result->element);
      if (possible) {
        value = possible;
      }
    }
    Type *bound =
        self_map && value->kind == TYPE_UNION
            ? mapped_constraint(f, scope, params, value)
            : frontend_type(f, scope, copy_type_syntax(f, params->annotation));
    if (mode == PROBE_ARGUMENTS) {
      if (!satisfies_constraint(value, bound)) {
        return 0;
      }
      continue;
    }
    GenericExpansion *outer = f->expansions;
    if (outer && (outer->previous || !outer->declaration)) {
      while (outer->previous) {
        outer = outer->previous;
      }
      PendingConstraint *pending = source_alloc(&f->arena, sizeof *pending);
      *pending = (PendingConstraint){outer->pending, params, args, value, bound};
      outer->pending = pending;
    } else if (!verify_constraint(params, args, value, bound) &&
               mode == CALL_ARGUMENTS) {
      /* A call reports the first failed bound before comparing values. */
      return 0;
    }
  }
  return 1;
}

static int check_type_arity(Node *decl, Node *use, Node *args) {
  size_t required = 0, total = 0, count = 0;
  for (Node *p = decl->type_parameters; p; p = p->next) {
    total++;
    if (!p->a) {
      required = total;
    }
  }
  for (Node *arg = args; arg; arg = arg->next) {
    count++;
  }
  if (count >= required && count <= total) {
    return 1;
  }
  if (!use) {
    return 0;
  }
  if (use->kind == N_CALL) {
    source_diagnostic(args->source, args->start,
                      "TS2558: Expected %zu type arguments, but got %zu.", total,
                      count);
  } else if (total == required) {
    source_diagnostic(use->source, use->start,
                      "TS2314: Generic type '%s' requires %zu type argument(s).",
                      use->text, total);
  } else {
    source_diagnostic(
        use->source, use->start,
        "TS2707: Generic type '%s' requires between %zu and %zu type arguments.",
        use->text, required, total);
  }
  return 0;
}

static void bind_type_argument(Frontend *f, Scope *scope, Node *param, Type *value) {
  if (!value) {
    value = frontend_type(f, scope, copy_type_syntax(f, param->a));
  }
  frontend_declare(f, scope, param->text, param, 1)->type = value;
}

static void inherit_interface(Frontend *, Scope *, Node *, Type *, Node *, Symbol *,
                              int);

/* Global wrapper declarations augment the standard shape. Resolve built-in
 * members without looking up this same interface while it is being built. */
static void augment_wrapper(Frontend *f, Type *shape, const char *name) {
  int kind = !strcmp(name, "Boolean")  ? ZX_BOOLEAN
             : !strcmp(name, "Number") ? ZX_NUMBER
             : !strcmp(name, "String") ? ZX_STRING
                                       : 0;
  if (!kind || shape->kind != ZX_OBJECT) {
    return;
  }
  Type *scalar = frontend_primitive(f, kind);
  static const char *const numeric[] = {"valueOf", "toString", "toFixed", "toPrecision",
                                        "toExponential"};
  size_t count = kind == ZX_STRING   ? sizeof zx_string_api / sizeof *zx_string_api
                 : kind == ZX_NUMBER ? sizeof numeric / sizeof *numeric
                                     : 2;
  for (size_t i = 0; i < count; i++) {
    const char *key = kind == ZX_STRING ? zx_string_api[i].name : numeric[i];
    if (!check_declared_member(shape, key)) {
      Type *member = frontend_primitive_member(f, NULL, scalar, key);
      if (member) {
        property(f, shape, key, member, 0);
      }
    }
  }
  if (kind == ZX_STRING) {
    if (!check_declared_member(shape, "length")) {
      property(f, shape, "length", frontend_primitive(f, ZX_NUMBER), 0);
    }
    if (!shape->number_index) {
      shape->number_index = scalar;
      shape->readonly_number_index = 1;
    }
  }
}

static Type *declaration_body(Frontend *f, Scope *scope, Node *decl, int copy) {
  Node *body = copy ? copy_type_syntax(f, decl->annotation) : decl->annotation;
  if (decl->kind == N_INTERFACE ||
      (decl->kind == N_TYPE && body && (body->flags & F_CLASS))) {
    /* `this` inside a generic interface belongs to this application only. */
    Node *owner = decl;
    if (copy) {
      owner = source_alloc(&f->arena, sizeof *owner);
      *owner = *decl;
      owner->annotation = body;
    }
    scope = frontend_scope(f, scope, owner);
  }
  Type *result = frontend_type(f, scope, body);
  if (decl->kind == N_INTERFACE && !copy && !(decl->flags & (F_NAMESPACE | F_EXPORT)) &&
      scope->parent && !scope->parent->owner && !scope->parent->external_module) {
    augment_wrapper(f, result, decl->text);
  }
  return result;
}

/* Validate the declared direction structurally, leaving the outer shapes
 * unbranded so their own annotation cannot prove the relation. Nested uses
 * can rely on their declared directions, including through recursive edges. */
static void check_variance(Frontend *f, Scope *scope, Node *decl, Type *narrow) {
  for (Node *p = decl->type_parameters; p; p = p->next) {
    unsigned direction = p->flags & (F_VARIANCE_IN | F_VARIANCE_OUT);
    if (direction != F_VARIANCE_IN && direction != F_VARIANCE_OUT) {
      continue;
    }
    Type *sub = frontend_find(scope, p->text, 1)->type;
    if (!sub || !sub->element) {
      continue;
    }
    Scope *wide = frontend_scope(f, scope, decl);
    bind_type_argument(f, wide, p, sub->element);
    Type *broad = declaration_body(f, wide, decl, 1);
    int valid = direction == F_VARIANCE_IN ? check_assignable(broad, narrow, 0)
                                           : check_assignable(narrow, broad, 0);
    if (!valid) {
      source_diagnostic(p->source, p->start,
                        "TS2636: Type parameter '%s' is used inconsistently with its "
                        "variance annotation.",
                        p->text);
    }
  }
}

/* The number of materialized members of a recursive application depends on
 * which properties have already been read. Equal arguments of the same
 * declaration still denote one type, independently of that history. */
typedef struct ArgumentPair {
  Type *left, *right;
  const struct ArgumentPair *previous;
} ArgumentPair;

static int identical_argument(Type *left, Type *right, const ArgumentPair *path);

/* Every alternative of LEFT is one of RIGHT. Each mention of A | B makes a union of its
 * own, and its alternatives can stand in any order. */
static int contained_alternatives(Type *left, Type *right, const ArgumentPair *path) {
  for (Type *part = left;; part = part->element) {
    Type *item = part->kind == TYPE_UNION ? part->result : part;
    Type *other = right;
    while (!identical_argument(item, other->kind == TYPE_UNION ? other->result : other,
                               path)) {
      if (other->kind != TYPE_UNION) {
        return 0;
      }
      other = other->element;
    }
    if (part->kind != TYPE_UNION) {
      return 1;
    }
  }
}

/* A module that is read for its types first and for its values later declares each of
 * its classes in two scopes. Both declarations have the one shape of the class. */
static int same_declaration(const Node *left, const Node *right) {
  return left == right ||
         (left && right && (left->flags & F_TEMPLATE) && (right->flags & F_TEMPLATE) &&
          left->annotation && left->annotation == right->annotation &&
          left->type_parameters == right->type_parameters);
}

static int identical_argument(Type *left, Type *right, const ArgumentPair *path) {
  if (left == right) {
    return 1;
  }
  if (!left || !right || left->kind != right->kind) {
    return 0;
  }
  if (left->kind == ZX_NUMBER || left->kind == ZX_BOOLEAN || left->kind == ZX_STRING ||
      left->kind == ZX_NULL) {
    return !left->syntax && !right->syntax;
  }
  if (left->kind == TYPE_LITERAL && !left->result && !right->result) {
    return left->element->kind == right->element->kind &&
           !strcmp(left->name, right->name);
  }
  for (const ArgumentPair *p = path; p; p = p->previous) {
    if (p->left == left && p->right == right) {
      return 1;
    }
  }
  ArgumentPair current = {left, right, path};
  if (left->syntax && left->syntax == right->syntax &&
      left->syntax->kind == N_TYPE_PARAMETER) {
    return identical_argument(left->element, right->element, &current);
  }
  /* Reassembling a receiver from a prefix and suffix makes a new tuple.
   * Equal fixed slots still denote the same application, including when
   * the interface recursively mentions itself in a method signature. */
  if (left->kind == ZX_ARRAY && left->syntax && right->syntax &&
      left->syntax->kind == N_TYPE_TUPLE && right->syntax->kind == N_TYPE_TUPLE &&
      !left->rest && !right->rest && left->readonly_array == right->readonly_array &&
      left->required == right->required && left->arity == right->arity) {
    Node *a = left->syntax->items, *b = right->syntax->items;
    for (; a && b; a = a->next, b = b->next) {
      if (!a->type || !b->type || !identical_argument(a->type, b->type, &current)) {
        return 0;
      }
    }
    return !a && !b;
  }
  Node *decl = frontend_applied_declaration(left);
  if (!decl || !same_declaration(decl, frontend_applied_declaration(right))) {
    if (left->kind == TYPE_UNION) {
      return contained_alternatives(left, right, &current) &&
             contained_alternatives(right, left, &current);
    }
    return left->kind == ZX_ARRAY && left->element && !left->syntax && !right->syntax &&
           !left->arity && !right->arity &&
           left->readonly_array == right->readonly_array &&
           identical_argument(left->element, right->element, &current);
  }
  for (Node *p = decl->type_parameters; p; p = p->next) {
    Type *a = frontend_applied_argument(left, p);
    Type *b = frontend_applied_argument(right, p);
    if (!a || !b || !identical_argument(a, b, &current)) {
      return 0;
    }
  }
  return 1;
}

int frontend_same_application(Type *left, Type *right) {
  return left->scope && right->scope && identical_argument(left, right, NULL);
}

/* A missing bound or default may be supplied by another declaration. When
 * both are written, compare their resolved types in the shared parameter
 * scope, including the arguments of a generic bound. */
static int same_parameter_type(Frontend *f, Scope *scope, Node *a, Node *b) {
  if (!a || !b || a == b) {
    return 1;
  }
  Type *left = frontend_type(f, scope, a), *right = frontend_type(f, scope, b);
  if (left == right) {
    return 1;
  }
  if (left->kind != right->kind) {
    return 0;
  }
  if (left->scope && right->scope && left->scope->owner == right->scope->owner &&
      left->scope->owner && left->scope->owner->type_parameters) {
    return identical_argument(left, right, NULL);
  }
  return check_assignable(left, right, 0) && check_assignable(right, left, 0);
}

static void check_merged_parameters(Frontend *f, Scope *scope, Node *decl) {
  for (Node *part = decl->c; part; part = part->next) {
    Node *a = decl->type_parameters, *b = part->type_parameters;
    while (a && b && !strcmp(a->text, b->text) &&
           same_parameter_type(f, scope, a->annotation, b->annotation) &&
           same_parameter_type(f, scope, a->a, b->a)) {
      a = a->next;
      b = b->next;
    }
    while (!b && a && a->a) {
      a = a->next;
    }
    if (!a && !b) {
      continue;
    }
    const char *short_name = strrchr(decl->text, '.');
    for (Node *site = decl->c; site; site = site->next) {
      source_diagnostic(
          site->source, site->start,
          "TS2428: All declarations of '%s' must have identical type parameters.",
          short_name ? short_name + 1 : decl->text);
    }
    return;
  }
}

static int same_type_arguments(GenericExpansion *expansion, Node *args) {
  Node *previous = expansion->use->items;
  for (Node *p = expansion->declaration->type_parameters; p; p = p->next) {
    if (!args) {
      return !previous; /* Both uses omitted the remaining defaults. */
    }
    Symbol *bound = frontend_find(expansion->scope, p->text, 1);
    if (!bound || bound->scope != expansion->scope ||
        !identical_argument(bound->type, args->type, NULL)) {
      return 0;
    }
    args = args->next;
    if (previous) {
      previous = previous->next;
    }
  }
  return !args;
}

static int direct_alias(Type *, Type *);

/* Re-entering the same use site is finite when a conditional alias peels
 * a tuple. Compare against the prior actual arguments before deferring it. */
static int consumes_tuple(Node *prior, Node *next) {
  for (; prior && next; prior = prior->next, next = next->next) {
    Type *a = prior->type, *b = next->type;
    if (a && b && a->kind == ZX_ARRAY && b->kind == ZX_ARRAY && !a->rest && !b->rest &&
        a->syntax && a->syntax->kind == N_TYPE_TUPLE && b->syntax &&
        b->syntax->kind == N_TYPE_TUPLE && b->arity < a->arity) {
      return 1;
    }
  }
  return 0;
}

/* A generic type that was applied to ARGUMENTS without an error. A program can call one
 * generic function thousands of times, and each use would copy the declaration. */
typedef struct Application {
  struct Application *next;
  Symbol *symbol;
  Type *result, **arguments;
  size_t count;
} Application;

enum { APPLICATION_BUCKETS = 4096, INNER_BUCKETS = 64 };

/* Every mention of string or number makes a type of its own that holds only a kind. */
static int plain_argument(const Type *t) {
  return (t->kind == ZX_STRING || t->kind == ZX_NUMBER || t->kind == ZX_BOOLEAN ||
          t->kind == ZX_VOID || t->kind == ZX_NULL || t->kind == TYPE_ANY) &&
         !t->numeric_view && !t->optional && !t->written_value && !t->nonnull_generic &&
         !t->name && !t->library_name && !t->element && !t->result && !t->syntax &&
         !t->conditional && !t->properties && !t->scope;
}

/* The place of this use among the finished ones, or NULL if it has to be made anew. A
 * type can be shared only once all declarations are known and none is being made. */
static Application **application_place(Frontend *f, Symbol *s, Node *args) {
  if (!f->checking) {
    return NULL;
  }
  /* Inside an expansion, and while a declaration is resolved, a type can refer to one
   * that is not complete yet. Only the outermost expansion of this same step may see
   * such a type again. */
  GenericExpansion *outermost = NULL;
  for (GenericExpansion *p = f->expansions; p; p = p->previous) {
    if (p->resolving == f->resolving && p->inferring == f->inferring_returns) {
      outermost = p;
    }
  }
  if (!outermost && (f->resolving || f->expansions || f->inferring_returns)) {
    return NULL;
  }
  uintptr_t hash = (uintptr_t)s >> 4;
  for (Node *arg = args; arg; arg = arg->next) {
    int parameter =
        arg->type && arg->type->syntax && arg->type->syntax->kind == N_TYPE_PARAMETER;
    if (!arg->type || (arg->type->kind == TYPE_UNKNOWN && !parameter && !outermost)) {
      return NULL;
    }
    hash = hash * 31 + (plain_argument(arg->type) ? (uintptr_t)arg->type->kind
                                                  : (uintptr_t)arg->type >> 4);
  }
  if (outermost) {
    if (!outermost->applications) {
      outermost->applications =
          source_alloc(&f->arena, INNER_BUCKETS * sizeof *outermost->applications);
    }
    return &outermost->applications[(hash ^ hash >> 12) % INNER_BUCKETS];
  }
  if (!f->applications) {
    f->applications =
        source_alloc(&f->arena, APPLICATION_BUCKETS * sizeof *f->applications);
  }
  return &f->applications[(hash ^ hash >> 12) % APPLICATION_BUCKETS];
}

static Type *finished_application(Application *at, Symbol *s, Node *args) {
  for (; at; at = at->next) {
    size_t i = 0;
    Node *arg = args;
    for (; at->symbol == s && arg && i < at->count; arg = arg->next, i++) {
      Type *a = at->arguments[i], *b = arg->type;
      if (a != b && (a->kind != b->kind || !plain_argument(a) || !plain_argument(b))) {
        break;
      }
    }
    if (at->symbol == s && !arg && i == at->count) {
      return at->result;
    }
  }
  return NULL;
}

static Type *instantiate_alias(Frontend *, Scope *, Symbol *, Node *);

/* The application that TYPE stands for while it has no members yet. */
static Node *deferred_use(const Type *type) {
  Node *use = type && type->scope ? type->scope->owner : NULL;
  return use && use->kind == N_TYPE_NAME ? use : NULL;
}

Type *frontend_instantiate_alias(Frontend *f, Scope *scope, Symbol *s, Node *use) {
  /* Nested uses such as Box<Box<T>> are finite. Resolve their arguments
   * before guarding expansion of the bounds, defaults and alias body. */
  size_t count = 0;
  for (Node *arg = use->items; arg; arg = arg->next, count++) {
    frontend_type(f, scope, arg);
  }
  Application **place = application_place(f, s, use->items);
  Type *result = place ? finished_application(*place, s, use->items) : NULL;
  if (result && (f->expanding != use || !deferred_use(result))) {
    f->expanding = NULL;
    return result;
  }
  Type *deferred = result;
  size_t errors = f->arena.diagnostic_count;
  result = instantiate_alias(f, scope, s, use);
  if (deferred) {
    *deferred = *result;
    return deferred;
  }
  if (place && errors == f->arena.diagnostic_count) {
    Application *made = source_alloc(&f->arena, sizeof *made);
    *made = (Application){*place, s, result,
                          source_alloc(&f->arena, (count + 1) * sizeof(Type *)), count};
    count = 0;
    for (Node *arg = use->items; arg; arg = arg->next) {
      made->arguments[count++] = arg->type;
    }
    *place = made;
  }
  return result;
}

/* Keeps an application with what its expansion needs. */
static Scope *deferred_scope(Frontend *f, Scope *scope, Symbol *s, Node *use) {
  DeferredScope *own = source_alloc(&f->arena, sizeof *own);
  use->symbol = s;
  *own = (DeferredScope){.scope = *frontend_scope(f, scope, use), .frontend = f};
  return &own->scope;
}

/* Whether an application of DECL gets its members only when something reads them. The
 * collections and streams of Java name each other in most of their methods, so that one
 * mention of a list would expand all of them, again for each element type. */
static int expands_later(const Node *decl) {
  const char *path = decl->source ? decl->source->path : NULL;
  const char *extension = path ? strrchr(path, '.') : NULL;
  return extension && !strcmp(extension, ".java") &&
         (decl->kind == N_INTERFACE || (decl->kind == N_TYPE && decl->annotation &&
                                        (decl->annotation->flags & F_CLASS)));
}

static Type *instantiate_alias(Frontend *f, Scope *scope, Symbol *s, Node *use) {
  Node *decl = s->declaration;
  if (!check_type_arity(decl, use, use->items)) {
    return frontend_primitive(f, TYPE_ANY);
  }
  /* Resolve primitive leaves before the recursive expansion guard. A
   * homomorphic alias maps each constituent of its source independently. */
  Node *body = decl->annotation;
  Node *map = body && body->kind == N_TYPE_OBJECT ? body->items : NULL;
  if (map && (map->flags & F_MAPPED) && !map->next && !map->d &&
      map->a->kind == N_TYPE_KEYOF && map->a->a->kind == N_TYPE_NAME &&
      decl->type_parameters && !decl->type_parameters->annotation && use->items &&
      !strcmp(map->a->a->text, decl->type_parameters->text)) {
    Type *input = use->items->type;
    if (input->kind == TYPE_UNION) {
      Node *left = copy_type_syntax(f, use), *right = copy_type_syntax(f, use);
      left->items->type = input->element;
      right->items->type = input->result;
      Type *a = frontend_instantiate_alias(f, scope, s, left);
      Type *b = frontend_instantiate_alias(f, scope, s, right);
      return frontend_union(f, a, b);
    }
    if ((input->kind == TYPE_LITERAL || input->kind == ZX_STRING ||
         input->kind == ZX_NUMBER || input->kind == ZX_BOOLEAN ||
         input->kind == ZX_VOID || input->kind == ZX_NULL ||
         input->kind == TYPE_SYMBOL || input->kind == TYPE_BIGINT)) {
      /* Primitive leaves still have to satisfy later type parameters. */
      for (Node *p = decl->type_parameters->next; p; p = p->next) {
        if (p->annotation) {
          Scope *local = frontend_scope(f, s->scope, decl);
          Node *arg = use->items;
          for (Node *q = decl->type_parameters; q; q = q->next) {
            bind_type_argument(f, local, q, arg ? arg->type : NULL);
            if (arg) {
              arg = arg->next;
            }
          }
          check_type_arguments(f, local, decl->type_parameters, use->items, TYPE_USE);
          break;
        }
      }
      return input;
    }
  }
  GenericExpansion *growing = NULL;
  int descending = -1;
  for (GenericExpansion *p = f->expansions; p; p = p->previous) {
    if (p->declaration != decl) {
      continue;
    }
    if (same_type_arguments(p, use->items)) {
      /* An array mapping materializes its slots eagerly. Re-entering the
       * same mapping for a slot without consuming input cannot terminate. */
      if (map && (map->flags & F_MAPPED) && !map->d && map->a->kind == N_TYPE_KEYOF &&
          map->annotation && map->annotation->source == use->source &&
          map->annotation->start == use->start && use->items &&
          use->items->type->kind == ZX_ARRAY) {
        source_diagnostic(
            p->use->source, p->use->start,
            "TS2589: Type instantiation is excessively deep and possibly infinite.");
        return frontend_primitive(f, TYPE_ANY);
      }
      if (!p->result) {
        /* The arguments tell a substitution which type this will be. */
        p->result = frontend_primitive(f, TYPE_UNKNOWN);
        p->result->scope = p->scope;
      }
      return p->result;
    }
    /* A method can return this class or interface with a fresh type variable at each
     * site. Materializing all permutations of these sites grows factorially.
     * Retain the arguments on a deferred edge instead. A finite permutation
     * of the enclosing parameters (Pair<B,A>) still gets its own members. */
    int fresh = 0;
    if (decl->kind == N_INTERFACE || (decl->kind == N_TYPE && decl->annotation &&
                                      (decl->annotation->flags & F_CLASS))) {
      for (Scope *at = scope; at && at != p->scope; at = at->parent) {
        Node *owner = at->owner;
        if (owner && owner->type_parameters &&
            (owner->kind == N_TYPE_FUNCTION || owner->kind == N_FUNCTION)) {
          fresh = 1;
          break;
        }
      }
    }
    if (descending < 0) {
      descending = 0;
      /* A recursive path can advance into an existing member of its input.
       * Compare with the nearest use, but still check all ancestors for cycles. */
      Type *parent = p->use->items ? p->use->items->type : NULL;
      if (!fresh && parent && use->items && body && body->kind == N_TYPE_CONDITIONAL) {
        for (Symbol *field = parent->properties; field; field = field->next) {
          if (field->type == use->items->type && field->type != parent) {
            descending = 1;
            break;
          }
        }
      }
    }
    if (!growing && !descending &&
        (fresh || (p->use->source == use->source && p->use->start == use->start)) &&
        !consumes_tuple(p->use->items, use->items)) {
      growing = p;
    }
  }
  if (growing) {
    /* Nest<Nest<T>> reaches the same member with a different argument on
     * every step. A finite access only needs to expand the steps it reads. */
    DeferredApplication *edge = source_alloc(&f->arena, sizeof *edge);
    edge->scope = deferred_scope(f, scope, s, use);
    edge->type = frontend_primitive(f, TYPE_UNKNOWN);
    edge->type->scope = edge->scope;
    edge->next = growing->deferred;
    growing->deferred = edge;
    return edge->type;
  }
  if (f->expanding != use && expands_later(decl)) {
    Type *later = frontend_primitive(f, ZX_OBJECT);
    later->syntax = decl->kind == N_INTERFACE ? decl : decl->annotation;
    later->scope = deferred_scope(f, scope, s, use);
    return later;
  }
  f->expanding = NULL;
  Scope *parent = (decl->flags & F_NAMESPACE) && decl->annotation->scope
                      ? decl->annotation->scope
                      : s->scope;
  Scope *local = frontend_scope(f, parent, decl);
  GenericExpansion current = {.previous = f->expansions,
                              .declaration = decl,
                              .use = use,
                              .scope = local,
                              .resolving = f->resolving,
                              .inferring = f->inferring_returns};
  f->expansions = &current;
  Node *arg = use->items;
  for (Node *param = decl->type_parameters; param; param = param->next) {
    bind_type_argument(f, local, param, arg ? arg->type : NULL);
    if (arg) {
      arg = arg->next;
    }
  }
  Type *result = declaration_body(f, local, decl, 1);
  if (decl->kind == N_INTERFACE && (result->kind != ZX_FUNCTION || !result->syntax)) {
    result->syntax = decl;
  }
  if (decl->a && (decl->kind == N_INTERFACE || (decl->flags & F_TEMPLATE))) {
    inherit_interface(f, local, decl, result, copy_type_syntax(f, decl->a),
                      result->properties, 0);
  }
  if (decl->kind == N_INTERFACE ||
      (decl->annotation && decl->annotation->kind == N_TYPE_OBJECT)) {
    result->scope = local;
  }
  if (current.result) {
    if (direct_alias(result, current.result)) {
      source_error(decl->source, decl->start, "TS2456: circular type alias %s",
                   s->name);
    }
    *current.result = *result;
    result = current.result;
    /* Recursive edges in exported signatures need the applied arguments. */
    result->scope = local;
  }
  current.result = result;
  for (PendingBase *p = current.children; p; p = p->next) {
    inherit_interface(f, p->scope, p->decl, p->child, p->clause, p->child->properties,
                      0);
  }
  check_type_arguments(f, local, decl->type_parameters, use->items, TYPE_USE);
  for (DeferredApplication *edge = current.deferred; edge; edge = edge->next) {
    if (direct_alias(result, edge->type)) {
      source_error(decl->source, decl->start, "TS2456: circular type alias %s",
                   s->name);
    }
    *edge->type = *result;
    edge->type->scope = edge->scope;
  }
  finish_expansion(f, &current);
  return result;
}

Type *frontend_expand_application(Frontend *f, Type *type) {
  Node *use = deferred_use(type);
  if (use) {
    f->expanding = use;
    Type *expanded =
        frontend_instantiate_alias(f, type->scope->parent, use->symbol, use);
    *type = *expanded;
  }
  return type;
}

Type *frontend_expanded(Type *type) {
  if (!deferred_use(type)) {
    return type;
  }
  /* This is no step of an expansion that may be in progress. */
  Frontend *f = ((DeferredScope *)type->scope)->frontend;
  GenericExpansion *outer = f->expansions;
  f->expansions = NULL;
  frontend_expand_application(f, type);
  f->expansions = outer;
  return type;
}

/* Matching a recursive structure can revisit the same alias and value
 * before reaching the field that provides the inference candidate. */
typedef struct InferencePath {
  Node *declaration;
  Type *value;
  const struct InferencePath *previous;
} InferencePath;

/* A fixed alternative consumes the source members that already match it.
 * Infer T from the remainder of T | null or T | "failure", rather than
 * putting that fixed alternative back into T. */
static Type *inference_remainder(Frontend *f, Type *value, Type *fixed) {
  if (value->kind == TYPE_UNION) {
    return frontend_union(f, inference_remainder(f, value->element, fixed),
                          inference_remainder(f, value->result, fixed));
  }
  return check_assignable(value, fixed, 0) ? NULL : value;
}

/* A variadic callback supplies a tuple of parameter types, including the
 * optional suffix. A homogeneous rest array remains open at the end. */
Type *frontend_parameter_tuple(Frontend *f, Node *pattern, Type *fn, size_t start) {
  Node *tuple = source_node(pattern->source, N_TYPE_TUPLE, pattern->start);
  Node **tail = &tuple->items;
  for (size_t i = start; i < fn->arity; i++) {
    int rest = fn->rest && i + 1 + fn->rest_tail == fn->arity;
    int optional = !rest && i >= fn->required && i + fn->rest_tail < fn->arity;
    Node *slot =
        source_node(pattern->source, rest || optional ? N_TYPE_TUPLE_ITEM : N_TYPE_NAME,
                    pattern->start);
    slot->type = fn->parameters[i];
    if (rest || optional) {
      slot->flags |= rest ? F_REST : F_OPTIONAL;
    }
    *tail = slot;
    tail = &slot->next;
  }
  return frontend_type(f, NULL, tuple);
}

static void expand_tuple_parameters(Frontend *f, Type *fn, size_t prefix, Type *tuple) {
  size_t count = prefix + tuple->arity;
  Type **parameters = source_alloc(&f->arena, count * sizeof *parameters);
  for (size_t i = 0; i < prefix; i++) {
    parameters[i] = fn->parameters[i];
  }
  /* Resolved tuple slots are already in call order. Avoid searching the
   * numeric property list for each position. A derived type can share
   * syntax while supplying its own properties, so check the owner. */
  Node *slot =
      tuple->syntax && tuple->syntax->type == tuple ? tuple->syntax->items : NULL;
  for (size_t i = 0; i < tuple->arity; i++) {
    parameters[prefix + i] =
        slot && slot->type ? slot->type : frontend_index_type(f, tuple, i);
    if (slot) {
      slot = slot->next;
    }
  }
  fn->parameters = parameters;
  fn->arity = count;
  if (tuple->required || fn->required > prefix) {
    fn->required = prefix + tuple->required;
  }
  fn->rest = tuple->rest;
  fn->rest_tail = tuple->rest_tail;
}

/* A fresh literal contributes all matching property values. A computed key
 * alone does not describe the literal's named or numeric properties. */
static Type *infer_index_value(Frontend *f, Type *value, const char *key) {
  int numbers = !strcmp(key, "number"), strings = !strcmp(key, "string");
  if (!numbers && !strings) {
    return !strcmp(key, "symbol") ? value->symbol_index : NULL;
  }
  if (!value->syntax || value->syntax->kind != N_OBJECT) {
    return numbers && value->number_index ? value->number_index : value->element;
  }
  Type *result = NULL;
  for (Node *entry = value->syntax->items; entry; entry = entry->next) {
    if (!entry->a || (entry->flags & F_SPREAD)) {
      continue;
    }
    Type *computed = entry->b ? entry->b->type : NULL;
    if (computed && computed->kind == TYPE_SYMBOL) {
      continue;
    }
    if (strings || (computed && frontend_kind(computed) == ZX_NUMBER) ||
        (entry->text && frontend_numeric_member_name(entry->text))) {
      result = frontend_union(f, result, entry->a->type);
    }
  }
  return result;
}

/* Keep slot flags without linking the captured tuple to the suffix. */
static Type *tuple_range(Frontend *f, Type *value, Node *rest, size_t prefix,
                         size_t end) {
  Node *tuple = source_node(rest->source, N_TYPE_TUPLE, rest->start);
  Node **tail = &tuple->items;
  size_t i = 0;
  for (Node *p = value->syntax->items; p && i < end; p = p->next, i++) {
    if (i >= prefix) {
      *tail = source_node(rest->source, p->kind, p->start);
      **tail = *p;
      tail = &(*tail)->next;
    }
  }
  *tail = NULL;
  return frontend_type(f, NULL, tuple);
}

static Type *tuple_middle(Frontend *f, Type *value, Node *rest, size_t prefix) {
  if (!value->syntax || value->syntax->kind != N_TYPE_TUPLE) {
    return value;
  }
  size_t suffix = 0;
  for (Node *p = rest->next; p; p = p->next) {
    suffix++;
  }
  if (suffix > value->arity) {
    suffix = value->arity;
  }
  return tuple_range(f, value, rest, prefix, value->arity - suffix);
}

static int bare_parameter(const Node *type, const char *name) {
  return type && type->kind == N_TYPE_NAME && !type->items && !strcmp(type->text, name);
}

/* Matching the known constituent of an intersection leaves only the other
 * constituent to infer. Anonymous structural compatibility alone is not
 * identity: an object literal can supply additional properties. */
static int same_constituent(Type *a, Type *b) {
  if (!a || !b || a->kind != b->kind) {
    return 0;
  }
  if (a->kind == ZX_ARRAY && !a->syntax && !b->syntax && !a->properties &&
      !b->properties && a->readonly_array == b->readonly_array &&
      a->numeric_view == b->numeric_view) {
    return identical_argument(a->element, b->element, NULL);
  }
  return a->kind == ZX_OBJECT && identical_argument(a, b, NULL);
}

/* Context-dependent functions do not fix a type variable ahead of an
 * independent argument. A conditional is dependent if either arm is. */
static int needs_callback_context(Node *arg) {
  if (arg->kind == N_CONDITIONAL) {
    return needs_callback_context(arg->b) || needs_callback_context(arg->c);
  }
  if (arg->kind == N_FUNCTION && !arg->type_parameters) {
    for (Node *p = arg->items; p; p = p->next) {
      if (!p->annotation && !p->b) {
        return 1;
      }
    }
  }
  return 0;
}

static int signature_variable(Type *fn, Type *candidate) {
  if (fn->kind != ZX_FUNCTION || !fn->syntax || !candidate || !candidate->syntax) {
    return 0;
  }
  for (Node *p = fn->syntax->type_parameters; p; p = p->next) {
    if (p == candidate->syntax) {
      return 1;
    }
  }
  return 0;
}

/* A returned callback parameter has the type supplied by its context.
 * The binding must already have an independent candidate in this call.
 * Unresolved inputs and a callback's own binders are not outer candidates. */
static Type *callback_result(Scope *local, Node *pattern, Type *fn) {
  Type *result = fn->result;
  if (!result || result->kind != TYPE_UNKNOWN ||
      (result->syntax && !signature_variable(fn, result))) {
    return result;
  }
  size_t i = 0;
  for (Node *p = pattern->items; p && i < fn->arity; p = p->next, i++) {
    if (fn->parameters[i] != result) {
      continue;
    }
    Node *input = p->annotation;
    if (input && input->kind == N_TYPE_NAME && !input->items && local) {
      Symbol *fixed = frontend_find(local, input->text, 1);
      if (fixed && fixed->scope == local) {
        return fixed->type;
      }
    }
    return NULL;
  }
  return signature_variable(fn, result) ? NULL : result;
}

static Type *record_values(Frontend *f, Type *value) {
  Type *values = value->element;
  for (Symbol *p = value->properties; p; p = p->next) {
    values = frontend_union(f, values, p->type);
  }
  return values;
}

/* A const inference site can retain a literal returned directly or by a
 * single return statement. Never narrow a declared return signature. */
static Type *callback_literal(Frontend *f, Node *fn) {
  if (!fn || fn->kind != N_FUNCTION || fn->annotation ||
      (fn->flags & (F_ASYNC | F_GENERATOR))) {
    return NULL;
  }
  Node *body = fn->a;
  if (body && body->kind == N_BLOCK && body->items && !body->items->next &&
      body->items->kind == N_RETURN) {
    body = body->items->a;
  }
  return body && (body->kind == N_STRING || body->kind == N_NUMBER ||
                  body->kind == N_BOOL)
             ? infer_constant(f, fn->scope, body)
             : NULL;
}

static Node *literal_field(Node *object, const char *name) {
  if (object && object->kind == N_OBJECT) {
    for (Node *field = object->items; field; field = field->next) {
      if (field->text && !field->b && !strcmp(field->text, name)) {
        return field->a;
      }
    }
  }
  return NULL;
}

static Type *infer_argument_path(Frontend *f, Scope *scope, Node *pattern,
                                 const char *param, Type *value,
                                 const InferencePath *path) {
  if (!pattern || !value) {
    return NULL;
  }
  if (pattern->kind == N_TYPE_INHERITED_PARAMETER && pattern->a->annotation) {
    /* An implicit constructor inherits a parameter written in the base's
     * type variables. Infer those first, then match each candidate against
     * its corresponding type argument in the derived extends clause. */
    Type *base = frontend_infer(f, scope, pattern->a);
    for (size_t i = pattern->b ? (size_t)pattern->b->number : 0; i && base; i--) {
      base = base->next;
    }
    Node *decl = base && base->constructor ? base->syntax : NULL;
    if (!decl || !decl->type_parameters) {
      return NULL;
    }
    for (const InferencePath *p = path; p; p = p->previous) {
      if (p->declaration == decl && p->value == value) {
        return NULL;
      }
    }
    InferencePath current = {decl, value, path};
    Node *input = decl->items;
    for (size_t i = (size_t)pattern->number; i && input; i--) {
      input = input->next;
    }
    Node *arg = pattern->a->annotation;
    for (Node *formal = decl->type_parameters; input && formal && arg;
         formal = formal->next, arg = arg->next) {
      Type *part = infer_argument_path(f, decl->scope, input->annotation, formal->text,
                                       value, &current);
      Type *candidate = infer_argument_path(f, scope, arg, param, part, &current);
      if (candidate) {
        return candidate;
      }
    }
    return NULL;
  }
  if (pattern->kind == N_TYPE_NAME && pattern->items &&
      !strcmp(pattern->text, "Readonly")) {
    Symbol *alias = frontend_find(scope, pattern->text, 1);
    if (!alias || alias->scope == f->library || alias->scope == f->builtins) {
      return infer_argument_path(f, scope, pattern->items, param, value, path);
    }
  }
  if (pattern->kind == N_TYPE_TEMPLATE && value->kind == TYPE_LITERAL &&
      value->element->kind == ZX_STRING) {
    const char *capture = NULL;
    size_t length = 0;
    if (check_template_shape(pattern, value->name, param, &capture, &length) &&
        capture) {
      return frontend_literal(
          f, &(Node){.text = source_text(&f->arena, capture, length)}, ZX_STRING);
    }
  }
  if (pattern->kind == N_TYPE_INFER && !strcmp(pattern->text, param)) {
    return value;
  }
  if (pattern->kind == N_TYPE_INTERSECTION) {
    Node *fixed = bare_parameter(pattern->a, param)   ? pattern->b
                  : bare_parameter(pattern->b, param) ? pattern->a
                                                      : NULL;
    if (fixed && fixed->type) {
      if (same_constituent(fixed->type, value)) {
        return NULL;
      }
      Node *source = value->syntax;
      if (source && source->kind == N_TYPE_INTERSECTION) {
        if (same_constituent(fixed->type, source->a->type)) {
          return source->b->type;
        }
        if (same_constituent(fixed->type, source->b->type)) {
          return source->a->type;
        }
      }
    }
    /* An argument must satisfy every constituent, so each one can supply
     * candidates. Check the combined parameter after instantiation. */
    Type *candidate = infer_argument_path(f, scope, pattern->a, param, value, path);
    return candidate ? candidate
                     : infer_argument_path(f, scope, pattern->b, param, value, path);
  }
  if (pattern->kind == N_TYPE_UNION) {
    // A structured alternative such as () => T provides more information
    // than matching the entire initializer against a bare T.
    Node *first = pattern->a, *second = pattern->b;
    if (first->kind == N_TYPE_NAME && !strcmp(first->text, param)) {
      first = pattern->b;
      second = pattern->a;
    }
    Type *candidate = infer_argument_path(f, scope, first, param, value, path);
    if (!candidate && value->kind == TYPE_UNION && second->kind == N_TYPE_NAME &&
        !strcmp(second->text, param) && !second->items &&
        (first->kind == N_TYPE_LITERAL ||
         (first->kind == N_TYPE_NAME && !first->items && strcmp(first->text, param)))) {
      Type *remaining = inference_remainder(f, value, frontend_type(f, scope, first));
      if (remaining) {
        value = remaining;
      }
    }
    return candidate ? candidate
                     : infer_argument_path(f, scope, second, param, value, path);
  }
  /* A bare variable captures the whole union. Structured patterns instead
   * collect candidates from the alternatives they can actually match. */
  if (value->kind == TYPE_UNION &&
      (pattern->kind == N_TYPE_OBJECT || pattern->kind == N_TYPE_FUNCTION)) {
    Type *a = infer_argument_path(f, scope, pattern, param, value->element, path);
    Type *b = infer_argument_path(f, scope, pattern, param, value->result, path);
    return frontend_union(f, a, b);
  }
  /* Infer the selected subset from a Pick argument. Invalid candidates
   * fall back to the bound so excess keys are reported at their source. */
  if (pattern->kind == N_TYPE_NAME && !strcmp(pattern->text, "Pick") &&
      pattern->items && pattern->items->next &&
      bare_parameter(pattern->items->next, param) && value->kind == ZX_OBJECT) {
    Symbol *pick = frontend_find(scope, pattern->text, 1);
    if (!pick || pick->scope == f->library || pick->scope == f->builtins) {
      Type *base = frontend_type(f, scope, copy_type_syntax(f, pattern->items));
      Type *keys = type_keys(f, value, pattern, 0);
      Type *bound = type_keys(f, base, pattern, 0);
      return check_assignable(keys, bound, 0) ? keys : bound;
    }
  }
  /* Record<K,V> is a mapped type. Its keys and property values provide
   * separate candidates, including when the argument is itself a Record. */
  if (pattern->kind == N_TYPE_NAME && pattern->items && pattern->items->next &&
      !strcmp(pattern->text, "Record") && value->kind == ZX_OBJECT) {
    Symbol *record = frontend_find(scope, pattern->text, 1);
    if (!record || record->scope == f->library || record->scope == f->builtins) {
      if (bare_parameter(pattern->items, param)) {
        return type_keys(f, value, pattern, 0);
      }
      if (bare_parameter(pattern->items->next, param)) {
        return record_values(f, value);
      }
    }
  }
  if (pattern->kind == N_TYPE_NAME && pattern->items &&
      !strcmp(pattern->text, "Iterable")) {
    Type *item = frontend_iteration_element(f, value);
    return infer_argument_path(f, scope, pattern->items, param, item, path);
  }
  if (pattern->kind == N_TYPE_TUPLE && value->kind == ZX_ARRAY) {
    size_t index = 0;
    for (Node *item = pattern->items; item; item = item->next) {
      int rest = item->kind == N_TYPE_TUPLE_ITEM && (item->flags & F_REST);
      Type *part = rest ? tuple_middle(f, value, item, index)
                        : frontend_index_type(f, value, index);
      Node *inner = item->kind == N_TYPE_TUPLE_ITEM ? item->a : item;
      Type *candidate = infer_argument_path(f, scope, inner, param, part, path);
      index += rest && part != value ? part->arity : 1;
      if (candidate) {
        return candidate;
      }
    }
    return NULL;
  }
  if (pattern->kind == N_TYPE_FUNCTION && value->kind == ZX_FUNCTION) {
    /* Inference uses the last public signature of an overloaded callback.
     * The complete overload set is checked against the inferred type later. */
    while (value->next) {
      value = value->next;
    }
    /* In a type guard signature the candidate comes from the asserted
     * type. Its runtime boolean result contains no generic information. */
    int guard = pattern->a && pattern->a->kind == N_TYPE_PREDICATE;
    Type *candidate =
        infer_argument_path(f, scope, guard ? pattern->a->a : pattern->a, param,
                            guard ? value->predicate : value->result, path);
    size_t index = 0;
    for (Node *p = pattern->items; p && !candidate; p = p->next) {
      if (p->a && p->a->kind == N_NAME && !strcmp(p->a->text, "this")) {
        candidate =
            infer_argument_path(f, scope, p->annotation, param, value->receiver, path);
      } else if ((p->flags & F_REST) && p->annotation &&
                 (p->annotation->kind == N_TYPE_NAME ||
                  p->annotation->kind == N_TYPE_INFER) &&
                 !strcmp(p->annotation->text, param)) {
        candidate = frontend_parameter_tuple(f, p, value, index);
      } else if ((p->flags & F_REST) && p->annotation &&
                 p->annotation->kind == N_TYPE_TUPLE) {
        /* Multiple variadic slots require an implied split point. Leave
         * inference to the other arguments when there is none. */
        int variadic = 0;
        for (Node *slot = p->annotation->items; slot; slot = slot->next) {
          if ((slot->flags & F_REST) && ++variadic > 1) {
            return NULL;
          }
        }
        candidate =
            infer_argument_path(f, scope, p->annotation, param,
                                frontend_parameter_tuple(f, p, value, index), path);
      } else if (index < value->arity) {
        candidate = infer_argument_path(f, scope, p->annotation, param,
                                        value->parameters[index++], path);
      }
    }
    return candidate;
  }
  if (pattern->kind == N_TYPE_NAME && value->kind == TYPE_PROMISE &&
      (!strcmp(pattern->text, "Promise") || !strcmp(pattern->text, "PromiseLike"))) {
    return infer_argument_path(f, scope, pattern->items, param, value->element, path);
  }
  // An array union, including arrays from distinct JSON records, contributes
  // the element types of every alternative to the callback signature.
  if (pattern->kind == N_TYPE_ARRAY ||
      (pattern->kind == N_TYPE_NAME && pattern->items &&
       (!strcmp(pattern->text, "Array") || !strcmp(pattern->text, "ReadonlyArray")))) {
    return infer_argument_path(
        f, scope, pattern->kind == N_TYPE_ARRAY ? pattern->a : pattern->items, param,
        frontend_element(f, value), path);
  }
  /* Reverse { [P in keyof T]: Wrapper<T[P]> } one slot at a time. The
   * wrapper's ordinary inference handles aliases and structural matches. */
  if (pattern->kind == N_TYPE_OBJECT && pattern->items &&
      (pattern->items->flags & F_MAPPED) && !pattern->items->next &&
      (value->kind == ZX_ARRAY || value->kind == ZX_OBJECT)) {
    Node *prop = pattern->items, *wrapper = prop->annotation;
    if (!prop->d && prop->a->kind == N_TYPE_NAME && value->kind == ZX_OBJECT) {
      if (bare_parameter(prop->a, param)) {
        return type_keys(f, value, pattern, 0);
      }
      if (bare_parameter(wrapper, param)) {
        return record_values(f, value);
      }
    }
    /* A producer inside each mapped object fixes T[K] before sibling
     * callbacks consume it. Infer each key independently. */
    if (!prop->d && prop->a->kind == N_TYPE_KEYOF &&
        bare_parameter(prop->a->a, param) && wrapper &&
        wrapper->kind == N_TYPE_OBJECT && value->kind == ZX_OBJECT) {
      for (Node *field = wrapper->items; field; field = field->next) {
        Node *fn = field->annotation;
        Node *result = fn && fn->kind == N_TYPE_FUNCTION ? fn->a : NULL;
        if (!field->text || !result || result->kind != N_TYPE_INDEX ||
            !bare_parameter(result->a, param) ||
            !bare_parameter(result->b, prop->text)) {
          continue;
        }
        int keep_literals = 0;
        for (Node *parameter = scope->owner ? scope->owner->type_parameters : NULL;
             parameter; parameter = parameter->next) {
          if (!strcmp(parameter->text, param)) {
            keep_literals = !!(parameter->flags & F_CONST);
            break;
          }
        }
        Type *record = frontend_primitive(f, ZX_OBJECT);
        for (Symbol *p = value->properties; p; p = p->next) {
          Type *producer = check_property(f, p->type, field->text);
          if (producer && producer->kind == ZX_FUNCTION && producer->result) {
            Type *output = producer->result;
            if (keep_literals) {
              Node *entry = literal_field(value->syntax, p->name);
              Node *function = literal_field(entry, field->text);
              Type *literal = callback_literal(f, function);
              if (literal) {
                output = literal;
              }
            }
            property(f, record, p->name, output, p->optional);
          }
        }
        if (record->properties) {
          return record;
        }
      }
    }
    /* A mapped slot may accept either a direct producer or a descriptor
     * for the same indexed type. Reuse the alias inference for descriptors. */
    Node *producer = NULL;
    if (wrapper && wrapper->kind == N_TYPE_UNION && value->kind == ZX_OBJECT) {
      Node *fn = wrapper->a->kind == N_TYPE_FUNCTION ? wrapper->a : wrapper->b;
      if (fn->kind == N_TYPE_FUNCTION && fn->a && fn->a->kind == N_TYPE_INDEX &&
          bare_parameter(fn->a->a, param) && bare_parameter(fn->a->b, prop->text)) {
        producer = fn;
        wrapper = fn == wrapper->a ? wrapper->b : wrapper->a;
      }
    }
    Node *index = wrapper && wrapper->kind == N_TYPE_NAME ? wrapper->items : NULL;
    if (!prop->d && prop->a->kind == N_TYPE_KEYOF &&
        bare_parameter(prop->a->a, param) && index && !index->next &&
        index->kind == N_TYPE_INDEX && bare_parameter(index->a, param) &&
        bare_parameter(index->b, prop->text)) {
      Node slot = *wrapper;
      slot.items = index->a;
      if (value->kind == ZX_ARRAY) {
        if (!value->syntax || value->syntax->kind != N_TYPE_TUPLE) {
          Type *item =
              infer_argument_path(f, scope, &slot, param, value->element, path);
          return item ? array(f, item) : NULL;
        }
        Node *tuple = source_node(pattern->source, N_TYPE_TUPLE, pattern->start);
        tuple->flags = value->syntax->flags;
        Node **tail = &tuple->items;
        for (Node *p = value->syntax->items; p; p = p->next) {
          Type *item = infer_argument_path(f, scope, &slot, param, p->type, path);
          if (!item) {
            return NULL;
          }
          *tail = source_node(
              pattern->source,
              p->kind == N_TYPE_TUPLE_ITEM ? N_TYPE_TUPLE_ITEM : N_TYPE_NAME, p->start);
          (*tail)->flags = p->flags;
          (*tail)->type = item;
          tail = &(*tail)->next;
        }
        return frontend_type(f, scope, tuple);
      }
      Type *record = frontend_primitive(f, ZX_OBJECT);
      for (Symbol *p = value->properties; p; p = p->next) {
        Type *item = producer && p->type->kind == ZX_FUNCTION
                         ? p->type->result
                         : infer_argument_path(f, scope, &slot, param, p->type, path);
        if (!item) {
          return NULL;
        }
        property(f, record, p->name, item, p->optional);
      }
      record->element =
          infer_argument_path(f, scope, &slot, param, value->element, path);
      if (record->properties || record->element) {
        return record;
      }
    }
  }
  if (pattern->kind == N_TYPE_OBJECT &&
      (value->kind == ZX_OBJECT || value->kind == ZX_FUNCTION)) {
    /* A literal discriminant selects the applicable union alternative
     * before its payload contributes an inference candidate. */
    for (Node *field = pattern->items; field; field = field->next) {
      if (field->text && field->annotation &&
          field->annotation->kind == N_TYPE_LITERAL) {
        Type *actual = check_property(f, value, field->text);
        if (value->syntax && value->syntax->kind == N_OBJECT) {
          for (Node *entry = value->syntax->items; entry; entry = entry->next) {
            if (!entry->text || strcmp(entry->text, field->text) || !entry->a ||
                entry->b || (entry->flags & F_SPREAD)) {
              continue;
            }
            int kind = entry->a->kind == N_STRING   ? ZX_STRING
                       : entry->a->kind == N_NUMBER ? ZX_NUMBER
                       : entry->a->kind == N_BOOL   ? ZX_BOOLEAN
                                                    : 0;
            if (kind) {
              actual = frontend_written_literal(f, entry->a, kind);
            } else if (entry->a->kind == N_NAME && entry->a->type) {
              actual = entry->a->type;
            }
            break;
          }
        }
        if (actual && actual->kind == TYPE_LITERAL &&
            !check_assignable(actual, frontend_type(f, scope, field->annotation), 0)) {
          return NULL;
        }
      }
    }
    /* The identity mapping { [K in keyof T]: T[K] } supplies the same
     * inference candidate as a direct T parameter. */
    Node *item = pattern->items;
    /* Reverse a homomorphic mapping of callback results. A non-callable
     * member contributes an unknown result, preserving its key so the
     * instantiated callback requirement is checked at that member. */
    if (item && !item->next && (item->flags & F_MAPPED) && !item->d &&
        item->a->kind == N_TYPE_KEYOF && bare_parameter(item->a->a, param) &&
        item->annotation && item->annotation->kind == N_TYPE_FUNCTION &&
        item->annotation->a && item->annotation->a->kind == N_TYPE_INDEX &&
        bare_parameter(item->annotation->a->a, param) &&
        bare_parameter(item->annotation->a->b, item->text) && value->properties) {
      Type *results = frontend_primitive(f, ZX_OBJECT);
      for (Symbol *p = value->properties; p; p = p->next) {
        Type *result = p->type->kind == ZX_FUNCTION && p->type->result
                           ? p->type->result
                           : frontend_primitive(f, TYPE_UNKNOWN);
        property(f, results, p->name, result, p->optional);
      }
      return results;
    }
    if (item && !item->next && (item->flags & F_MAPPED) &&
        !(item->flags & (F_OPTIONAL | F_READONLY)) && item->a->kind == N_TYPE_KEYOF &&
        item->a->a->kind == N_TYPE_NAME && !strcmp(item->a->a->text, param) &&
        item->annotation && item->annotation->kind == N_TYPE_INDEX &&
        item->annotation->a->kind == N_TYPE_NAME &&
        !strcmp(item->annotation->a->text, param) &&
        item->annotation->b->kind == N_TYPE_NAME &&
        !strcmp(item->annotation->b->text, item->text)) {
      return value;
    }
    Type *unresolved = NULL;
    for (Node *field = pattern->items; field; field = field->next) {
      if (field->text && !strcmp(field->text, "[]") && field->a &&
          field->a->kind == N_TYPE_NAME && !(field->flags & F_MAPPED)) {
        /* A string index also covers numeric property names, whereas a
         * numeric index gives no information about arbitrary string keys. */
        Type *indexed = infer_index_value(f, value, field->a->text);
        Type *candidate =
            infer_argument_path(f, scope, field->annotation, param, indexed, path);
        if (candidate) {
          return candidate;
        }
      }
      for (Symbol *actual = value->properties; actual; actual = actual->next) {
        if (field->text && !strcmp(field->text, actual->name)) {
          Node *member = field->annotation;
          Type *source = actual->type;
          Node *method =
              member && member->kind == N_TYPE_FUNCTION && source->kind == ZX_FUNCTION
                  ? literal_field(value->syntax, field->text)
                  : NULL;
          if (method && method->kind == N_FUNCTION && needs_callback_context(method)) {
            /* Inputs of a contextually typed method cannot fix a variable
             * ahead of a sibling method that produces it. */
            source = callback_result(scope, member, source);
            member = member->a;
          }
          Type *candidate = infer_argument_path(f, scope, member, param, source, path);
          /* A getter using contextual this may still be unresolved. An
           * annotated setter can supply its type before we check the body. */
          if (candidate && candidate->kind == TYPE_UNKNOWN && !candidate->syntax &&
              method && method->kind == N_FUNCTION && !method->annotation) {
            unresolved = candidate;
          } else if (candidate) {
            return candidate;
          }
        }
      }
    }
    if (unresolved) {
      return unresolved;
    }
  }
  if (pattern->kind == N_TYPE_NAME && pattern->items && scope) {
    /* Callback<R> infers R wherever the alias body uses its own parameter. */
    Symbol *alias = frontend_resolve(frontend_find(scope, pattern->text, 1));
    /* Library declarations live outside the caller's lexical scope. An
     * explicit local alias with the same spelling still takes precedence. */
    if (!alias && f->library) {
      alias = frontend_find(f->library, pattern->text, 1);
    }
    Node *declaration = alias ? alias->declaration : NULL;
    if (declaration &&
        (declaration->kind == N_TYPE || declaration->kind == N_INTERFACE) &&
        declaration->type_parameters) {
      for (const InferencePath *p = path; p; p = p->previous) {
        if (p->declaration == declaration && p->value == value) {
          return NULL;
        }
      }
      InferencePath current = {declaration, value, path};
      Node *formal = declaration->type_parameters;
      for (Node *actual = pattern->items; actual && formal;
           actual = actual->next, formal = formal->next) {
        if ((actual->kind == N_TYPE_NAME || actual->kind == N_TYPE_INFER) &&
            !actual->items && !strcmp(actual->text, param)) {
          if (value->scope && value->scope->owner == declaration) {
            return frontend_find(value->scope, formal->text, 1)->type;
          }
          Type *stated = check_stated_argument(value, declaration, formal);
          if (stated) {
            return stated;
          }
          Type *candidate = infer_argument_path(
              f, alias->scope, declaration->annotation, formal->text, value, &current);
          if (candidate) {
            return candidate;
          }
        }
      }
    }
  }
  if (pattern->kind == N_TYPE_NAME && !strcmp(pattern->text, param)) {
    return value;
  }
  return NULL;
}

static Type *infer_argument(Frontend *f, Scope *scope, Node *pattern, const char *param,
                            Type *value) {
  return infer_argument_path(f, scope, pattern, param,
                             value ? frontend_expand_application(f, value) : NULL,
                             NULL);
}

/* Infer variables belong to this extends pattern. Resolve their candidates
 * through the same structural paths as generic calls before checking the
 * instantiated constraint; nested conditional types create their own scope. */
static int infer_constraint_variables(Frontend *f, Scope *scope, Scope *bounds,
                                      Node *root, Node *node, Type *value,
                                      unsigned depth) {
  if (!node || depth > 128) {
    return 1;
  }
  if (node->kind == N_TYPE_CONDITIONAL) {
    /* Its check type is in the enclosing pattern. The inner extends clause
     * introduces a separate set of inference variables. */
    return infer_constraint_variables(f, scope, bounds, root, node->a, value,
                                      depth + 1);
  }
  if (node->kind == N_TYPE_INFER) {
    Type *candidate = infer_argument(f, scope, root, node->text, value);
    if (!candidate) {
      candidate = frontend_primitive(f, TYPE_UNKNOWN);
    }
    /* Sibling infer bindings are only visible in the true branch. */
    Type *bound = node->annotation ? frontend_type(f, bounds, node->annotation) : NULL;
    Symbol *binding = frontend_find(scope, node->text, 1);
    if (!binding || binding->scope != scope) {
      binding = frontend_declare(f, scope, node->text, node, 1);
    } else if (binding->declaration && binding->declaration->kind == N_TYPE_INFER &&
               !same_parameter_type(f, scope->parent, binding->declaration->annotation,
                                    node->annotation)) {
      Node *first = binding->declaration;
      const char *message =
          "TS2838: All declarations of '%s' must have identical constraints.";
      source_diagnostic(first->source, first->name_start, message, first->text);
      source_diagnostic(node->source, node->name_start, message, node->text);
    }
    node->type = binding->type = candidate;
    return !bound || check_assignable(candidate, bound, 0);
  }
  /* Mapped key names are visible to constraints in the remapping and
   * value expressions, but not in the domain which declares the key. */
  int matches =
      infer_constraint_variables(f, scope, bounds, root, node->a, value, depth + 1);
  Scope *mapped = bounds;
  if (node->kind == N_PROPERTY && (node->flags & F_MAPPED) && node->a) {
    mapped = frontend_scope(f, bounds, node);
    frontend_declare(f, mapped, node->text, node, 1)->type =
        frontend_type(f, scope, node->a);
  }
  /* Check every declaration even when a previous bound ruled out a match. */
  Node *children[] = {node->b, node->c, node->d, node->annotation};
  for (size_t i = 0; i < sizeof children / sizeof *children; i++) {
    matches &= infer_constraint_variables(f, scope, mapped, root, children[i], value,
                                          depth + 1);
  }
  for (Node *item = node->items; item; item = item->next) {
    matches &=
        infer_constraint_variables(f, scope, bounds, root, item, value, depth + 1);
  }
  /* In Box<infer U>, the constraint of Box's parameter bounds U. A
   * candidate outside that domain selects the false branch. An explicit
   * incompatible bound is an error in the pattern itself. */
  if (node->kind == N_TYPE_NAME && node->items) {
    Symbol *alias = frontend_resolve(frontend_find(bounds, node->text, 1));
    Node *decl = alias ? alias->declaration : NULL;
    Node *param = decl ? decl->type_parameters : NULL;
    Scope *local = NULL;
    for (Node *arg = node->items; arg && param; arg = arg->next, param = param->next) {
      if (arg->kind != N_TYPE_INFER || !param->annotation) {
        continue;
      }
      if (!local) {
        local = frontend_scope(f, alias->scope, decl);
        Node *actual = node->items;
        for (Node *p = decl->type_parameters; p && actual;
             p = p->next, actual = actual->next) {
          bind_type_argument(f, local, p, frontend_type(f, scope, actual));
        }
      }
      Type *bound = frontend_type(f, local, copy_type_syntax(f, param->annotation));
      if (arg->annotation) {
        matches &= verify_constraint(param, arg,
                                     frontend_type(f, bounds, arg->annotation), bound);
      }
      matches &= satisfies_constraint(arg->type, bound);
    }
  }
  return matches;
}

/* A numeric capture is a literal only if converting it back to a string
 * reproduces the original spelling. The normal template matcher validates
 * both delimiters and the number grammar before we extract the capture. */
static int match_constraint(Frontend *f, Scope *scope, Node *pattern, Type *value) {
  Node *span = pattern->kind == N_TYPE_TEMPLATE ? pattern->items : NULL;
  if (span && span->a && span->a->kind == N_TYPE_INFER && span->next &&
      !span->next->a && value->kind == TYPE_LITERAL &&
      value->element->kind == ZX_STRING) {
    Node *capture = span->a;
    Type *bound = capture->annotation
                      ? frontend_type(f, scope->parent, capture->annotation)
                      : NULL;
    if (bound && bound->kind == ZX_NUMBER && !bound->syntax) {
      Symbol *binding = frontend_declare(f, scope, capture->text, capture, 1);
      binding->type = capture->type = bound;
      if (!check_assignable(value, frontend_type(f, scope, pattern), 0)) {
        return 0;
      }
      size_t prefix = strlen(span->text), suffix = strlen(span->next->text);
      size_t size = strlen(value->name);
      if (size < prefix + suffix) {
        return 0;
      }
      size_t length = size - prefix - suffix;
      const char *text = source_text(&f->arena, value->name + prefix, length);
      if (frontend_numeric_member_name(text)) {
        binding->type =
            frontend_literal(f, &(Node){.number = strtod(text, NULL)}, ZX_NUMBER);
      }
      return 1;
    }
  }
  return infer_constraint_variables(f, scope, scope->parent, pattern, pattern, value,
                                    0) &&
         check_assignable(value, frontend_type(f, scope, pattern), 0);
}

/* A naked type parameter distributes a conditional over its actual union.
 * Each arm needs its own substitution and syntax caches, including the false
 * branch and any infer bindings introduced by the extends pattern. */
static Type *distribute_conditional(Frontend *f, Scope *scope, Node *conditional,
                                    Node *parameter, Type *value) {
  if (value->kind == TYPE_NEVER) {
    return value;
  }
  if (value->kind == TYPE_UNION) {
    Type *second =
        distribute_conditional(f, scope, conditional, parameter, value->result);
    return frontend_union(
        f, distribute_conditional(f, scope, conditional, parameter, value->element),
        second);
  }
  Scope *substitution = frontend_scope(f, scope, conditional);
  frontend_declare(f, substitution, parameter->text, parameter, 1)->type = value;
  Scope *match = frontend_scope(f, substitution, conditional);
  Node *pattern = copy_type_syntax(f, conditional->b);
  int fits = match_constraint(f, match, pattern, value);
  return frontend_type(f, fits ? match : substitution,
                       copy_type_syntax(f, fits ? conditional->c : conditional->d));
}

/* Instantiate each generic candidate in the context of one required
 * overload. The same variable may occur in several parameter positions,
 * inside a callback, or only in the return type. Infer parameters first so
 * a return type cannot erase a conflicting inference from an argument. */
static Type *align_signature(Frontend *f, Type *from, Type *to) {
  Node *a = from->syntax;
  if (!a || (a->kind != N_TYPE_FUNCTION && !(a->kind == N_FUNCTION && a->annotation)) ||
      !a->type_parameters) {
    return from;
  }
  Scope *local = frontend_scope(f, a->scope, a);
  for (Node *p = a->type_parameters; p; p = p->next) {
    Type *candidate = NULL;
    size_t i = 0;
    Node *first = from->receiver ? a->items->next : a->items;
    for (Node *arg = first; arg && i < to->arity; arg = arg->next, i++) {
      Type *actual = to->parameters[i];
      if ((arg->flags & F_OPTIONAL) && i >= to->required) {
        /* Optionality contributes undefined outside T in (x?: T). */
        actual = check_without(f, actual, ZX_VOID);
      }
      if (arg->flags & F_REST) {
        actual = array(f, actual);
      }
      Type *inferred = infer_argument(f, a->scope, arg->annotation, p->text, actual);
      if (inferred && (!candidate || check_assignable(candidate, inferred, 0))) {
        candidate = inferred;
      }
    }
    if (!candidate && to->result->kind != ZX_VOID) {
      candidate =
          infer_argument(f, a->scope, a->kind == N_FUNCTION ? a->annotation : a->a,
                         p->text, to->result);
    }
    if (!candidate && !p->a) {
      candidate = frontend_primitive(f, TYPE_UNKNOWN);
    }
    bind_type_argument(f, local, p, candidate);
  }
  for (Node *p = a->type_parameters; p; p = p->next) {
    if (p->annotation) {
      Symbol *parameter = frontend_find(local, p->text, 1);
      Type *bound = frontend_type(f, local, copy_type_syntax(f, p->annotation));
      if (!satisfies_constraint(parameter->type, bound)) {
        parameter->type = bound;
      }
    }
  }
  Node single = *a;
  if (a->kind == N_FUNCTION) {
    single.kind = N_TYPE_FUNCTION;
    single.a = a->annotation;
    single.annotation = single.b = single.c = NULL;
  }
  single.next = single.type_parameters = NULL;
  Node *signature = copy_type_syntax(f, &single);
  return frontend_type(f, local, signature);
}

/* A nested signature is called after the enclosing generic call has returned.
 * Preserve its lexical scope, adding only arguments whose declaration is still
 * visible there. An inner <T> must shadow an outer <T> of the same name. */
static Node *capture_signature(Frontend *f, Scope *local, Node *decl) {
  if (!decl || (decl->kind != N_FUNCTION && decl->kind != N_TYPE_FUNCTION) ||
      !decl->type_parameters) {
    return decl;
  }
  /* Applied class bodies add a scope for this inside the scope that
   * holds the class arguments. Its methods close over those arguments. */
  if (local->owner && local->owner->kind == N_TYPE && local->parent &&
      local->parent->owner && local->owner->type_parameters &&
      local->owner->type_parameters == local->parent->owner->type_parameters) {
    local = local->parent;
  }
  Node *copy = decl;
  for (Symbol *arg = local->symbols; arg; arg = arg->next) {
    if (!arg->is_type || !arg->declaration ||
        arg->declaration->kind != N_TYPE_PARAMETER) {
      continue;
    }
    Symbol *visible = frontend_find(decl->scope, arg->name, 1);
    if (!visible || visible->declaration != arg->declaration ||
        visible->type == arg->type) {
      continue;
    }
    if (copy == decl) {
      copy = source_alloc(&f->arena, sizeof *copy);
      *copy = *decl;
      copy->scope = frontend_scope(f, decl->scope, copy);
    }
    bind_type_argument(f, copy->scope, arg->declaration, arg->type);
  }
  return copy;
}

static Type *utility_members(Frontend *, Node *, Type *, Type *);

/* Intersected class members retain accessor status only when both sides
 * supply the same getter/setter pair. A mixed descriptor is a property. */
static int accessor_parts(Node *member) {
  int parts = 0;
  if (member && member->kind == N_PROPERTY && member->c &&
      member->c->kind == N_OBJECT) {
    for (Node *part = member->c->items; part; part = part->next) {
      if (part->text && !strcmp(part->text, "get")) {
        parts |= 1;
      } else if (part->text && !strcmp(part->text, "set")) {
        parts |= 2;
      }
    }
  }
  return parts;
}

static void merge_mixin_descriptor(Frontend *f, Type *instance, Symbol *own,
                                   Symbol *base) {
  int parts = accessor_parts(own->declaration);
  if (!parts || parts == accessor_parts(base->declaration)) {
    return;
  }
  /* Other applications can share this list. Copy through the changed
   * member and leave the original descriptor intact. */
  Symbol **link = &instance->properties;
  while (*link) {
    Symbol *original = *link;
    *link = source_alloc(&f->arena, sizeof **link);
    **link = *original;
    if (original == own) {
      Node *field = source_alloc(&f->arena, sizeof *field);
      *field = *own->declaration;
      field->c = NULL;
      field->flags &= ~F_METHOD_NAME;
      (*link)->declaration = field;
      return;
    }
    link = &(*link)->next;
  }
}

/* An inferred result has no annotation to instantiate. Reuse each substituted
 * node throughout one application, including recursive edges back to a shape
 * that is still being assembled. The declaration's types stay unchanged. */
typedef struct ResultBinding {
  Type *original, *applied;
  struct ResultBinding *next;
} ResultBinding;

/* Whether a declaration around SCOPE has type parameters that its types can name. */
static int inside_generic(const Scope *scope) {
  for (; scope; scope = scope->parent) {
    if (scope->owner && scope->owner->type_parameters) {
      return 1;
    }
  }
  return 0;
}

/* An interface or a class without type parameters, with none around it. Substitution
 * cannot change it, and its members can lead through all types of a library. */
static int plain_declaration(const Type *t) {
  const Node *decl = t->kind == ZX_OBJECT ? t->syntax : NULL;
  if (!decl || !decl->symbol || decl->type_parameters ||
      (decl->kind != N_INTERFACE &&
       (decl->kind != N_TYPE_OBJECT || !(decl->flags & F_CLASS)))) {
    return 0;
  }
  const Node *named = decl->symbol->declaration;
  const Node *body = named && named->kind == N_BIND ? named->b : named;
  return body && !body->type_parameters && !inside_generic(decl->symbol->scope);
}

/* Whether TYPE names the type parameter PARAMETER, also inside its arguments. */
static int names_parameter(const Type *type, const Node *parameter, unsigned depth) {
  if (!type || depth > 8) {
    return 0;
  }
  if (type->syntax && type->syntax->kind == N_TYPE_PARAMETER) {
    return type->syntax == parameter;
  }
  Node *decl = type->scope ? frontend_applied_declaration(type) : NULL;
  for (Node *p = decl ? decl->type_parameters : NULL; p; p = p->next) {
    if (names_parameter(frontend_applied_argument(type, p), parameter, depth + 1)) {
      return 1;
    }
  }
  if (type->kind == ZX_FUNCTION) {
    for (size_t i = 0; i < type->arity; i++) {
      if (names_parameter(type->parameters[i], parameter, depth + 1)) {
        return 1;
      }
    }
  }
  return (type->kind == TYPE_UNION || type->kind == ZX_ARRAY ||
          type->kind == ZX_FUNCTION) &&
         (names_parameter(type->element, parameter, depth + 1) ||
          names_parameter(type->result, parameter, depth + 1));
}

/* A method then<U> that returns Future<U> has U itself as the argument of the class in
 * the members of its result. Give the method other parameters there, or the two are
 * one. Returns the scope for the parts of the signature, whose syntax is then
 * SIGNATURE. */
static Scope *rename_parameters(Frontend *f, Scope *local, Node *decl,
                                Node **signature) {
  if (!decl || (decl->kind != N_FUNCTION && decl->kind != N_TYPE_FUNCTION)) {
    return local;
  }
  int taken = 0;
  for (Node *p = decl->type_parameters; p; p = p->next) {
    for (const Scope *at = local; at && at != decl->scope && !taken; at = at->parent) {
      for (Symbol *arg = at->symbols; arg && !taken; arg = arg->next) {
        taken = arg->is_type && arg->declaration && arg->declaration != p &&
                arg->declaration->kind == N_TYPE_PARAMETER &&
                names_parameter(arg->type, p, 0);
      }
    }
  }
  if (!taken) {
    return local;
  }
  Node *copy = source_alloc(&f->arena, sizeof *copy);
  *copy = **signature;
  copy->scope = frontend_scope(f, (*signature)->scope, copy);
  copy->type_parameters = copy_type_syntax(f, decl->type_parameters);
  frontend_declare_type_parameters(f, copy->scope, copy);
  Scope *renamed = frontend_scope(f, local, copy);
  for (Node *p = decl->type_parameters; p; p = p->next) {
    frontend_declare(f, renamed, p->text, p, 1)->type =
        frontend_find(copy->scope, p->text, 1)->type;
  }
  *signature = copy;
  return renamed;
}

static Type *substitute_result(Frontend *f, Scope *local, Type *result, unsigned depth,
                               ResultBinding **bindings) {
  if (!result || depth > 64) {
    return result;
  }
  if (result->syntax && result->syntax->kind == N_TYPE_PARAMETER) {
    Symbol *param = frontend_find(local, result->syntax->text, 1);
    if (!param || param->declaration != result->syntax) {
      return result;
    }
    Type *type = param->type;
    if (result->mapped_presence) {
      type = utility_members(f, result->mapped_presence, type, NULL);
    }
    if (result->mapped_readonly) {
      type = utility_members(f, result->mapped_readonly, type, NULL);
    }
    return type;
  }
  if (result->kind == TYPE_INDEXED) {
    Type *object = substitute_result(f, local, result->element, depth + 1, bindings);
    Type *key = substitute_result(f, local, result->result, depth + 1, bindings);
    Type *read = frontend_indexed(f, object, key);
    return read ? read : result;
  }
  if (result->collection_arguments) {
    Type *key = result->collection_arguments[0],
         *value = result->collection_arguments[1];
    Type *new_key = substitute_result(f, local, key, depth + 1, bindings),
         *new_value = substitute_result(f, local, value, depth + 1, bindings);
    return new_key == key && new_value == value
               ? result
               : frontend_collection(f, result->name, new_key, new_value);
  }
  int unfinished = result->kind == TYPE_UNKNOWN && frontend_applied_declaration(result);
  if (result->kind != ZX_FUNCTION && !(result->kind == ZX_OBJECT && !result->name) &&
      result->kind != TYPE_UNION && result->kind != ZX_ARRAY &&
      result->kind != TYPE_PROMISE && !unfinished) {
    return result;
  }
  if (plain_declaration(result)) {
    return result;
  }
  for (ResultBinding *p = *bindings; p; p = p->next) {
    if (p->original == result) {
      return p->applied;
    }
  }
  Type *copy = frontend_primitive(f, result->kind);
  *copy = *result;
  ResultBinding *entry = source_alloc(&f->arena, sizeof *entry);
  *entry = (ResultBinding){result, copy, *bindings};
  *bindings = entry;
  /* Reapply a named generic with the new arguments. Its own method bounds
   * and deferred recursive members refer to its parameters, not to the
   * enclosing call's parameters, even when their names happen to match. */
  Node *owner = result->scope ? result->scope->owner : NULL;
  if (owner && owner->kind == N_TYPE_NAME && owner->symbol && owner->items &&
      !inside_generic(owner->symbol->scope)) {
    /* An application that is not expanded before it is read. */
    Node *use = copy_type_syntax(f, owner);
    int reapply = 0;
    for (Node *arg = use->items, *old = owner->items; arg;
         arg = arg->next, old = old->next) {
      arg->type = substitute_result(f, local, old->type, depth + 1, bindings);
      reapply |= arg->type != old->type;
    }
    if (!reapply) {
      return entry->applied = result;
    }
    return entry->applied = frontend_instantiate_alias(f, local, owner->symbol, use);
  }
  if (owner && (owner->kind == N_INTERFACE || owner->kind == N_TYPE) &&
      owner->type_parameters && owner->text) {
    Symbol *symbol =
        frontend_resolve(frontend_find(result->scope->parent, owner->text, 1));
    if (symbol && symbol->declaration == owner) {
      Node *args = NULL, **tail = &args;
      int reapply = 0;
      for (Node *p = owner->type_parameters; p; p = p->next) {
        Symbol *arg = frontend_find(result->scope, p->text, 1);
        if (!arg || arg->declaration != p) {
          reapply = 0;
          break;
        }
        *tail = source_node(p->source, N_TYPE_NAME, p->start);
        (*tail)->type = substitute_result(f, local, arg->type, depth + 1, bindings);
        reapply |= (*tail)->type != arg->type;
        tail = &(*tail)->next;
      }
      if (reapply) {
        Node *use = source_node(owner->source, N_TYPE_NAME, owner->start);
        use->text = owner->text;
        use->items = args;
        return entry->applied = frontend_instantiate_alias(f, local, symbol, use);
      }
      /* Its members depend on its own arguments only, which stay the same. */
      if (args && !inside_generic(result->scope->parent)) {
        return entry->applied = result;
      }
    }
  }
  if (unfinished) {
    return entry->applied = result;
  }
  int changed = 0;
  if (result->kind == ZX_FUNCTION) {
    copy->syntax = capture_signature(f, local, result->syntax);
    Type *next = substitute_result(f, local, result->next, depth + 1, bindings);
    local = rename_parameters(f, local, result->syntax, &copy->syntax);
    for (size_t i = 0; i < result->arity; i++) {
      Type *parameter =
          substitute_result(f, local, result->parameters[i], depth + 1, bindings);
      if (parameter != result->parameters[i]) {
        if (copy->parameters == result->parameters) {
          size_t bytes = result->arity * sizeof *copy->parameters;
          copy->parameters = source_alloc(&f->arena, bytes);
          memcpy(copy->parameters, result->parameters, bytes);
        }
        copy->parameters[i] = parameter;
      }
    }
    /* A returned closure can capture a whole parameter list. Expand ...T
     * after substitution, but leave ...T[] as repeated values of type T. */
    if (result->rest && result->arity && result->syntax &&
        result->syntax->kind == N_FUNCTION && copy->parameters != result->parameters) {
      Node *rest = result->syntax->items;
      while (rest && rest->next) {
        rest = rest->next;
      }
      size_t last = result->arity - 1;
      Type *list = copy->parameters[last];
      if (rest && (rest->flags & F_REST) && rest->annotation &&
          rest->annotation->type == result->parameters[last] &&
          list->kind == ZX_ARRAY) {
        if (list->syntax && list->syntax->kind == N_TYPE_TUPLE) {
          expand_tuple_parameters(f, copy, last, list);
        } else {
          copy->parameters[last] = list->element;
        }
      }
    }
    copy->result = substitute_result(f, local, result->result, depth + 1, bindings);
    copy->receiver = substitute_result(f, local, result->receiver, depth + 1, bindings);
    copy->predicate =
        substitute_result(f, local, result->predicate, depth + 1, bindings);
    copy->next = next;
    changed = copy->syntax != result->syntax ||
              copy->parameters != result->parameters ||
              copy->result != result->result || copy->receiver != result->receiver ||
              copy->predicate != result->predicate || copy->next != result->next;
  } else {
    copy->element = substitute_result(f, local, result->element, depth + 1, bindings);
    changed = copy->element != result->element;
    if (result->kind == TYPE_UNION) {
      copy->result = substitute_result(f, local, result->result, depth + 1, bindings);
      changed |= copy->result != result->result;
      if (changed) {
        copy = frontend_union(f, copy->element, copy->result);
      }
    }
  }
  if (result->kind == ZX_OBJECT || result->kind == ZX_FUNCTION) {
    copy->present_element =
        substitute_result(f, local, result->present_element, depth + 1, bindings);
    copy->number_index =
        substitute_result(f, local, result->number_index, depth + 1, bindings);
    copy->symbol_index =
        substitute_result(f, local, result->symbol_index, depth + 1, bindings);
    changed |= copy->present_element != result->present_element ||
               copy->number_index != result->number_index ||
               copy->symbol_index != result->symbol_index;
    Symbol **tail = &copy->properties;
    for (Symbol *field = result->properties; field; field = field->next) {
      *tail = source_alloc(&f->arena, sizeof **tail);
      **tail = *field;
      (*tail)->type = substitute_result(f, local, field->type, depth + 1, bindings);
      changed |= (*tail)->type != field->type;
      tail = &(*tail)->next;
    }
  }
  /* A mixin class checked against a constructor constraint acquires the
   * actual base's instance and static members at each application. */
  Node *factory = result->constructor ? result->syntax : NULL;
  Node *shape = factory && factory->kind == N_FUNCTION ? factory->annotation : NULL;
  Node *heritage = shape && shape->kind == N_TYPE_OBJECT ? shape->c : NULL;
  if (heritage && heritage->kind == N_TYPE_INITIALIZER &&
      (heritage->flags & F_CONSTRUCT)) {
    Type *parameter = heritage->a->type;
    if (parameter && parameter->syntax && parameter->syntax->kind == N_TYPE_PARAMETER) {
      Type *actual = substitute_result(f, local, parameter, depth + 1, bindings);
      if (actual != parameter && actual->constructor && actual->result &&
          copy->result) {
        Type *instance = frontend_primitive(f, ZX_OBJECT);
        *instance = *copy->result;
        copy->result = instance;
        for (int side = 0; side < 2; side++) {
          Type *source = side ? actual : actual->result;
          Type *dest = side ? copy : instance;
          for (Symbol *member = source->properties; member; member = member->next) {
            Symbol *own = dest->properties;
            while (own && strcmp(own->name, member->name)) {
              own = own->next;
            }
            if (!own) {
              property(f, dest, member->name, member->type, member->optional)
                  ->declaration = member->declaration;
            } else if (!side) {
              merge_mixin_descriptor(f, instance, own, member);
            }
          }
        }
        if (copy->rest && copy->arity == 1 && copy->parameters[0]->kind == TYPE_ANY) {
          copy->parameters = actual->parameters;
          copy->arity = actual->arity;
          copy->required = actual->required;
          copy->rest = actual->rest;
        }
        changed = 1;
      }
    }
  }
  return entry->applied = changed ? copy : result;
}

static Type *instantiate_inferred_result(Frontend *f, Scope *local, Type *result) {
  ResultBinding *bindings = NULL;
  return substitute_result(f, local, result, 0, &bindings);
}

/* Before binding a generic signature, compare only constraints that are
 * already known independently of its inferred type arguments. */
static int overload_shape(Frontend *f, Type *value, Type *parameter) {
  if (parameter->syntax && parameter->syntax->kind == N_TYPE_TEMPLATE &&
      value->kind == TYPE_LITERAL && value->element->kind == ZX_STRING) {
    return check_template_shape(parameter->syntax, value->name, NULL, NULL, NULL);
  }
  if (parameter->syntax && parameter->syntax->kind == N_TYPE_PARAMETER) {
    /* A primitive bound is already known before inference. A dependent
     * constraint must wait until all of the type arguments are available. */
    Type *bound = parameter->element;
    return !bound ||
           (bound->kind != ZX_STRING && bound->kind != ZX_NUMBER &&
            bound->kind != ZX_BOOLEAN && bound->kind != TYPE_LITERAL) ||
           satisfies_constraint(value, bound);
  }
  int from = frontend_kind(value), to = frontend_kind(parameter);
  if (from == TYPE_UNKNOWN || to == TYPE_UNKNOWN) {
    return 1;
  }
  if (from != to) {
    /* A function can carry the members an object parameter requires. */
    if (value->kind != ZX_FUNCTION || parameter->kind != ZX_OBJECT) {
      return 0;
    }
    for (Symbol *member = parameter->properties; member; member = member->next) {
      Symbol *own = value->properties;
      while (own && strcmp(own->name, member->name)) {
        own = own->next;
      }
      if (!own && !member->optional) {
        return 0;
      }
    }
    return 1;
  }
  /* Fixed discriminants can rule out a generic overload before its payload
   * is inferred. This includes optional fields restricted to undefined. */
  if (value->kind == ZX_OBJECT && parameter->kind == ZX_OBJECT) {
    for (Symbol *field = parameter->properties; field; field = field->next) {
      if (!field->type ||
          (field->type->kind != ZX_VOID && field->type->kind != TYPE_LITERAL)) {
        continue;
      }
      for (Symbol *own = value->properties; own; own = own->next) {
        if (!strcmp(own->name, field->name) && own->type &&
            !check_assignable(
                own->type,
                field->optional ? frontend_union(f, field->type, frontend_undefined(f))
                                : field->type,
                0)) {
          return 0;
        }
      }
    }
  }
  if (value->kind == ZX_FUNCTION && parameter->kind == ZX_FUNCTION) {
    return parameter->rest || value->required <= parameter->arity;
  }
  return 1;
}

Type *frontend_call_receiver(Frontend *f, Scope *scope, Node *call) {
  Node *member = frontend_reference(call->a);
  if (member->kind != N_GET && member->kind != N_INDEX) {
    return NULL;
  }
  Type *receiver = frontend_infer(f, scope, member->a);
  if (member->flags & F_OPTIONAL) {
    receiver = check_without(f, check_without(f, receiver, ZX_VOID), ZX_NULL);
  }
  return receiver;
}

/* Check arguments whose types are already known. An unannotated callback
 * or an array literal still needs the selected parameter's context. */
static int overload_accepts(Frontend *f, Scope *scope, Node *call, Type *signature,
                            Type **operations, int *assignable_only, int *doubtful) {
  /* An instantiated callable interface can retain its generic declaration
   * for identity without being a generic signature itself. */
  Node *syntax = signature->syntax;
  int generic = syntax &&
                (syntax->kind == N_FUNCTION || syntax->kind == N_TYPE_FUNCTION) &&
                syntax->type_parameters;
  if (!generic && signature->receiver && !signature->implicit_receiver &&
      signature->receiver->kind != ZX_VOID && !(call->flags & F_CONSTRUCT)) {
    Type *receiver = frontend_call_receiver(f, scope, call);
    if (!check_assignable(receiver ? receiver : frontend_primitive(f, ZX_VOID),
                          signature->receiver, 0)) {
      return 0;
    }
  }
  size_t index = 0;
  for (Node *given = call->items; given; given = given->next, index++) {
    /* An assignment has the type of the value on its right side. */
    Node *arg = given;
    while (arg->kind == N_BINARY && !arg->type && !strcmp(arg->text, "=")) {
      arg = arg->b;
    }
    Type *parameter = index < signature->arity ? signature->parameters[index]
                      : signature->rest ? signature->parameters[signature->arity - 1]
                                        : NULL;
    if (!parameter) {
      continue;
    }
    Type *value = NULL;
    int kind = 0, operation = 0;
    switch (arg->kind) {
    case N_STRING:
      value = frontend_written_literal(f, arg, ZX_STRING);
      break;
    case N_NUMBER:
      value = frontend_written_literal(f, arg, ZX_NUMBER);
      break;
    case N_BINARY:
      /* settle_arguments has already checked side-effect-free expressions,
       * including the bitwise conversions used for signed integers. */
      value = arg->type;
      operation = !value;
      break;
    case N_UNARY:
      /* A minus sign is a separate syntax node. Preserve the signed literal
       * when choosing between overloads, just as the argument check does. */
      if (!strcmp(arg->text, "-") && arg->a->kind == N_NUMBER) {
        Node negative = *arg->a;
        negative.number = -negative.number;
        value = frontend_written_literal(f, &negative, ZX_NUMBER);
      } else {
        value = arg->type;
        operation = !value;
      }
      break;
    case N_CONDITIONAL:
      value = arg->type;
      operation = !value;
      break;
    case N_BOOL:
      value = frontend_written_literal(f, arg, ZX_BOOLEAN);
      break;
    case N_BIGINT:
    case N_NULL:
    case N_UNDEFINED:
    case N_NAME:
    case N_GET:
    case N_INDEX:
    case N_CALL:
    case N_CAST:
    case N_NON_NULL:
      value = frontend_infer(f, scope, arg);
      break;
    case N_OBJECT:
      value = frontend_infer(f, scope, arg);
      /* Match a fresh discriminant before widening it to string, number or
       * boolean. Keep the mutable argument intact for the selected call. */
      for (Symbol *field = parameter->properties; field; field = field->next) {
        if (field->type && field->type->kind == TYPE_LITERAL &&
            literal_field(arg, field->name)) {
          value = infer_constant(f, scope, arg);
          break;
        }
      }
      break;
    case N_ARRAY:
      if (arg->a) {
        value = frontend_infer(f, scope, arg);
        break;
      }
      kind = ZX_ARRAY;
      /* Context supplies the element types, but cannot add required own
       * members such as the raw property of a template string array. */
      for (Symbol *member = parameter->properties; member; member = member->next) {
        if (!member->optional &&
            !check_property(f, frontend_primitive(f, ZX_ARRAY), member->name)) {
          return 0;
        }
      }
      break;
    case N_FUNCTION: {
      /* A parameter without a declared type still needs contextual typing.
       * A fully annotated callback can already rule out an overload. */
      Node *p = arg->items;
      while (p && (p->annotation || p->b)) {
        p = p->next;
      }
      if (!p) {
        value = frontend_infer(f, scope, arg);
      } else {
        kind = ZX_FUNCTION;
      }
      break;
    }
    default:
      break;
    }
    /* An operation with calls in it is the same for every overload. */
    if (operation) {
      if (!operations[index]) {
        operations[index] = frontend_infer(f, scope, arg);
      }
      value = operations[index];
    }
    /* An outer type parameter is fixed for this call. Only the parameters
     * declared by this overload can be inferred from the argument. */
    int infer = generic;
    if (infer && parameter->syntax && parameter->syntax->kind == N_TYPE_PARAMETER) {
      Node *local = syntax->type_parameters;
      while (local && local != parameter->syntax) {
        local = local->next;
      }
      infer = local != NULL;
    }
    if (value && !(infer ? overload_shape(f, value, parameter)
                         : check_assignable(value, parameter, 0))) {
      if (!operation) {
        return 0;
      }
      /* What a condition says about a variable in such an operation is not known
       * before the body is checked. */
      *doubtful = 1;
      continue;
    }
    /* An any argument is assignable to concrete parameters, but is only a
     * subtype of any and unknown. Prefer the first subtype match. */
    if (value && value->kind == TYPE_ANY && !infer && parameter->kind != TYPE_ANY &&
        !(parameter->kind == TYPE_UNKNOWN && !parameter->syntax)) {
      *assignable_only = 1;
    }
    /* An array literal also fits an object type such as ArrayLike. */
    int target = frontend_kind(parameter);
    if (kind && target != kind && target != TYPE_UNKNOWN && target != TYPE_ANY &&
        !(kind == ZX_ARRAY && target == ZX_OBJECT)) {
      return 0;
    }
  }
  return !*doubtful;
}

/* A primitive constraint keeps a direct literal candidate narrow. Resolve
 * the bound first, since it may itself be a captured type argument. */
static int primitive_constraint(Type *bound, unsigned depth) {
  if (!bound || depth > 64) {
    return 0;
  }
  if (bound->kind == TYPE_UNION) {
    return primitive_constraint(bound->element, depth + 1) ||
           primitive_constraint(bound->result, depth + 1);
  }
  if (bound->syntax && bound->syntax->kind == N_TYPE_PARAMETER) {
    return primitive_constraint(bound->element, depth + 1);
  }
  return bound->kind == TYPE_LITERAL || bound->kind == ZX_STRING ||
         bound->kind == ZX_NUMBER || bound->kind == ZX_BOOLEAN;
}

static int inference_primitive(Type *type) {
  if (type->kind == TYPE_UNION) {
    int left = inference_primitive(type->element);
    return left == inference_primitive(type->result) ? left : 0;
  }
  if (type->kind == TYPE_LITERAL) {
    type = type->element;
  }
  return type->kind == ZX_STRING || type->kind == ZX_NUMBER ||
                 type->kind == ZX_BOOLEAN || type->kind == TYPE_SYMBOL ||
                 type->kind == TYPE_BIGINT
             ? type->kind
             : 0;
}

static int direct_rest_parameter(Node *pattern, const char *name) {
  if (!pattern) {
    return 0;
  }
  if (pattern->kind == N_TYPE_ARRAY) {
    pattern = pattern->a;
  } else if (pattern->kind == N_TYPE_NAME &&
             (!strcmp(pattern->text, "Array") ||
              !strcmp(pattern->text, "ReadonlyArray"))) {
    pattern = pattern->items;
  } else {
    return 0;
  }
  return pattern && pattern->kind == N_TYPE_NAME && !pattern->items &&
         !strcmp(pattern->text, name);
}

/* The literal type of an argument that is a literal, or NULL. */
static Type *argument_literal(Frontend *f, Node *arg) {
  int kind = arg->kind == N_STRING   ? ZX_STRING
             : arg->kind == N_NUMBER ? ZX_NUMBER
             : arg->kind == N_BOOL   ? ZX_BOOLEAN
                                     : 0;
  return kind ? frontend_written_literal(f, arg, kind) : NULL;
}

/* Repeated direct occurrences contribute together, e.g. (x: T, y: T) or (...x: T[])
 * infers 1 | 2 for (1, 2) when T extends number. */
static Type *literal_candidates(Frontend *f, Scope *scope, Node *formal, Node *arg,
                                Node *param, Type *inferred) {
  Type *values = NULL;
  for (Node *next; formal && arg; formal = next, arg = arg->next) {
    Node *pattern = formal->annotation;
    int rest = (formal->flags & F_REST) && pattern && pattern->kind == N_TYPE_ARRAY;
    next = rest ? formal : formal->next;
    if (!rest && pattern && pattern->kind == N_TYPE_ARRAY &&
        bare_parameter(pattern->a, param->text) && arg->kind == N_ARRAY && !arg->b) {
      Type *items = NULL;
      for (Node *entry = arg->items; entry; entry = entry->next) {
        Type *literal = argument_literal(f, entry);
        if (!literal || (entry->flags & F_SPREAD)) {
          return inferred;
        }
        items = frontend_union(f, items, literal);
      }
      values = frontend_union(f, values, items);
      continue;
    }
    if (!bare_parameter(rest ? pattern->a : pattern, param->text) ||
        (arg->flags & F_SPREAD)) {
      continue;
    }
    Type *value = frontend_infer(f, scope, arg);
    if (!values && value != inferred) {
      return inferred;
    }
    Type *literal = argument_literal(f, arg);
    value = literal ? literal : value;
    /* Different primitive families have no common literal base. Leave
     * the incompatible argument for the normal call-site diagnostic. */
    if (values && frontend_kind(values) != frontend_kind(value)) {
      continue;
    }
    if (!values || !check_assignable(value, values, 0)) {
      values = values && !check_assignable(values, value, 0)
                   ? frontend_union(f, values, value)
                   : value;
    }
  }
  return values ? values : inferred;
}

/* Direct keyof T arguments infer an intersection of records. Contextual
 * results and values of type T have priority over these key-only records. */
static void infer_record_keys(Frontend *f, Type *record, Type *key) {
  if (key->kind == TYPE_UNION) {
    infer_record_keys(f, record, key->element);
    infer_record_keys(f, record, key->result);
    return;
  }
  Type *field = frontend_primitive(f, TYPE_UNKNOWN);
  if (key->kind == TYPE_LITERAL) {
    Symbol *member = property(f, record, key->name, field, 0);
    member->numeric_key = key->element->kind == ZX_NUMBER;
  } else if (key->kind == ZX_STRING) {
    record->element = field;
  } else if (key->kind == ZX_NUMBER) {
    record->number_index = field;
  } else if (key->kind == TYPE_SYMBOL) {
    record->symbol_index = field;
  }
}

static Type *infer_key_record(Frontend *f, Scope *scope, Node *formal, Node *arg,
                              Node *param) {
  Type *record = NULL;
  for (; formal && arg; formal = formal->next, arg = arg->next) {
    Node *key = formal->annotation;
    if (!key || key->kind != N_TYPE_KEYOF || key->a->kind != N_TYPE_NAME ||
        strcmp(key->a->text, param->text) || (arg->flags & F_SPREAD)) {
      continue;
    }
    Type *actual = arg->kind == N_STRING   ? frontend_written_literal(f, arg, ZX_STRING)
                   : arg->kind == N_NUMBER ? frontend_written_literal(f, arg, ZX_NUMBER)
                                           : frontend_infer(f, scope, arg);
    if (!actual || !frontend_property_key(actual)) {
      continue;
    }
    if (!record) {
      record = frontend_primitive(f, ZX_OBJECT);
    }
    infer_record_keys(f, record, actual);
  }
  return record;
}

/* When arguments give no candidate, the expected result takes precedence
 * over a default. An inferred return such as U | undefined has no syntax to
 * match, so peel its containers and compare the original parameter itself. */
static Type *contextual_argument(Frontend *f, Type *fn, Node *param, Type *context) {
  Node *decl = fn->syntax;
  Node *annotation = decl->kind == N_TYPE_FUNCTION ? decl->a : decl->annotation;
  if (annotation) {
    if (annotation->kind == N_TYPE_NAME && annotation->items &&
        context->kind == TYPE_UNION &&
        (context->element->kind == ZX_VOID || context->result->kind == ZX_VOID)) {
      context = check_without(f, context, ZX_VOID);
    }
    Type *found = infer_argument(f, decl->scope, annotation, param->text, context);
    /* The place can ask for an interface of the result: Stage<number> for Future<U>. */
    Type *result = fn->result ? frontend_expanded(fn->result) : NULL;
    return found || !result || result->kind != ZX_OBJECT || context->kind != ZX_OBJECT
               ? found
               : check_parameter_match(result, frontend_expanded(context), param);
  }
  Type *result = fn->result;
  if (result && result->kind == ZX_FUNCTION && context->kind == ZX_FUNCTION) {
    for (size_t i = 0; i < result->arity && i < context->arity; i++) {
      Type *input = result->parameters[i], *actual = context->parameters[i];
      while (input && actual && input->kind == ZX_ARRAY && actual->kind == ZX_ARRAY) {
        input = input->element;
        actual = actual->element;
      }
      if (input && input->syntax == param) {
        return actual;
      }
    }
    result = result->result;
    context = context->result;
  }
  for (unsigned depth = 0; result && context && depth < 64; depth++) {
    if (result->syntax == param) {
      return context;
    }
    if ((result->kind == ZX_ARRAY || result->kind == TYPE_PROMISE) &&
        result->kind == context->kind) {
      result = result->element;
      context = context->element;
    } else if (result->kind == TYPE_UNION &&
               (result->result->kind == ZX_VOID || result->result->kind == ZX_NULL)) {
      context = check_without(f, context, result->result->kind);
      result = result->element;
    } else if (result->kind == TYPE_UNION &&
               (result->element->kind == ZX_VOID || result->element->kind == ZX_NULL)) {
      context = check_without(f, context, result->element->kind);
      result = result->result;
    } else {
      break;
    }
  }
  return NULL;
}

/* A signature with a stricter minimum can supply the common call shape
 * when every one of its positions is accepted by the other signature.
 * In particular, a rest parameter on the more permissive side does not
 * grant the fixed-arity side additional arguments. */
static int common_call_shape(Type *candidate, Type *other) {
  if (candidate->required <= other->required || candidate->rest ||
      (!other->rest && candidate->arity > other->arity)) {
    return 0;
  }
  for (size_t i = 0; i < candidate->arity; i++) {
    Type *accepted = other->parameters[i < other->arity ? i : other->arity - 1];
    if (!check_assignable(candidate->parameters[i], accepted, 0)) {
      return 0;
    }
  }
  return 1;
}

/* Every selected signature has to accept the same arguments and receiver.
 * The result can come from either side. */
static Type *combine_signatures(Frontend *f, Type *left, Type *right) {
  Type *fn = frontend_primitive(f, ZX_FUNCTION);
  fn->result = frontend_union(f, left->result, right->result);
  fn->constructor = left->constructor && right->constructor;
  fn->callable_constructor = left->callable_constructor && right->callable_constructor;
  fn->abstract_constructor = left->abstract_constructor || right->abstract_constructor;
  fn->receiver = left->receiver && right->receiver
                     ? intersect_types(f, left->receiver, right->receiver, 0)
                 : left->receiver ? left->receiver
                                  : right->receiver;
  fn->intersection_receiver =
      fn->receiver && fn->receiver != left->receiver && fn->receiver != right->receiver;
  /* Library methods have no receiver type, only the need for one. A receiver that
   * class lowering inserts on both sides does not constrain the caller either. */
  fn->implicit_receiver =
      (left->implicit_receiver && right->implicit_receiver) ||
      (!fn->receiver && (left->implicit_receiver || right->implicit_receiver));
  Type *common = common_call_shape(left, right)   ? left
                 : common_call_shape(right, left) ? right
                                                  : NULL;
  if (common) {
    fn->required = common->required;
    fn->arity = common->arity;
    fn->parameters = common->parameters;
    return fn;
  }
  fn->required = left->required > right->required ? left->required : right->required;
  size_t l = left->arity - left->rest, r = right->arity - right->rest;
  fn->rest = left->rest || right->rest;
  fn->arity = (l > r ? l : r) + fn->rest;
  fn->parameters = source_alloc(&f->arena, fn->arity * sizeof *fn->parameters);
  for (size_t i = 0; i < fn->arity; i++) {
    Type *a = i < l ? left->parameters[i] : left->rest ? left->parameters[l] : NULL;
    Type *b = i < r ? right->parameters[i] : right->rest ? right->parameters[r] : NULL;
    fn->parameters[i] = a && b ? intersect_types(f, a, b, 0) : a ? a : b;
  }
  return fn;
}

static int same_input(Type *a, Type *b) {
  if (a == b) {
    return 1;
  }
  return a && b && check_assignable(a, b, 0) && check_assignable(b, a, 0);
}

static int same_signature_inputs(Type *a, Type *b) {
  if (a->arity != b->arity || a->required != b->required || a->rest != b->rest ||
      !same_input(a->receiver, b->receiver)) {
    return 0;
  }
  for (size_t i = 0; i < a->arity; i++) {
    if (!same_input(a->parameters[i], b->parameters[i])) {
      return 0;
    }
  }
  return 1;
}

/* Prefer the overloads shared by both alternatives. If only one side has
 * overloads and none coincide, pair each with the other side's signature. */
static Type *union_signature(Frontend *f, Type *type, int construct, unsigned depth) {
  if (!type || depth > 64) {
    return NULL;
  }
  if (type->kind != TYPE_UNION) {
    if (type->kind != ZX_FUNCTION) {
      return NULL;
    }
    if (type->next && type->syntax && type->syntax->kind == N_FUNCTION &&
        type->syntax->c) {
      type = type->next;
    }
    for (Type *part = type; part; part = part->next) {
      if (!part->result ||
          (construct ? !part->constructor
                     : part->constructor && !part->callable_constructor) ||
          (part->rest && !part->arity) ||
          (part->syntax && part->syntax->type_parameters &&
           (part->syntax->kind == N_TYPE_FUNCTION ||
            part->syntax->kind == N_FUNCTION))) {
        return NULL;
      }
    }
    return type;
  }
  Type *left = union_signature(f, type->element, construct, depth + 1);
  Type *right = union_signature(f, type->result, construct, depth + 1);
  if (!left || !right) {
    return NULL;
  }
  if (!left->next && !right->next) {
    return combine_signatures(f, left, right);
  }
  Type *head = NULL, **tail = &head;
  for (Type *a = left; a; a = a->next) {
    for (Type *b = right; b; b = b->next) {
      if (same_signature_inputs(a, b)) {
        *tail = combine_signatures(f, a, b);
        tail = &(*tail)->next;
        break;
      }
    }
  }
  if (head || (left->next && right->next)) {
    return head;
  }
  Type *single = left->next ? right : left;
  for (Type *part = left->next ? left : right; part; part = part->next) {
    *tail = combine_signatures(f, part, single);
    tail = &(*tail)->next;
  }
  return head;
}

Type *frontend_call_signatures(Frontend *f, Node *call, Type *target) {
  /* An implicit derived constructor forwards a rest array at runtime. Its
   * callers see the public signatures of the captured superclass, each
   * returning the derived instance. Keep the allocation function unchanged. */
  Node *decl = target && target->constructor ? target->syntax : NULL;
  Node *shape = decl && decl->kind == N_FUNCTION ? decl->annotation : NULL;
  Node *heritage = shape && shape->kind == N_TYPE_OBJECT ? shape->c : NULL;
  if (heritage && (heritage->flags & F_FORWARD_CONSTRUCTOR)) {
    Type *base = heritage->a->type;
    if (base && base->constructor) {
      if (base->next && base->syntax && base->syntax->kind == N_FUNCTION &&
          base->syntax->c) {
        base = base->next;
      }
      Type *signatures = NULL, **tail = &signatures;
      for (; base; base = base->next) {
        Type *signature = frontend_primitive(f, ZX_FUNCTION);
        *signature = *target;
        signature->syntax = NULL;
        signature->parameters = base->parameters;
        signature->arity = base->arity;
        signature->required = base->required;
        signature->rest = base->rest;
        *tail = signature;
        tail = &signature->next;
      }
      return signatures;
    }
  }
  /* A rest binding is one array in the function body. Its tuple positions
   * become separate arguments only while checking calls to that function. */
  if (target && target->kind == ZX_FUNCTION && target->rest && target->arity &&
      target->syntax && target->syntax->kind == N_FUNCTION && !target->next &&
      !target->syntax->type_parameters) {
    Node *rest = target->syntax->items;
    while (rest && rest->next) {
      rest = rest->next;
    }
    if (rest && (rest->flags & F_REST) && rest->type && rest->type->syntax &&
        rest->type->syntax->kind == N_TYPE_TUPLE) {
      Type *signature = frontend_primitive(f, ZX_FUNCTION);
      *signature = *target;
      signature->syntax = NULL; /* Already expanded when instantiating this call. */
      expand_tuple_parameters(f, signature, target->arity - 1, rest->type);
      return signature;
    }
  }
  if (target && target->kind == TYPE_UNION) {
    Type *combined = union_signature(f, target, call->flags & F_CONSTRUCT, 0);
    if (combined) {
      return combined;
    }
  }
  return target;
}

static Type *argument_tuple(Frontend *f, Scope *scope, Node *origin, Node *items,
                            int widen) {
  Node *tuple = source_node(origin->source, N_TYPE_TUPLE, origin->start);
  Node **tail = &tuple->items;
  for (Node *item = items; item; item = item->next) {
    if (item->flags & F_SPREAD) {
      return NULL;
    }
    Type *literal = widen ? NULL : argument_literal(f, item);
    *tail = source_node(origin->source, N_TYPE_NAME, item->start);
    Type *value = literal ? literal : frontend_infer(f, scope, item);
    (*tail)->type = widen ? frontend_widen(f, value) : value;
    tail = &(*tail)->next;
  }
  return frontend_type(f, scope, tuple);
}

/* A tuple union describes correlated argument lists. Select a complete
 * alternative before expanding positions, so the call cannot mix arms. */
static Type *rest_alternative(Type *rest, Type *args) {
  if (rest->kind == TYPE_UNION) {
    Type *left = rest_alternative(rest->element, args);
    return left ? left : rest_alternative(rest->result, args);
  }
  return check_assignable(args, rest, 0) ? rest : NULL;
}

static Type *call_rest(Frontend *f, Scope *scope, Node *call, size_t prefix,
                       Type *rest) {
  Node *item = call->items;
  while (item && prefix) {
    item = item->next;
    prefix--;
  }
  Type *args = item && !item->next && (item->flags & F_SPREAD)
                   ? frontend_infer(f, scope, item->a)
                   : argument_tuple(f, scope, call, item, 0);
  Type *selected = args ? rest_alternative(rest, args) : NULL;
  if (!selected && !prefix && !item && call->kind == N_CALL && f->checking) {
    /* No argument node exists for the ordinary argument comparison. */
    source_diagnostic(
        call->source, call->start,
        "TS2345: Empty argument list is not assignable to the rest parameter.");
  }
  return selected;
}

/* Const parameters infer a finite tuple from an array literal or a list
 * of rest arguments. Preserve each element's literal type until the full
 * tuple has been compared with its constraint. */
static Type *infer_const_argument(Frontend *f, Scope *scope, Node *formal, Node *param,
                                  Node *actual) {
  Node *pattern = formal->annotation;
  if (pattern && pattern->kind == N_TYPE_FUNCTION &&
      bare_parameter(pattern->a, param->text)) {
    return callback_literal(f, actual);
  }
  if (actual && actual->kind == N_OBJECT && !(formal->flags & F_REST) &&
      (bare_parameter(pattern, param->text) ||
       (pattern && pattern->kind == N_TYPE_INTERSECTION &&
        (bare_parameter(pattern->a, param->text) ||
         bare_parameter(pattern->b, param->text))))) {
    return infer_constant(f, scope, actual);
  }
  if (!pattern || (!(formal->flags & F_REST) &&
                   (!actual || actual->kind != N_ARRAY || actual->b))) {
    return NULL;
  }
  if (pattern->kind != N_TYPE_TUPLE &&
      (pattern->kind != N_TYPE_NAME || strcmp(pattern->text, param->text))) {
    return NULL;
  }
  Type *tuple = argument_tuple(f, scope, formal,
                               formal->flags & F_REST ? actual : actual->items, 0);
  if (tuple && (!param->annotation || (param->annotation->flags & F_READONLY))) {
    tuple->readonly_array = 1;
    tuple->syntax->flags |= F_READONLY;
  }
  return frontend_kept(f, infer_argument(f, scope, pattern, param->text, tuple));
}

/* A fresh object argument retains literal discriminants for branch selection.
 * Its ordinary property types still supply widened payload candidates. */
static Type *inference_value(Frontend *f, Scope *scope, Node *argument) {
  /* Unlike an evolving local, an empty array argument has no elements
   * from which to infer anything wider than never. */
  if (argument->kind == N_ARRAY && !argument->items && !argument->b) {
    return array(f, frontend_primitive(f, TYPE_NEVER));
  }
  Type *value = frontend_infer(f, scope, argument);
  if (argument->kind == N_OBJECT && value->kind == ZX_OBJECT) {
    Type *fresh = frontend_primitive(f, ZX_OBJECT);
    *fresh = *value;
    fresh->syntax = argument;
    return fresh;
  }
  return value;
}

/* Object literals in a common inference candidate keep their individual
 * shapes. A property absent in one branch is optional and undefined there.
 * Only the fresh copies made by inference_value are extended. */
static void complete_literal(Frontend *f, Type *object, Type *other) {
  for (Symbol *field = other->properties; field; field = field->next) {
    Symbol *own = object->properties;
    while (own && strcmp(own->name, field->name)) {
      own = own->next;
    }
    if (!own) {
      property(f, object, field->name, frontend_undefined(f), 1);
    }
  }
}

/* Normalize only fresh object literals. A named value or a spread must not
 * acquire optional properties from the other elements of the array. */
typedef struct LiteralBranch {
  Type *object;
  Node *literal;
  struct LiteralBranch *next;
} LiteralBranch;

static Type *literal_branches(Frontend *f, Scope *scope, Node *item,
                              LiteralBranch **list) {
  if (!item || (item->flags & F_SPREAD)) {
    return NULL;
  }
  if (item->kind == N_CONDITIONAL) {
    Type *left = literal_branches(f, scope, item->b, list);
    Type *right = literal_branches(f, scope, item->c, list);
    return left && right ? frontend_union(f, left, right) : NULL;
  }
  if (item->kind != N_OBJECT) {
    return NULL;
  }
  for (Node *p = item->items; p; p = p->next) {
    if ((p->flags & F_SPREAD) || p->b) {
      return NULL;
    }
  }
  Type *fresh = inference_value(f, scope, item);
  if (fresh->kind != ZX_OBJECT) {
    return NULL;
  }
  LiteralBranch *branch = source_alloc(&f->arena, sizeof *branch);
  *branch = (LiteralBranch){fresh, item, *list};
  *list = branch;
  return fresh;
}

static void normalize_branches(Frontend *f, Scope *scope, LiteralBranch *list) {
  if (!list || !list->next) {
    return;
  }
  Type keys = {0};
  for (LiteralBranch *b = list; b; b = b->next) {
    complete_literal(f, &keys, b->object);
  }
  for (Symbol *key = keys.properties; key; key = key->next) {
    LiteralBranch *children = NULL;
    for (LiteralBranch *b = list; b; b = b->next) {
      for (Node *p = b->literal->items; p; p = p->next) {
        if (!p->text || strcmp(p->text, key->name) || !p->a ||
            (p->a->kind != N_OBJECT && p->a->kind != N_CONDITIONAL)) {
          continue;
        }
        LiteralBranch *branch = children;
        Type *nested = literal_branches(f, scope, p->a, &branch);
        if (nested) {
          children = branch;
          /* Preserve the original property's symbol and the rest of its list. */
          Symbol **link = &b->object->properties;
          while (*link) {
            Symbol *copy = source_alloc(&f->arena, sizeof *copy);
            *copy = **link;
            *link = copy;
            if (!strcmp(copy->name, key->name)) {
              copy->type = nested;
              break;
            }
            link = &copy->next;
          }
        }
      }
    }
    normalize_branches(f, scope, children);
  }
  for (LiteralBranch *b = list; b; b = b->next) {
    complete_literal(f, b->object, &keys);
  }
}

Type *frontend_literal_candidates(Frontend *f, Scope *scope, Node *items) {
  if (!items || !items->next ||
      (items->kind != N_OBJECT && items->kind != N_CONDITIONAL)) {
    return NULL;
  }
  LiteralBranch *list = NULL;
  Type *result = NULL;
  for (Node *item = items; item; item = item->next) {
    Type *branch = literal_branches(f, scope, item, &list);
    if (!branch) {
      return NULL;
    }
    result = frontend_union(f, result, branch);
  }
  normalize_branches(f, scope, list);
  return result;
}

/* Repeated bare T parameters contribute to a single common type. Null and
 * undefined are added after finding the non-nullish candidate. Unrelated
 * primitive families still conflict at the first incompatible argument. */
static Type *direct_candidates(Frontend *f, Scope *scope, Node *formal, Node *arg,
                               Node *param, Type *first) {
  Type *value = NULL, *nullish = NULL, *objects = NULL;
  Type *written = NULL; /* All literals so far, while VALUE comes from them only. */
  Type keys = {0};
  for (; formal && arg; formal = formal->next, arg = arg->next) {
    Node *pattern = formal->annotation;
    if (!first && (!bare_parameter(pattern, param->text) || (arg->flags & F_SPREAD))) {
      continue;
    }
    Type *item = first ? first : inference_value(f, scope, arg);
    first = NULL;
    if (item->kind == TYPE_ANY) {
      return item;
    }
    Type *literal = argument_literal(f, arg);
    if (literal && value && !written && check_assignable(literal, value, 0)) {
      continue;
    }
    if (written && !literal && check_assignable(written, item, 0)) {
      value = NULL; /* A declared type that has them all. */
    }
    written =
        literal && (written || !value) ? frontend_union(f, written, literal) : NULL;
    if (item->kind == ZX_NULL || item->kind == ZX_VOID) {
      nullish = check_union(f, nullish, item);
    } else if (arg->kind == N_OBJECT && item->kind == ZX_OBJECT) {
      complete_literal(f, &keys, item);
      objects = frontend_union(f, objects, item);
    } else if (!value ||
               (value->kind == TYPE_LITERAL && value->result &&
                item->kind == frontend_kind(value)) ||
               (!check_assignable(item, value, 0) &&
                check_assignable(value, item, 0))) {
      value = item;
    }
  }
  if (objects && !value) {
    if (objects->kind == TYPE_UNION) {
      for (Type *part = objects;; part = part->element) {
        complete_literal(f, part->kind == TYPE_UNION ? part->result : part, &keys);
        if (part->kind != TYPE_UNION) {
          break;
        }
      }
    }
    value = objects;
  }
  return check_union(f, value, nullish);
}

/* Explicit callback input types are contravariant candidates. Prefer a
 * narrower input when a value candidate would make the callback unsafe.
 * A generic callback's own binder cannot escape into the outer call. */
static Type *callback_input(Frontend *f, Scope *scope, Node *formal, Node *arg,
                            const char *param, Type *value) {
  Type *input = NULL;
  for (; formal && arg; formal = formal->next, arg = arg->next) {
    Node *pattern = formal->annotation;
    if (!pattern || pattern->kind != N_TYPE_FUNCTION || (arg->flags & F_SPREAD) ||
        (arg->kind != N_FUNCTION && needs_callback_context(arg))) {
      continue;
    }
    Node *actual = arg->kind == N_FUNCTION ? arg->items : NULL;
    size_t index = 0;
    for (Node *p = pattern->items; p; p = p->next, index++) {
      Node *input_node = actual;
      if (actual) {
        actual = actual->next;
      }
      if ((p->flags & F_REST) || !bare_parameter(p->annotation, param) ||
          (input_node && ((!input_node->annotation && !input_node->b) ||
                          (index && (input_node->flags & F_REST))))) {
        continue;
      }
      Type *fn = frontend_infer(f, scope, arg);
      if (fn->kind != ZX_FUNCTION || fn->next || index >= fn->arity) {
        continue;
      }
      Type *candidate = fn->parameters[index];
      if (!signature_variable(fn, candidate) && candidate->kind != TYPE_ANY &&
          (!input || check_assignable(candidate, input, 0))) {
        input = candidate;
      }
    }
  }
  return input && (!value || !check_assignable(value, input, 0)) ? input : value;
}

/* An unannotated parameter initialized with a class has both static and
 * instance members. Use the declaration's resolved type parameter identities. */
static Type *infer_default_members(Frontend *f, Type *pattern, Type *value,
                                   Node *param) {
  if (pattern->kind == TYPE_UNION) {
    Type *candidate = infer_default_members(f, pattern->element, value, param);
    return candidate ? candidate
                     : infer_default_members(f, pattern->result, value, param);
  }
  for (Symbol *p = pattern->properties; p; p = p->next) {
    if (p->type && p->type->syntax == param) {
      Type *candidate = check_property(f, value, p->name);
      if (candidate) {
        return candidate;
      }
    }
  }
  if (pattern->constructor && value->constructor && pattern->result && value->result) {
    return infer_default_members(f, pattern->result, value->result, param);
  }
  return NULL;
}

/* A generic union has a common type argument list only when all of the
 * binders agree on arity and constraints. Their local names may differ. */
static int compatible_binders(Type *a, Type *b) {
  if (a->kind != ZX_FUNCTION || b->kind != ZX_FUNCTION || a->next || b->next ||
      a->constructor || b->constructor || !a->syntax || !b->syntax ||
      !a->syntax->type_parameters || !b->syntax->type_parameters ||
      (a->syntax->kind != N_FUNCTION && a->syntax->kind != N_TYPE_FUNCTION) ||
      (b->syntax->kind != N_FUNCTION && b->syntax->kind != N_TYPE_FUNCTION)) {
    return 0;
  }
  Node *left = a->syntax->type_parameters, *right = b->syntax->type_parameters;
  for (; left && right; left = left->next, right = right->next) {
    if (!!left->annotation != !!right->annotation || !!left->a != !!right->a ||
        (left->annotation &&
         !same_input(left->annotation->type, right->annotation->type))) {
      return 0;
    }
  }
  return !left && !right;
}

static Type *instantiate_signature(Frontend *, Scope *, Node *, Type *, Type *, Type *,
                                   ArgumentCheck);

static int explicit_arity(Type *signature, Node *args) {
  Node *decl = signature->syntax;
  return decl && (decl->kind == N_FUNCTION || decl->kind == N_TYPE_FUNCTION) &&
         decl->type_parameters && check_type_arity(decl, NULL, args);
}

Type *frontend_explicit_candidate(Frontend *f, Scope *scope, Node *call,
                                  Type *signature) {
  if (!explicit_arity(signature, call->a->annotation)) {
    return NULL;
  }
  return instantiate_signature(f, scope, call, signature, NULL, NULL, PROBE_ARGUMENTS);
}

Type *frontend_instantiate_call(Frontend *f, Scope *scope, Node *call, Type *fn,
                                Type *context) {
  fn = frontend_call_signatures(f, call, fn);
  if (fn && fn->kind == TYPE_UNION && !(call->flags & F_CONSTRUCT) &&
      compatible_binders(fn->element, fn->result)) {
    /* Infer in each declaration's own scope before intersecting the
     * required value parameters and joining the possible results. */
    Type *a = instantiate_signature(f, scope, call, fn->element, context, NULL,
                                    CALL_ARGUMENTS);
    if (a->kind != ZX_FUNCTION) {
      return a;
    }
    /* The shared explicit argument list has already been checked against
     * these constraints under the first declaration's parameter names. */
    Type *b = instantiate_signature(f, scope, call, fn->result, context, NULL,
                                    SHARED_ARGUMENTS);
    return b->kind == ZX_FUNCTION ? combine_signatures(f, a, b) : b;
  }
  Type *failure_result = NULL;
  /* Try viable signatures in declaration order. For an invalid call, use
   * the last candidate with matching arity for the argument error. When no
   * arity fits, use the closest interval to locate the first excess argument. */
  if (fn && fn->kind == ZX_FUNCTION && fn->next &&
      !(call->flags & F_FORWARD_CONSTRUCTOR)) {
    if (fn->syntax && fn->syntax->kind == N_FUNCTION && fn->syntax->c) {
      fn = fn->next;
    }
    size_t count = 0;
    int spread = 0;
    for (Node *arg = call->items; arg; arg = arg->next) {
      Type *value = (arg->flags & F_SPREAD) && arg->a ? arg->a->type : NULL;
      count += value && value->syntax && value->syntax->kind == N_TYPE_TUPLE
                   ? value->arity
                   : 1;
      spread |= !!(arg->flags & F_SPREAD);
    }
    Type *by_arity = NULL, *selected = NULL, *invalid = NULL, *assignable = NULL;
    Type *possible = NULL;
    size_t given = 0;
    for (Node *arg = call->items; arg; arg = arg->next) {
      given++;
    }
    Type **operations = source_alloc(&f->arena, (given + 1) * sizeof *operations);
    Node *explicit_args = call->a->annotation;
    size_t closest = 0;
    for (Type *signature = fn; signature && !selected; signature = signature->next) {
      size_t distance = count < signature->required ? signature->required - count
                        : !signature->rest && count > signature->arity
                            ? count - signature->arity
                            : 0;
      Type *candidate = signature;
      if (explicit_args) {
        if (!explicit_arity(signature, explicit_args)) {
          continue;
        }
        /* Compare against the substituted parameter list. A failed bound
         * disqualifies this overload without diagnosing a speculative call. */
        if (!distance) {
          candidate = frontend_explicit_candidate(f, scope, call, signature);
          if (!candidate) {
            invalid = signature;
            continue;
          }
        }
      }
      if (!by_arity || !distance || distance < closest) {
        by_arity = signature;
        closest = distance;
      }
      int assignable_only = 0, doubtful = 0;
      if (!distance &&
          (spread || overload_accepts(f, scope, call, candidate, operations,
                                      &assignable_only, &doubtful))) {
        if (!assignable_only) {
          selected = candidate;
        } else if (!assignable) {
          assignable = candidate;
        }
      } else if (doubtful && !possible) {
        possible = candidate;
      }
    }
    if (!selected) {
      selected = assignable ? assignable : possible;
    }
    if (!selected && invalid && (!by_arity || closest)) {
      by_arity = invalid;
    }
    if (!selected && !by_arity && explicit_args) {
      size_t total = 0;
      for (Type *part = fn; part; part = part->next) {
        size_t arity = 0;
        for (Node *p = part->syntax ? part->syntax->type_parameters : NULL; p;
             p = p->next) {
          arity++;
        }
        if (arity > total) {
          total = arity;
          by_arity = part;
        }
      }
    }
    if (!selected && by_arity && !closest && !invalid) {
      /* The last applicable arity locates the argument error, but its return
       * type alone cannot describe the failed call. Intersect the overload
       * results, or instantiate the first candidate for a generic set. */
      Type *first = NULL;
      int generic = 0;
      for (Type *part = fn; part; part = part->next) {
        if (count < part->required || (!part->rest && count > part->arity)) {
          continue;
        }
        if (!first) {
          first = part;
        }
        generic |= part->syntax && part->syntax->type_parameters;
      }
      if (first && first != by_arity) {
        if (generic &&
            (!explicit_args || !first->syntax || !first->syntax->type_parameters ||
             check_type_arity(first->syntax, NULL, explicit_args))) {
          Type isolated = *first;
          isolated.next = NULL;
          failure_result =
              frontend_instantiate_call(f, scope, call, &isolated, context)->result;
        } else if (!generic) {
          failure_result = first->result;
          for (Type *part = first->next; part; part = part->next) {
            if (count >= part->required && (part->rest || count <= part->arity)) {
              if (!failure_result || !part->result) {
                failure_result = NULL;
                break;
              }
              failure_result = intersect_types(f, failure_result, part->result, 0);
            }
          }
        }
      }
    }
    if (selected || by_arity) {
      fn = selected ? selected : by_arity;
    }
  }
  if (!fn || fn->kind != ZX_FUNCTION || !fn->syntax ||
      (fn->syntax->kind != N_FUNCTION && fn->syntax->kind != N_TYPE_FUNCTION) ||
      !fn->syntax->type_parameters) {
    if (fn && fn->kind == ZX_FUNCTION && fn->rest && fn->arity && fn->syntax) {
      Node *param = fn->syntax->items;
      while (param && param->next) {
        param = param->next;
      }
      Type *rest = fn->parameters[fn->arity - 1];
      if (param && param->annotation && param->annotation->type == rest &&
          rest->kind == TYPE_UNION && frontend_kind(rest) == ZX_ARRAY) {
        Type *selected = call_rest(f, scope, call, fn->arity - 1, rest);
        if (selected) {
          Type *copy = frontend_primitive(f, ZX_FUNCTION);
          *copy = *fn;
          copy->syntax = NULL;
          if (selected->syntax && selected->syntax->kind == N_TYPE_TUPLE) {
            expand_tuple_parameters(f, copy, fn->arity - 1, selected);
          } else {
            copy->parameters =
                source_alloc(&f->arena, fn->arity * sizeof *copy->parameters);
            memcpy(copy->parameters, fn->parameters,
                   fn->arity * sizeof *copy->parameters);
            copy->parameters[fn->arity - 1] = selected->element;
          }
          fn = copy;
        }
      }
    }
    if (failure_result) {
      Type *copy = frontend_primitive(f, ZX_FUNCTION);
      *copy = *fn;
      copy->result = failure_result;
      return copy;
    }
    return fn;
  }
  return instantiate_signature(f, scope, call, fn, context, failure_result,
                               CALL_ARGUMENTS);
}

/* An unresolved forward bound can itself have a bound. Follow only bare
 * variables of this signature, stopping at an actual argument or a structured
 * constraint. A chain cannot have more distinct links than there are binders. */
static Type *inferred_bound(Frontend *f, Scope *local, Node *param) {
  Node *bound = param->annotation;
  for (Node *link = local->owner->type_parameters;
       link && bound->kind == N_TYPE_NAME && !bound->items; link = link->next) {
    Symbol *ref = frontend_find(local, bound->text, 1);
    if (!ref || ref->scope != local || !ref->declaration ||
        ref->declaration->kind != N_TYPE_PARAMETER || !ref->declaration->annotation ||
        ref->type->kind != TYPE_UNKNOWN || ref->type->syntax) {
      break;
    }
    bound = ref->declaration->annotation;
  }
  return frontend_type(f, local, copy_type_syntax(f, bound));
}

/* Whether a call gives a value of type PARAM itself, or a union with it. */
static int returns_parameter(const Node *annotation, const Type *result,
                             const char *param) {
  if (!annotation) {
    return result && result->syntax && result->syntax->kind == N_TYPE_PARAMETER &&
           !strcmp(result->syntax->text, param);
  }
  return annotation->kind == N_TYPE_UNION
             ? returns_parameter(annotation->a, result, param) ||
                   returns_parameter(annotation->b, result, param)
             : bare_parameter(annotation, param);
}

/* The initial inference of an arrow precedes the enclosing call's type
 * arguments. Re-evaluate expression operators with the now known tuple
 * slots, leaving the original nodes available for contextual checking. */
static Node *tuple_callback_expression(Frontend *f, Node *expr, Node *params,
                                       Type *tuple) {
  if (!expr) {
    return NULL;
  }
  if (expr->kind == N_NAME) {
    size_t i = 0;
    for (Node *p = params; p && i < tuple->arity; p = p->next, i++) {
      if (!p->annotation && !(p->flags & F_REST) && p->a && p->a->kind == N_NAME &&
          !strcmp(p->a->text, expr->text)) {
        Node *slot = source_node(expr->source, N_NAME, expr->start);
        slot->type = frontend_index_type(f, tuple, i);
        return slot;
      }
    }
  }
  if (expr->kind != N_BINARY && expr->kind != N_CONDITIONAL) {
    return expr;
  }
  Node *copy = source_node(expr->source, expr->kind, expr->start);
  *copy = *expr;
  copy->type = NULL;
  copy->a = tuple_callback_expression(f, expr->a, params, tuple);
  copy->b = tuple_callback_expression(f, expr->b, params, tuple);
  copy->c = tuple_callback_expression(f, expr->c, params, tuple);
  return copy;
}

/* Count supplied positions, including fixed spreads. An open spread can
 * only be split after reaching a callback's own unbounded rest. */
static size_t supplied_width(Frontend *f, Scope *scope, Node *args, Type *fn) {
  size_t width = 0;
  for (Node *arg = args; arg; arg = arg->next) {
    if (!(arg->flags & F_SPREAD)) {
      width++;
      continue;
    }
    Type *spread = frontend_infer(f, scope, arg->a);
    if (!spread->syntax || spread->syntax->kind != N_TYPE_TUPLE || spread->rest) {
      return fn && fn->rest && width + 1 >= fn->arity ? fn->arity : SIZE_MAX;
    }
    width += spread->arity;
  }
  return width;
}

/* In (...args: [...A, ...B]) the following ...a: A tells us how many
 * callback parameters belong to A. An open rest remains available in B
 * even after some of its elements have been supplied. */
static Type *infer_callback_split(Frontend *f, Scope *scope, Node *formal, Node *args,
                                  Type *fn, const char *param) {
  Node *input = formal->annotation->items;
  Node *list = input && (input->flags & F_REST) ? input->annotation : NULL;
  Node *left = list && list->kind == N_TYPE_TUPLE ? list->items : NULL;
  Node *right = left ? left->next : NULL;
  if (!right || right->next || !(left->flags & F_REST) || !(right->flags & F_REST) ||
      !left->a || left->a->kind != N_TYPE_NAME || !right->a ||
      right->a->kind != N_TYPE_NAME ||
      !bare_parameter(formal->next->annotation, left->a->text) ||
      (!bare_parameter(left->a, param) && !bare_parameter(right->a, param)) ||
      !strcmp(left->a->text, right->a->text) || fn->rest_tail || fn->next) {
    return NULL;
  }
  size_t fixed = fn->arity - fn->rest, width = supplied_width(f, scope, args, fn);
  if (width == SIZE_MAX) {
    return NULL;
  }
  if (bare_parameter(right->a, param)) {
    return frontend_parameter_tuple(f, input, fn, width < fixed ? width : fixed);
  }
  Type prefix = *fn;
  if (width <= fixed) {
    prefix.arity = width;
    prefix.rest = 0;
  }
  return frontend_parameter_tuple(f, input, &prefix, 0);
}

/* For a method on Container<[...P, ...S]>, ...args: P fixes the split
 * point. Both halves come from the receiver so a bad supplied argument
 * is diagnosed at its position and cannot change the receiver's type. */
static Type *receiver_tuple_part(Frontend *f, Scope *scope, Node *decl, Type *receiver,
                                 Node *args, const char *param) {
  Node *pattern = decl->items->annotation, *rest = decl->items->next;
  if (!pattern || pattern->kind != N_TYPE_NAME || !rest || !(rest->flags & F_REST) ||
      !receiver->scope || !receiver->scope->owner) {
    return NULL;
  }
  Symbol *alias = frontend_resolve(frontend_find(decl->scope, pattern->text, 1));
  if (!alias || alias->declaration != receiver->scope->owner) {
    return NULL;
  }
  Node *formal = alias->declaration->type_parameters;
  for (Node *item = pattern->items; item && formal;
       item = item->next, formal = formal->next) {
    Node *left = item->kind == N_TYPE_TUPLE ? item->items : NULL;
    Node *right = left ? left->next : NULL;
    if (!right || right->next || !(left->flags & F_REST) || !(right->flags & F_REST) ||
        !left->a || left->a->kind != N_TYPE_NAME || !right->a ||
        right->a->kind != N_TYPE_NAME || !strcmp(left->a->text, right->a->text) ||
        !bare_parameter(rest->annotation, left->a->text) ||
        (!bare_parameter(left->a, param) && !bare_parameter(right->a, param))) {
      continue;
    }
    Symbol *binding = frontend_find(receiver->scope, formal->text, 1);
    Type *list = binding ? binding->type : NULL;
    if (!list || !list->syntax || list->syntax->kind != N_TYPE_TUPLE || list->rest) {
      return NULL;
    }
    size_t width = supplied_width(f, scope, args, NULL);
    if (width == SIZE_MAX) {
      return NULL;
    }
    return bare_parameter(left->a, param)
               ? tuple_range(f, list, left, 0, width)
               : tuple_range(f, list, right, width, list->arity);
  }
  return NULL;
}

/* A generic call without arguments, such as toList() in collect(toList()), takes its
 * types from the parameter FORMAL that it is passed to. The parameters of the outer
 * call from PARAM on have no types yet and say nothing about it. */
static Type *nested_result(Frontend *f, Scope *scope, Scope *local, Node *param,
                           Node *formal, Node *actual) {
  if (!formal || !actual || actual->kind != N_CALL || actual->items ||
      actual->a->annotation || (actual->flags & F_CONSTRUCT)) {
    return NULL;
  }
  Type *inner = frontend_infer(f, scope, actual->a);
  if (!inner || inner->kind != ZX_FUNCTION || inner->next || !inner->syntax ||
      !inner->syntax->type_parameters) {
    return NULL;
  }
  Scope *known = frontend_scope(f, local, NULL);
  for (; param; param = param->next) {
    bind_type_argument(f, known, param, frontend_primitive(f, TYPE_UNKNOWN));
  }
  Type *expected = frontend_type(f, known, copy_type_syntax(f, formal));
  return frontend_instantiate_call(f, scope, actual, inner, expected)->result;
}

static Type *instantiate_signature(Frontend *f, Scope *scope, Node *call, Type *fn,
                                   Type *context, Type *failure_result,
                                   ArgumentCheck mode) {
  Node *decl = fn->syntax;
  Scope *local = frontend_scope(f, decl->scope, decl);
  Type *receiver = frontend_call_receiver(f, scope, call);
  if (receiver) {
    frontend_declare(f, local, "this", decl, 1)->type = receiver;
  }
  Node *argument = call->a->annotation;
  if (argument && !check_type_arity(decl, call, argument)) {
    return frontend_primitive(f, TYPE_ANY);
  }
  /* Each type parameter visits the first actual. Its fresh inference
   * shape is independent of the parameter, unlike tuple candidates. */
  Type *first_source = NULL;
  int contextual_function = context && context->kind == ZX_FUNCTION && fn->result &&
                            fn->result->kind == ZX_FUNCTION;
  for (Node *param = decl->type_parameters; param; param = param->next) {
    Type *value = NULL;
    if (argument) {
      value = frontend_type(f, scope, argument);
      argument = argument->next;
    } else if (!call->a->annotation) {
      Type *deferred = NULL;
      Node *actual = call->items;
      Node *first = fn->receiver ? decl->items->next : decl->items;
      if (fn->receiver && !fn->implicit_receiver && receiver && decl->items) {
        value = receiver_tuple_part(f, scope, decl, receiver, actual, param->text);
      }
      for (Node *p = value ? NULL : first; p; p = p->next, actual = actual->next) {
        if ((param->flags & F_CONST) &&
            (value = infer_const_argument(f, scope, p, param, actual))) {
          break;
        }
        if (p->flags & F_REST) {
          /* Preserve argument positions when inferring [...T, Last]. The
           * suffix is not an inference candidate for the variadic prefix.
           * A callback without parameter types gets its input from T's bound. */
          Node *rest = NULL;
          size_t prefix = 0;
          if (p->annotation && p->annotation->kind == N_TYPE_TUPLE) {
            rest = p->annotation->items;
            while (rest &&
                   !(rest->kind == N_TYPE_TUPLE_ITEM && (rest->flags & F_REST))) {
              rest = rest->next;
              prefix++;
            }
          }
          if ((rest && rest->next && bare_parameter(rest->a, param->text)) ||
              (bare_parameter(p->annotation, param->text) && param->annotation &&
               param->annotation->kind == N_TYPE_ARRAY)) {
            Type *args = argument_tuple(f, scope, p, actual, 1);
            if (args) {
              value = rest ? tuple_middle(f, args, rest, prefix) : args;
              Type *bound = param->annotation ? inferred_bound(f, local, param) : NULL;
              if (bound && bound->kind == ZX_ARRAY && bound->element &&
                  bound->element->kind == ZX_FUNCTION) {
                Node *arg = actual;
                for (size_t i = 0; arg && i < prefix; i++) {
                  arg = arg->next;
                }
                Node *tuple = value->syntax;
                int changed = 0;
                for (Node *slot = tuple->items; arg && slot;
                     slot = slot->next, arg = arg->next) {
                  if (needs_callback_context(arg)) {
                    slot->type = bound->element;
                    changed = 1;
                  }
                }
                if (changed) {
                  tuple->type = NULL;
                  value = frontend_type(f, scope, tuple);
                }
              }
              break;
            }
          }
          if (p->annotation && p->annotation->kind == N_TYPE_UNION &&
              frontend_kind(p->annotation->type) == ZX_ARRAY) {
            Type *tuple = argument_tuple(f, scope, p, actual, 0);
            if (tuple) {
              value = infer_argument(f, decl->scope, p->annotation, param->text, tuple);
              break;
            }
          }
          /* Infer against the array formed by the remaining arguments. A
           * spread contributes its iterator element, not its container. */
          Type *element = NULL;
          if (direct_rest_parameter(p->annotation, param->text)) {
            element = frontend_literal_candidates(f, scope, actual);
            if (!element && actual && actual->next &&
                (actual->kind == N_OBJECT || actual->kind == N_NAME)) {
              /* A nonliteral record fixes T before fresh literals are checked
               * against it, in either argument order. */
              Type *fixed = NULL;
              int literal = 0;
              for (Node *arg = actual; arg; arg = arg->next) {
                if (arg->flags & F_SPREAD) {
                  fixed = NULL;
                  break;
                }
                if (arg->kind == N_OBJECT) {
                  literal = 1;
                  continue;
                }
                Type *record = frontend_infer(f, scope, arg);
                if (record->kind != ZX_OBJECT || !record->properties ||
                    (fixed && fixed != record)) {
                  fixed = NULL;
                  break;
                }
                fixed = record;
              }
              if (literal && fixed) {
                element = fixed;
                /* Prefer a wider candidate only when it accounts for every
                 * named property. Dropping keys would hide missing fields. */
                for (Node *arg = actual; arg; arg = arg->next) {
                  if (arg->kind != N_OBJECT) {
                    continue;
                  }
                  Type *candidate = frontend_infer(f, scope, arg);
                  if (!check_assignable(element, candidate, 0)) {
                    continue;
                  }
                  Symbol *field = element->properties;
                  while (field && check_property(f, candidate, field->name)) {
                    field = field->next;
                  }
                  if (!field) {
                    element = candidate;
                  }
                }
              }
            }
            if (element) {
              actual = NULL;
            }
          }
          for (; actual; actual = actual->next) {
            Type *item = frontend_infer(f, scope, actual);
            /* Unrelated primitive families do not form a common inference
             * candidate. Keep the first family; argument checking then
             * diagnoses the incompatible argument instead of widening T. */
            int previous_family = element ? inference_primitive(element) : 0;
            int family = inference_primitive(item);
            if (previous_family && family && previous_family != family &&
                direct_rest_parameter(p->annotation, param->text)) {
              continue;
            }
            element = element ? frontend_union(f, element, item) : item;
          }
          if (element || !param->a) {
            value = infer_argument(
                f, decl->scope, p->annotation, param->text,
                array(f, element ? element : frontend_primitive(f, TYPE_UNKNOWN)));
          }
          break;
        }
        if (!actual) {
          break;
        }
        /* A tuple constraint makes a fresh array literal positional before
         * inference. Ordinary mutable elements still widen independently. */
        Type *source = NULL;
        if (actual->kind == N_ARRAY && !actual->b && p->annotation &&
            (p->annotation->kind == N_TYPE_TUPLE ||
             (param->annotation && param->annotation->kind == N_TYPE_TUPLE &&
              bare_parameter(p->annotation, param->text)))) {
          source = argument_tuple(f, scope, actual, actual->items, 1);
        }
        int nested = 0;
        if (!source) {
          source = nested_result(f, scope, local, param, p->annotation, actual);
          nested = source != NULL;
        }
        if (!source && actual == call->items) {
          if (!first_source) {
            first_source = inference_value(f, scope, actual);
          }
          source = first_source;
        } else if (!source) {
          source = inference_value(f, scope, actual);
        }
        if (p->annotation && p->annotation->kind == N_TYPE_FUNCTION &&
            needs_callback_context(actual)) {
          int depends = 0;
          for (Node *input = p->annotation->items; input; input = input->next) {
            depends |= bare_parameter(input->annotation, param->text);
          }
          if (!depends) {
            Node *input = p->annotation->items;
            Type *output = source->kind == ZX_FUNCTION
                               ? callback_result(local, p->annotation, source)
                               : NULL;
            if (actual->kind == N_FUNCTION && !actual->annotation &&
                !(actual->flags & F_ASYNC) && actual->a && actual->a->kind != N_BLOCK &&
                input && (input->flags & F_REST) && input->annotation &&
                input->annotation->kind == N_TYPE_NAME) {
              Symbol *binding = frontend_find(local, input->annotation->text, 1);
              Type *tuple = binding && binding->scope == local ? binding->type : NULL;
              if (tuple && tuple->syntax && tuple->syntax->kind == N_TYPE_TUPLE &&
                  !tuple->rest) {
                Node *body =
                    tuple_callback_expression(f, actual->a, actual->items, tuple);
                if (body != actual->a) {
                  output = frontend_infer(f, actual->scope, body);
                }
              }
            }
            /* A forwarding lambda passes its contextual input through the
             * inner generic signature before providing a result candidate. */
            if (contextual_function && input && !input->next &&
                bare_parameter(p->annotation->a, param->text) &&
                actual->kind == N_FUNCTION && !actual->annotation &&
                !(actual->flags & F_ASYNC) && actual->a && actual->a->kind == N_CALL &&
                !actual->a->a->annotation && actual->a->items &&
                actual->a->items->symbol && !actual->a->items->next &&
                actual->a->items->kind == N_NAME && actual->items && actual->items->a &&
                actual->a->items->symbol == actual->items->a->symbol &&
                input->annotation && input->annotation->kind == N_TYPE_NAME) {
              Type *inner = frontend_infer(f, actual->scope, actual->a->a);
              Symbol *binding = frontend_find(local, input->annotation->text, 1);
              if (binding && binding->scope == local && binding->type && !inner->next &&
                  inner->kind == ZX_FUNCTION && inner->arity == 1 && inner->syntax &&
                  inner->syntax->type_parameters) {
                Type target = {.kind = ZX_FUNCTION,
                               .arity = 1,
                               .parameters = &binding->type,
                               .result =
                                   output ? output : frontend_primitive(f, ZX_VOID)};
                output = align_signature(f, inner, &target)->result;
              }
            }
            Type *candidate =
                source->kind == ZX_FUNCTION
                    ? infer_argument(f, local, p->annotation->a, param->text, output)
                    : infer_argument(f, local, p->annotation, param->text, source);
            if (candidate && (!deferred || candidate->kind == ZX_NULL ||
                              candidate->kind == ZX_VOID || deferred->kind == ZX_NULL ||
                              deferred->kind == ZX_VOID)) {
              deferred = check_union(f, deferred, candidate);
            }
          }
          continue;
        }
        if (source->kind == ZX_FUNCTION && p->annotation &&
            p->annotation->kind == N_TYPE_FUNCTION && p->next &&
            (p->next->flags & F_REST)) {
          if (source->syntax && source->syntax->type_parameters &&
              bare_parameter(p->next->annotation, param->text) &&
              p->annotation->items && (p->annotation->items->flags & F_REST) &&
              bare_parameter(p->annotation->items->annotation, param->text)) {
            continue;
          }
          value = infer_callback_split(f, scope, p, actual->next, source, param->text);
          if (value) {
            break;
          }
        }
        /* A generic consumer should use the preceding producer's result. */
        if (deferred && contextual_function && source->kind == ZX_FUNCTION &&
            source->syntax && source->syntax->type_parameters && p->annotation &&
            p->annotation->kind == N_TYPE_FUNCTION && p->annotation->items &&
            bare_parameter(p->annotation->items->annotation, param->text)) {
          value = deferred;
          break;
        }
        value = p->annotation
                    ? infer_argument(f, local, p->annotation, param->text, source)
                : p->b && p->type ? infer_default_members(f, p->type, source, param)
                                  : NULL;
        if (nested && value && value->kind == TYPE_UNKNOWN && !value->syntax) {
          value = NULL;
          continue;
        }
        /* Keep never as a last resort, allowing a later array or an
         * explicitly typed comparator to supply the element type. */
        if (value && value->kind == TYPE_NEVER && source->kind == ZX_ARRAY) {
          if (!deferred) {
            deferred = value;
          }
          value = NULL;
          continue;
        }
        if (source->kind == ZX_FUNCTION && !source->next && source->syntax &&
            source->syntax->type_parameters && p->annotation &&
            p->annotation->kind == N_TYPE_FUNCTION &&
            bare_parameter(p->annotation->a, param->text)) {
          /* A generic callback returns a type in its own scope. Instantiate
           * the entire result, including unions of arrays and nested objects,
           * with the input types already determined by the enclosing call. */
          if (p->annotation->items && (p->annotation->items->flags & F_REST) &&
              p->annotation->items->annotation &&
              p->annotation->items->annotation->kind == N_TYPE_NAME) {
            Type *target = frontend_type(f, local, copy_type_syntax(f, p->annotation));
            value = align_signature(f, source, target)->result;
          } else if (contextual_function && p->annotation->type &&
                     p->annotation->items && p->annotation->items->annotation &&
                     p->annotation->items->annotation->kind == N_TYPE_NAME) {
            Type *target = instantiate_inferred_result(f, local, p->annotation->type);
            value = align_signature(f, source, target)->result;
          } else if (signature_variable(source, value)) {
            value = callback_result(local, p->annotation, source);
          } else if (p->annotation->type && source->syntax->kind == N_TYPE_FUNCTION) {
            Type *target = instantiate_inferred_result(f, local, p->annotation->type);
            value = align_signature(f, source, target)->result;
          }
          if (value && value->kind != ZX_NULL && value->kind != ZX_VOID) {
            deferred = value;
            continue;
          }
        } else if (signature_variable(source, value)) {
          value = NULL;
        }
        /* A nested generic call with no argument candidates can still be
         * inferred from the enclosing call's result. A declared unknown
         * property, by contrast, is a real inference candidate. */
        if (context && value && value->kind == TYPE_UNKNOWN && !value->syntax &&
            actual->kind == N_OBJECT && p->annotation &&
            p->annotation->kind == N_TYPE_OBJECT) {
          for (Node *entry = actual->items; entry; entry = entry->next) {
            Node *nested = entry->a;
            if (!nested || nested->kind != N_CALL || nested->items ||
                nested->a->annotation || nested->type != value || !nested->a->type ||
                !nested->a->type->syntax || !nested->a->type->syntax->type_parameters) {
              continue;
            }
            value = NULL;
            break;
          }
        }
        /* A direct T is stronger evidence than a reverse mapping of T. */
        if (value && p->next && actual->next && p->annotation &&
            p->annotation->kind == N_TYPE_NAME && p->annotation->items &&
            bare_parameter(p->annotation->items, param->text)) {
          Symbol *alias = frontend_find(local, p->annotation->text, 1);
          Node *body = alias && alias->declaration && alias->declaration->kind == N_TYPE
                           ? alias->declaration->annotation
                           : NULL;
          if (body && body->kind == N_TYPE_OBJECT && body->items &&
              (body->items->flags & F_MAPPED)) {
            Type *direct =
                direct_candidates(f, scope, p->next, actual->next, param, NULL);
            if (direct) {
              value = direct;
              break;
            }
          }
        }
        if (value && p->annotation &&
            (bare_parameter(p->annotation, param->text) ||
             p->annotation->kind == N_TYPE_OBJECT ||
             p->annotation->kind == N_TYPE_FUNCTION) &&
            !(actual->flags & F_SPREAD) && p->next && actual->next) {
          value = direct_candidates(f, scope, p, actual, param, value);
        }
        if (value) {
          break;
        }
      }
      /* Context-dependent callback results can contain provisional unknowns.
       * Prefer the corresponding contextual signature before using them. */
      if (contextual_function &&
          (!value || (value != deferred && first && first->annotation &&
                      first->annotation->kind == N_TYPE_FUNCTION && first_source &&
                      first_source->syntax && first_source->syntax->type_parameters))) {
        Type *expected = contextual_argument(f, fn, param, context);
        if (expected) {
          value = expected;
        }
      }
      if (!contextual_function || !value) {
        value = callback_input(f, scope, first, call->items, param->text, value);
      }
      if (!value) {
        value = deferred;
      }
      if (!value && fn->receiver && receiver) {
        value = infer_argument(f, decl->scope, decl->items->annotation, param->text,
                               receiver);
      }
      if (context && (!value || inference_primitive(value))) {
        Type *expected = contextual_argument(f, fn, param, context);
        if (!value) {
          value = expected;
        } else if (expected &&
                   (expected->kind == TYPE_LITERAL || expected->kind == TYPE_UNION) &&
                   primitive_constraint(expected, 0)) {
          value = literal_candidates(f, scope, first, call->items, param, value);
        }
      }
      if (!value) {
        value = infer_key_record(f, scope, first, call->items, param);
      }
      if (value && (param->flags & F_CONST)) {
        value = frontend_kept(
            f, literal_candidates(f, scope, first, call->items, param, value));
      } else if (!param->annotation &&
                 !returns_parameter(decl->annotation, fn->result, param->text)) {
        /* state(START) keeps any number, although START is one. */
        value = frontend_widen(f, value);
      }
    }
    /* With no inference candidates an unconstrained parameter is unknown.
     * Explicit lists still require the full set of non-defaulted arguments. */
    if (!value && !param->a && !call->a->annotation) {
      value = frontend_primitive(f, TYPE_UNKNOWN);
    }
    bind_type_argument(f, local, param, value);
  }
  if (call->a->annotation) {
    if (mode != SHARED_ARGUMENTS &&
        !check_type_arguments(f, local, decl->type_parameters, call->a->annotation,
                              mode)) {
      return mode == PROBE_ARGUMENTS ? NULL : frontend_primitive(f, TYPE_ANY);
    }
  } else {
    /* Infer all arguments before checking self and forward references in
     * their constraints. An invalid candidate is checked against the bound
     * as a value argument, at the call site. */
    for (Node *param = decl->type_parameters; param; param = param->next) {
      if (param->annotation) {
        Symbol *binding = frontend_find(local, param->text, 1);
        Type *bound = inferred_bound(f, local, param);
        /* U extends T preserves literals only if T was declared with a
         * primitive constraint. A numeric argument for an unconstrained T
         * still checks U against number, without freezing U's literal. */
        Type *declared = bound;
        for (Node *other = decl->type_parameters; other; other = other->next) {
          if (bare_parameter(param->annotation, other->text)) {
            declared = other->annotation ? inferred_bound(f, local, other) : NULL;
            break;
          }
        }
        if (primitive_constraint(declared, 0)) {
          Node *first = fn->receiver ? decl->items->next : decl->items;
          binding->type =
              frontend_kept(f, literal_candidates(f, scope, first, call->items, param,
                                                  binding->type));
        } else if (!returns_parameter(decl->annotation, fn->result, param->text)) {
          binding->type = frontend_widen(f, binding->type);
        }
        if (!satisfies_constraint(binding->type, bound)) {
          binding->type = bound;
        }
      }
    }
  }
  Type *t = frontend_primitive(f, ZX_FUNCTION);
  *t = *fn;
  t->syntax = NULL;
  if (fn->receiver && !fn->implicit_receiver && decl->items &&
      decl->items->annotation) {
    t->receiver = frontend_type(f, local, copy_type_syntax(f, decl->items->annotation));
  }
  t->parameters = source_alloc(&f->arena, t->arity * sizeof *t->parameters);
  size_t index = 0;
  for (Node *p = decl->items; p && index < t->arity; p = p->next) {
    if (fn->receiver && p == decl->items) {
      continue;
    }
    t->parameters[index] =
        p->annotation ? frontend_type(f, local, copy_type_syntax(f, p->annotation))
                      : instantiate_inferred_result(f, local, fn->parameters[index]);
    if ((p->flags & F_REST) && t->parameters[index]->kind == TYPE_UNION &&
        frontend_kind(t->parameters[index]) == ZX_ARRAY) {
      Type *selected = call_rest(f, scope, call, index, t->parameters[index]);
      if (selected) {
        t->parameters[index] = selected;
      }
    }
    if ((p->flags & F_REST) && t->parameters[index]->kind == ZX_ARRAY) {
      Type *rest = t->parameters[index];
      if (rest->syntax && rest->syntax->kind == N_TYPE_TUPLE) {
        expand_tuple_parameters(f, t, index, rest);
        break;
      }
      t->parameters[index] = rest->element;
    } else if ((p->flags & F_OPTIONAL) && p->annotation) {
      t->parameters[index] =
          frontend_union(f, t->parameters[index], frontend_undefined(f));
    }
    index++;
  }
  Node *result = decl->kind == N_TYPE_FUNCTION ? decl->a : decl->annotation;
  if (result && (result->flags & F_CLASS) && result->symbol &&
      result->symbol->declaration && result->symbol->declaration->kind == N_TYPE &&
      result->symbol->declaration->annotation == result &&
      result->symbol->declaration->type_parameters == decl->type_parameters) {
    /* Constructing a generic class applies its declared instance type. Reuse
     * the same expansion as a written C<T> so recursively permuted method
     * results retain their receiver's actual arguments. */
    Node *use = source_node(call->source, N_TYPE_NAME, call->start);
    use->text = result->symbol->name;
    Node **tail = &use->items;
    for (Node *p = decl->type_parameters; p; p = p->next) {
      *tail = source_node(call->source, N_TYPE_NAME, call->start);
      (*tail)->type = frontend_find(local, p->text, 1)->type;
      tail = &(*tail)->next;
    }
    t->result = frontend_instantiate_alias(f, scope, result->symbol, use);
  } else if (result) {
    Node *parameters = fn->receiver ? decl->items->next : decl->items;
    t->result = function_result(f, local, t, parameters, copy_type_syntax(f, result));
  } else {
    t->result = instantiate_inferred_result(f, local, fn->result);
  }
  if (failure_result) {
    t->result = failure_result;
  }
  return t;
}
