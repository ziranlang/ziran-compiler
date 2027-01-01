#include "check.h"
#include <stdlib.h>
#include <string.h>
#include "../types/template_types.h"

/* Type instantiation can copy a class shape. Its declaration still has a
 * single identity, even through inherited and merged interface properties. */
int check_same_class(Node *shape, Node *other) {
  return shape && other && shape->source == other->source &&
         shape->start == other->start;
}

int check_derives_from(Node *shape, Node *base) {
  for (unsigned depth = 0; shape && (shape->flags & F_CLASS) && depth < 64; depth++) {
    if (check_same_class(shape, base)) {
      return 1;
    }
    Type *parent = shape->c ? shape->c->type : NULL;
    shape = parent ? parent->syntax : NULL;
  }
  return 0;
}

Type *check_union(Frontend *f, Type *a, Type *b) {
  if (!a || (b && a->kind == TYPE_NEVER)) {
    return b;
  }
  if (!b || b->kind == TYPE_NEVER) {
    return a;
  }
  /* A join of dynamic values is still dynamic. Without this reduction
   * even two reads of the same untyped method can become non-callable. */
  if (a->kind == TYPE_ANY && b->kind == TYPE_ANY && !a->syntax && !b->syntax) {
    return a;
  }
  /* Different writes to the same evolving literal widen its element type. */
  if (a->kind == ZX_ARRAY && b->kind == ZX_ARRAY && a->syntax &&
      a->syntax == b->syntax && a->syntax->kind == N_ARRAY) {
    Type *result = frontend_primitive(f, ZX_ARRAY);
    result->syntax = a->syntax;
    result->element = check_union(f, a->element, b->element);
    return result;
  }
  /* When an inferred join differs in parameter optionality, keep the
   * optional signature only if all of its calls are valid on both sides. */
  if (a->kind == ZX_FUNCTION && b->kind == ZX_FUNCTION && !a->next && !b->next &&
      !a->rest && !b->rest && a->arity == b->arity && a->required != b->required &&
      !a->constructor && !b->constructor && !a->properties && !b->properties &&
      !(a->syntax && a->syntax->type_parameters) &&
      !(b->syntax && b->syntax->type_parameters)) {
    Type *optional = a->required < b->required ? a : b;
    if (check_assignable(optional == a ? b : a, optional, 0)) {
      return optional;
    }
  }
  if (a->kind == ZX_OBJECT && b->kind == ZX_OBJECT) {
    if (a->element && !b->element && !b->properties && !b->number_index &&
        !b->symbol_index) {
      return a;
    }
    if (b->element && !a->element && !a->properties && !a->number_index &&
        !a->symbol_index) {
      return b;
    }
  }
  if (a == b || (a->kind == b->kind && a->kind <= ZX_STRING)) {
    return a;
  }
  return frontend_union(f, a, b);
}

Type *check_without(Frontend *f, Type *t, int kind) {
  if (!t) {
    return NULL;
  }
  if (t->kind == TYPE_UNION) {
    Type *second = check_without(f, t->result, kind);
    return check_union(f, check_without(f, t->element, kind), second);
  }
  /* A parameter nested in a union can itself have a nullable bound.
   * Narrow its bound without dropping its identity in the remaining arm. */
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER && t->element &&
      t->element->kind == TYPE_UNION && (kind == ZX_NULL || kind == ZX_VOID)) {
    Type *bound = check_without(f, t->element, kind);
    if (!bound) {
      return NULL;
    }
    Type *view = frontend_primitive(f, t->kind);
    *view = *t;
    view->element = bound;
    return view;
  }
  return t->kind == kind ? NULL : t;
}

/* A structural check of a fluent method can revisit the same receiver pair
 * through its return type. Only that recursive edge is already accounted for.
 * Other members and distinct type arguments still need to be checked. */
typedef struct TypePair {
  Type *from, *to;
  const struct TypePair *parent;
  Node *erased;
} TypePair;

static int assignable(Type *, Type *, unsigned, const TypePair *);

/* Private names contribute nominal identity without becoming public keys.
 * Generic copies keep the original declaring class on each private name. */
static int has_private_name(Type *type, Node *key, unsigned depth) {
  Node *shape = type ? type->syntax : NULL;
  if (shape && shape->kind == N_TYPE && shape->annotation &&
      (shape->annotation->flags & F_CLASS)) {
    shape = shape->annotation;
  }
  if (!shape || depth > 64) {
    return 0;
  }
  if (shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS)) {
    for (Node *member = shape->b; member; member = member->next) {
      if (!(member->flags & F_CONSTRUCT) &&
          member->declaring_class == key->declaring_class &&
          !strcmp(member->text, key->text)) {
        return 1;
      }
    }
    return shape->c && has_private_name(shape->c->type, key, depth + 1);
  }
  if (shape->kind == N_INTERFACE) {
    for (Node *base = shape->a; base; base = base->next) {
      if (has_private_name(base->type, key, depth + 1)) {
        return 1;
      }
    }
  }
  return 0;
}

static int private_names_assignable(Type *from, Type *to, unsigned depth) {
  Node *shape = to ? to->syntax : NULL;
  if (shape && shape->kind == N_TYPE && shape->annotation &&
      (shape->annotation->flags & F_CLASS)) {
    shape = shape->annotation;
  }
  if (!shape || depth > 64) {
    return 1;
  }
  if (shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS)) {
    for (Node *key = shape->b; key; key = key->next) {
      if (key->declaring_class && !(key->flags & F_CONSTRUCT) &&
          !has_private_name(from, key, 0)) {
        return 0;
      }
    }
    return !shape->c || private_names_assignable(from, shape->c->type, depth + 1);
  }
  if (shape->kind == N_INTERFACE) {
    for (Node *base = shape->a; base; base = base->next) {
      if (!private_names_assignable(from, base->type, depth + 1)) {
        return 0;
      }
    }
  }
  return 1;
}

/* Only an explicit void constituent allows omission. A parameter typed
 * undefined, any or unknown still requires an argument. */
int check_accepts_void(Type *type) {
  if (type && type->kind == TYPE_UNION) {
    return check_accepts_void(type->element) || check_accepts_void(type->result);
  }
  return type && type->kind == ZX_VOID && !type->name;
}

static int substituted_parameter(Type *method, size_t index) {
  if (!method->syntax || method->syntax->kind != N_TYPE_FUNCTION) {
    return 0;
  }
  Node *param = method->syntax->items;
  if (method->receiver && param) {
    param = param->next;
  }
  while (param && index) {
    param = param->next;
    index--;
  }
  Symbol *binding = param && param->annotation ? param->annotation->symbol : NULL;
  return binding && binding->declaration &&
         binding->declaration->kind == N_TYPE_PARAMETER;
}

/* A constructor value cannot grant callers wider access than its class. */
static int constructor_restriction(Type *signature) {
  Node *shape = signature->result ? signature->result->syntax : NULL;
  if (!shape || shape->kind != N_TYPE_OBJECT || !(shape->flags & F_CLASS)) {
    return 0;
  }
  return shape->flags & F_PRIVATE ? 2 : !!(shape->flags & F_PROTECTED);
}

int check_tuple_alternatives(Type *t) {
  if (t->kind == TYPE_UNION) {
    return check_tuple_alternatives(t->element) && check_tuple_alternatives(t->result);
  }
  return t->kind == ZX_ARRAY && t->syntax && t->syntax->kind == N_TYPE_TUPLE;
}

/* A callback must accept every positional argument list in the rest union. */
static int accepts_tuples(Type *fn, Type *list, size_t offset, unsigned depth,
                          const TypePair *path) {
  if (list->kind == TYPE_UNION) {
    return accepts_tuples(fn, list->element, offset, depth, path) &&
           accepts_tuples(fn, list->result, offset, depth, path);
  }
  if (!list->syntax || list->syntax->kind != N_TYPE_TUPLE ||
      fn->required > offset + list->required) {
    return 0;
  }
  for (Node *slot = list->syntax->items; slot && offset < fn->arity;
       slot = slot->next, offset++) {
    if (!slot->type ||
        !assignable(slot->type, fn->parameters[offset], depth + 1, path)) {
      return 0;
    }
  }
  return 1;
}

static int signature_assignable(Type *from, Type *to, unsigned depth,
                                const TypePair *path) {
  if (to->constructor ? !from->constructor
                      : from->constructor && !from->callable_constructor) {
    return 0;
  }
  /* A boolean result alone cannot guarantee a receiver or argument guard.
   * Its narrowed type must imply the target signature's predicate. */
  if (to->predicate && !to->assertion &&
      (!from->predicate || from->assertion ||
       from->predicate_parameter != to->predicate_parameter ||
       !assignable(from->predicate, to->predicate, depth + 1, path))) {
    return 0;
  }
  /* A mixin also retains the constructor signatures of its generic base.
   * An abstract mixin can satisfy a concrete signature through that base
   * only when its constraint already provides the requested instance. */
  if (from->abstract_constructor && to->constructor && !to->abstract_constructor &&
      from->syntax && from->syntax->kind == N_FUNCTION && depth < 64) {
    Node *shape = from->syntax->annotation;
    Node *base = shape && shape->kind == N_TYPE_OBJECT ? shape->c : NULL;
    Type *parameter =
        base && base->kind == N_TYPE_INITIALIZER && (base->flags & F_CONSTRUCT)
            ? base->a->type
            : NULL;
    if (parameter && parameter->syntax && parameter->syntax->kind == N_TYPE_PARAMETER &&
        parameter->element && assignable(parameter->element, to, depth + 1, path)) {
      return 1;
    }
  }
  /* An implicit class constructor has no declaration whose accessibility
   * would constrain the source. A written construct signature is public. */
  Node *target = to->constructor && to->result ? to->result->syntax : NULL;
  int implicit = target && target->kind == N_TYPE_OBJECT && (target->flags & F_CLASS) &&
                 !(target->flags & F_CONSTRUCT) && to->syntax &&
                 to->syntax->kind == N_FUNCTION;
  if (from->constructor && to->constructor &&
      ((from->abstract_constructor && !to->abstract_constructor) ||
       (!implicit && constructor_restriction(from) > constructor_restriction(to)))) {
    return 0;
  }
  /* A source that ignores its receiver can be called on any object.
   * Method receivers, like other method parameters, are bivariant. */
  if (to->receiver && from->receiver && !from->implicit_receiver &&
      (from->receiver->kind != ZX_VOID || from->receiver->name) &&
      !assignable(to->receiver, from->receiver, depth + 1, path) &&
      !(to->method_signature &&
        assignable(from->receiver, to->receiver, depth + 1, path))) {
    return 0;
  }
  /* Only a trailing run of void parameters may be omitted. An explicit
   * undefined parameter still requires an argument. */
  if (!to->rest) {
    for (size_t i = from->required; i > to->arity; i--) {
      if (i > from->arity || !check_accepts_void(from->parameters[i - 1])) {
        return 0;
      }
    }
  }
  /* Method and constructor declarations keep TypeScript's bivariant
   * parameter relation. Function-valued properties stay contravariant. */
  int bivariant = to->method_signature;
  Type *from_rest = from->rest ? from->parameters[from->arity - 1] : NULL;
  Type *to_rest = to->rest ? to->parameters[to->arity - 1] : NULL;
  if (to_rest && to_rest->syntax && to_rest->syntax->kind == N_TYPE_PARAMETER &&
      to_rest->element && to_rest->element->kind == TYPE_UNION &&
      check_tuple_alternatives(to_rest->element)) {
    to_rest = to_rest->element;
  }
  /* A generic rest can be instantiated with an empty tuple. Its array
   * constraint alone cannot supply a required positional argument. */
  if (to_rest && to_rest->syntax && to_rest->syntax->kind == N_TYPE_PARAMETER &&
      to_rest->element && to_rest->element->kind == ZX_ARRAY &&
      from->required >= to->arity + to_rest->element->required) {
    return 0;
  }
  size_t count = from->arity < to->arity ? from->arity : to->arity;
  if (!from_rest && to_rest && to_rest->kind == TYPE_UNION && count == to->arity &&
      check_tuple_alternatives(to_rest)) {
    if (!accepts_tuples(from, to_rest, count - 1, depth, path)) {
      return 0;
    }
    count--;
  }
  for (size_t i = 0; i < count; i++) {
    Type *source = from->parameters[i], *target = to->parameters[i];
    if (bivariant && source->kind == ZX_FUNCTION && target->kind == ZX_FUNCTION &&
        !source->next && !target->next && !substituted_parameter(from, i) &&
        !substituted_parameter(to, i)) {
      /* Relate inputs once before descending into possibly recursive results.
       * Direct method callbacks keep their input direction, but their return
       * types can be related in either direction. */
      Type callback = *target;
      callback.result = source->result;
      if (!assignable(&callback, source, depth + 1, path) ||
          (!check_accepts_void(source->result) &&
           !assignable(target->result, source->result, depth + 1, path) &&
           !assignable(source->result, target->result, depth + 1, path))) {
        return 0;
      }
    } else if (!assignable(target, source, depth + 1, path) &&
               !(bivariant && assignable(source, target, depth + 1, path))) {
      return 0;
    }
  }
  for (size_t i = count; from_rest && i < to->arity; i++) {
    if (!assignable(to->parameters[i], from_rest, depth + 1, path) &&
        !(bivariant && assignable(from_rest, to->parameters[i], depth + 1, path))) {
      return 0;
    }
  }
  if (from_rest && to_rest && !assignable(to_rest, from_rest, depth + 1, path) &&
      !(bivariant && assignable(from_rest, to_rest, depth + 1, path))) {
    return 0;
  }
  return (to->result->kind == ZX_VOID && !to->result->name) ||
         assignable(from->result, to->result, depth + 1, path);
}

/* In an overload set the relation compares erased signatures. Erase
 * only parameters declared on the signatures, never an enclosing interface's
 * variables or a concrete return type. The original signatures remain intact
 * for inference when the function is called. */
static int erased_parameter(const TypePair *path, Type *type) {
  if (!type->syntax || type->syntax->kind != N_TYPE_PARAMETER) {
    return 0;
  }
  for (; path; path = path->parent) {
    for (Node *p = path->erased; p; p = p->next) {
      if (p == type->syntax) {
        return 1;
      }
    }
  }
  return 0;
}

static int signature_parameter(Type *fn, Type *type) {
  Node *decl = fn->syntax;
  if (!type->syntax || type->syntax->kind != N_TYPE_PARAMETER || !decl ||
      (decl->kind != N_FUNCTION && decl->kind != N_TYPE_FUNCTION)) {
    return 0;
  }
  for (Node *p = decl->type_parameters; p; p = p->next) {
    if (p == type->syntax) {
      return 1;
    }
  }
  return 0;
}

/* Deferred recursive edges carry the application syntax instead of a
 * materialized scope. Read their actual arguments, not the enclosing ones. */
Node *frontend_applied_declaration(const Type *type) {
  Node *owner = type->scope ? type->scope->owner : NULL;
  if (owner && owner->kind == N_TYPE_NAME && owner->symbol) {
    owner = owner->symbol->declaration;
  }
  return owner && (owner->kind == N_TYPE || owner->kind == N_INTERFACE) &&
                 owner->type_parameters
             ? owner
             : NULL;
}

Type *frontend_applied_argument(const Type *type, const Node *parameter) {
  Node *owner = type->scope->owner;
  if (owner->kind == N_TYPE_NAME) {
    Node *arg = owner->items;
    for (Node *p = owner->symbol->declaration->type_parameters; arg && p != parameter;
         p = p->next) {
      arg = arg->next;
    }
    return arg ? arg->type : NULL;
  }
  Symbol *binding = frontend_find(type->scope, parameter->text, 1);
  return binding ? binding->type : NULL;
}

enum { STATED_LIMIT = 6 };

/* The arguments of an application, in the order of the parameters of DECL. */
typedef struct {
  Node *decl;
  Type *arguments[STATED_LIMIT];
} StatedType;

static int stated_type(const Type *type, StatedType *stated) {
  size_t i = 0;
  stated->decl = type->scope ? frontend_applied_declaration(type) : NULL;
  for (Node *p = stated->decl ? stated->decl->type_parameters : NULL; p; p = p->next) {
    if (i == STATED_LIMIT) {
      return 0;
    }
    stated->arguments[i++] = frontend_applied_argument(type, p);
  }
  return stated->decl != NULL;
}

/* Find TARGET among the types that the declaration of FROM extends or implements, or,
 * with CHECKED, among those that its own check found correct. FROM then has the
 * arguments of that type. An argument that is more than a parameter of the declaration
 * is NULL. */
static int stated_supertype(StatedType *from, const Node *target, int checked,
                            unsigned depth) {
  Node *decl = from->decl, *body = decl->annotation;
  int class = body && body->kind == N_TYPE_OBJECT && (body->flags & F_CLASS);
  Node *lists[] = {class                       ? body->d
                   : decl->kind == N_INTERFACE ? decl->a
                                               : NULL,
                   class ? body->c : NULL};
  for (int i = 0; i < 2 && depth < 32; i++) {
    for (Node *clause = lists[i]; clause; clause = i ? NULL : clause->next) {
      StatedType base;
      if ((checked && !(clause->flags & F_CHECKED)) || !clause->type ||
          !stated_type(clause->type, &base)) {
        continue;
      }
      size_t k = 0;
      for (Node *p = base.decl->type_parameters; p; p = p->next, k++) {
        Type *argument = base.arguments[k];
        size_t own = 0;
        Node *q = decl->type_parameters;
        while (q && (!argument || argument->syntax != q)) {
          q = q->next;
          own++;
        }
        base.arguments[k] =
            q ? from->arguments[own]
            : argument && !argument->syntax && !argument->scope &&
                    (argument->kind <= ZX_STRING || argument->kind == TYPE_ANY)
                ? argument
                : NULL;
      }
      if (base.decl == target || stated_supertype(&base, target, checked, depth + 1)) {
        *from = base;
        return 1;
      }
    }
  }
  return 0;
}

Type *check_stated_argument(const Type *type, const Node *declaration,
                            const Node *parameter) {
  StatedType stated;
  if (!stated_type(type, &stated) || !stated_supertype(&stated, declaration, 0, 0)) {
    return NULL;
  }
  size_t i = 0;
  for (Node *p = declaration->type_parameters; p && p != parameter; p = p->next) {
    i++;
  }
  return stated.arguments[i];
}

/* The pairs of types that one search for a parameter has looked into. */
typedef struct {
  struct TriedPair {
    const Type *source, *target;
    unsigned depth;
  } *pairs;

  size_t count, capacity;
} TriedPairs;

static struct TriedPair *tried_slot(const TriedPairs *t, const Type *source,
                                    const Type *target) {
  size_t at = (((uintptr_t)source >> 4) * 2654435761u ^ (uintptr_t)target >> 4) &
              (t->capacity - 1);
  while (t->pairs[at].source &&
         (t->pairs[at].source != source || t->pairs[at].target != target)) {
    at = (at + 1) & (t->capacity - 1);
  }
  return t->pairs + at;
}

/* Whether the pair was looked into with at least as much depth left. Notes it. */
static int already_tried(TriedPairs *t, const Type *source, const Type *target,
                         unsigned depth) {
  if (t->count * 2 >= t->capacity) {
    TriedPairs grown = {.count = t->count,
                        .capacity = t->capacity ? t->capacity * 4 : 32};
    grown.pairs = calloc(grown.capacity, sizeof *grown.pairs);
    if (!grown.pairs) {
      zx_error("out of memory");
    }
    for (size_t i = 0; i < t->capacity; i++) {
      if (t->pairs[i].source) {
        *tried_slot(&grown, t->pairs[i].source, t->pairs[i].target) = t->pairs[i];
      }
    }
    free(t->pairs);
    *t = grown;
  }
  struct TriedPair *pair = tried_slot(t, source, target);
  if (pair->source && pair->depth <= depth) {
    return 1;
  }
  t->count += !pair->source;
  *pair = (struct TriedPair){source, target, depth};
  return 0;
}

/* Infer from corresponding positions in a callback or input shape. A type
 * parameter belongs to its declaring signature, even when another generic
 * callback uses the same spelling. Never follow the same shapes twice: they
 * may be reached on very many ways. OPEN are the declarations that are being
 * followed, whose other applications inside them show nothing more. */
typedef struct OpenPair {
  const Node *source, *target;
  const struct OpenPair *outer;
} OpenPair;

static Type *parameter_match(Type *source, Type *target, Node *parameter,
                             TriedPairs *tried, const OpenPair *open, unsigned depth) {
  if (!source || !target || depth > 32) {
    return NULL;
  }
  if (source->syntax == parameter) {
    return target;
  }
  /* A type says nothing about a parameter of itself. */
  if (source == target || source->kind != target->kind ||
      (source->syntax && source->syntax->kind == N_TYPE_PARAMETER)) {
    return NULL;
  }
  if (source->kind != TYPE_UNION && source->kind != ZX_FUNCTION &&
      source->kind != ZX_ARRAY && source->kind != TYPE_PROMISE &&
      source->kind != ZX_OBJECT) {
    return NULL;
  }
  if (already_tried(tried, source, target, depth)) {
    return NULL;
  }
  if (source->kind == TYPE_UNION) {
    /* Relate corresponding named alternatives, including protocol types.
     * The alternatives need not have been written in the same order. */
    Type *left[] = {source->element, source->result};
    Type *right[] = {target->element, target->result};
    for (int i = 0; i < 2; i++) {
      for (int j = 0; j < 2; j++) {
        if (left[i]->kind == ZX_OBJECT && left[i]->name && right[j]->name &&
            !strcmp(left[i]->name, right[j]->name)) {
          Type *match =
              parameter_match(left[i], right[j], parameter, tried, open, depth + 1);
          if (match) {
            return match;
          }
        }
        /* U | null against V | null. */
        if (left[i]->syntax == parameter && left[1 - i]->kind == right[1 - j]->kind &&
            (left[1 - i]->kind == ZX_NULL || left[1 - i]->kind == ZX_VOID)) {
          return right[j];
        }
      }
    }
    return NULL;
  }
  if (source->kind == ZX_FUNCTION) {
    for (size_t i = 0; i < source->arity && i < target->arity; ++i) {
      Type *match = parameter_match(source->parameters[i], target->parameters[i],
                                    parameter, tried, open, depth + 1);
      if (match) {
        return match;
      }
    }
    return parameter_match(source->result, target->result, parameter, tried, open,
                           depth + 1);
  }
  if (source->kind == ZX_ARRAY || source->kind == TYPE_PROMISE) {
    return parameter_match(source->element, target->element, parameter, tried, open,
                           depth + 1);
  }
  if (source->kind == ZX_OBJECT) {
    /* Two applications of one declaration differ in their arguments only. Its methods
     * have parameters of their own, which say nothing about PARAMETER. */
    Node *owner = frontend_applied_declaration(source);
    if (owner && owner == frontend_applied_declaration(target)) {
      for (Node *p = owner->type_parameters; p; p = p->next) {
        Type *match = parameter_match(frontend_applied_argument(source, p),
                                      frontend_applied_argument(target, p), parameter,
                                      tried, open, depth + 1);
        if (match) {
          return match;
        }
      }
      return NULL;
    }
    if (source->result && target->result && source->name && target->name &&
        !strcmp(source->name, target->name)) {
      Type *match = parameter_match(source->result, target->result, parameter, tried,
                                    open, depth + 1);
      if (match) {
        return match;
      }
    }
    StatedType stated, wanted;
    if (owner && stated_type(source, &stated) && stated_type(target, &wanted) &&
        (stated_supertype(&stated, wanted.decl, 0, 0) ||
         stated_supertype(&wanted, stated.decl, 0, 0))) {
      Type *match = NULL;
      size_t i = 0;
      for (Node *p = wanted.decl->type_parameters; p && !match; p = p->next, i++) {
        match = parameter_match(stated.arguments[i], wanted.arguments[i], parameter,
                                tried, open, depth + 1);
      }
      return match;
    }
    OpenPair pair = {owner, owner ? frontend_applied_declaration(target) : NULL, open};
    if (pair.target) {
      for (; open; open = open->outer) {
        if (open->source == pair.source && open->target == pair.target) {
          return NULL;
        }
      }
      open = &pair;
    }
    for (Symbol *field = source->properties; field; field = field->next) {
      for (Symbol *other = target->properties; other; other = other->next) {
        if (!strcmp(field->name, other->name)) {
          Type *match = parameter_match(field->type, other->type, parameter, tried,
                                        open, depth + 1);
          if (match) {
            return match;
          }
          break;
        }
      }
    }
  }
  return NULL;
}

Type *check_parameter_match(Type *source, Type *target, Node *parameter) {
  TriedPairs tried = {0};
  Type *match = parameter_match(source, target, parameter, &tried, NULL, 0);
  free(tried.pairs);
  return match;
}

/* Comparing <T>(x: T) => T with a concrete signature binds T from the
 * corresponding parameter. Apply that same choice inside the return type
 * without mutating the function before a later overload is tried. */
static Type *contextual_parameter(const TypePair *path, Type *type) {
  if (!type->syntax || type->syntax->kind != N_TYPE_PARAMETER) {
    return type;
  }
  for (; path; path = path->parent) {
    Type *fn = path->from, *target = path->to;
    if (!path->erased && fn->kind == ZX_FUNCTION && signature_parameter(fn, type)) {
      for (size_t i = 0; i < fn->arity && i < target->arity; i++) {
        /* Direct constraints are checked with the complete signature pair
         * below, which preserves recursive bounds such as T extends Box<T>. */
        if (fn->parameters[i]->syntax == type->syntax) {
          return target->parameters[i];
        }
        Type *match = check_parameter_match(fn->parameters[i], target->parameters[i],
                                            type->syntax);
        if (match) {
          if (type->syntax->annotation && match != type &&
              !assignable(match, type->element, 0, path->parent)) {
            return type;
          }
          return match;
        }
      }
      /* Parameters that appear only in the output can be inferred from the
       * expected result, unless its value will be discarded. */
      if (target->result && target->result->kind != ZX_VOID) {
        Type *match = check_parameter_match(fn->result, target->result, type->syntax);
        if (match && (!type->syntax->annotation ||
                      assignable(match, type->element, 0, path->parent))) {
          return match;
        }
      }
    }
  }
  return type;
}

/* Aligned method parameters give identical applications even when one edge
 * was deferred. Comparing their cached member lists would re-enter the next
 * method's binder and compare arguments from different expansion depths. */
static int aligned_application(Type *a, Type *b, const TypePair *path, unsigned depth) {
  if (!a || !b || depth > 32) {
    return 0;
  }
  a = contextual_parameter(path, a);
  b = contextual_parameter(path, b);
  if (a == b) {
    return 1;
  }
  if (a->syntax && a->syntax == b->syntax && a->syntax->kind == N_TYPE_PARAMETER) {
    return a->element == b->element ||
           aligned_application(a->element, b->element, path, depth + 1);
  }
  Node *decl = frontend_applied_declaration(a);
  if (!decl || decl != frontend_applied_declaration(b)) {
    return 0;
  }
  for (Node *p = decl->type_parameters; p; p = p->next) {
    if (!aligned_application(frontend_applied_argument(a, p),
                             frontend_applied_argument(b, p), path, depth + 1)) {
      return 0;
    }
  }
  return 1;
}

/* Whether two type arguments are the same one under the method bindings of PATH. */
static int same_argument(const TypePair *path, Type *a, Type *b) {
  return a && b &&
         (erased_parameter(path, a) || erased_parameter(path, b) ||
          aligned_application(a, b, path, 0));
}

/* Whether what holds for the type argument SEEN also holds for TYPE. A parameter
 * without a bound stands for every type. */
static int covers_argument(const TypePair *path, Type *seen, Type *type) {
  if (!seen || !type || erased_parameter(path, seen)) {
    return seen && type;
  }
  Type *general = contextual_parameter(path, seen);
  return (general->syntax && general->syntax->kind == N_TYPE_PARAMETER &&
          !general->syntax->annotation) ||
         same_argument(path, seen, type);
}

/* How deep applications are nested in the type arguments of TYPE. */
static unsigned argument_depth(const Type *type, unsigned limit) {
  Node *decl = type && type->scope ? frontend_applied_declaration(type) : NULL;
  unsigned deepest = 0;
  for (Node *p = decl && limit ? decl->type_parameters : NULL; p; p = p->next) {
    unsigned depth = argument_depth(frontend_applied_argument(type, p), limit - 1);
    deepest = depth > deepest ? depth : deepest;
  }
  return decl ? deepest + 1 : 0;
}

/* Whether the declaration of FROM states that it conforms to TO with these arguments.
 */
static int stated_application(Type *from, Type *to, const TypePair *path) {
  StatedType source, target;
  if (!stated_type(from, &source) || !stated_type(to, &target) ||
      !stated_supertype(&source, target.decl, 1, 0)) {
    return 0;
  }
  size_t i = 0;
  for (Node *p = target.decl->type_parameters; p; p = p->next, i++) {
    Type *a = source.arguments[i], *b = target.arguments[i];
    if (!a || !b ||
        (a->kind != TYPE_ANY && b->kind != TYPE_ANY && !same_argument(path, a, b))) {
      return 0;
    }
  }
  return 1;
}

/* Each generic method of a class brings its own type arguments, so Future<U> and
 * Stage<U> of such a method are never the pair that is being compared. That pair covers
 * them when the same arguments agree on both sides. Arguments that never become simpler
 * have no end and count as accepted after a few steps, as in TypeScript. */
static int covered_application(Type *from, Type *to, const TypePair *path) {
  Node *source = frontend_applied_declaration(from);
  Node *target = source ? frontend_applied_declaration(to) : NULL;
  unsigned steps = 0, deep = 0;
  for (const TypePair *seen = target ? path : NULL; seen; seen = seen->parent) {
    if (seen->from->kind != ZX_OBJECT || seen->to->kind != ZX_OBJECT ||
        frontend_applied_declaration(seen->from) != source ||
        frontend_applied_declaration(seen->to) != target) {
      continue;
    }
    int covered = 1;
    for (Node *p = source->type_parameters; p && covered; p = p->next) {
      Type *known = frontend_applied_argument(seen->from, p);
      Type *given = frontend_applied_argument(from, p);
      covered = covers_argument(path, known, given);
      for (Node *q = target->type_parameters; q && covered; q = q->next) {
        covered = !same_argument(path, known, frontend_applied_argument(seen->to, q)) ||
                  same_argument(path, given, frontend_applied_argument(to, q));
      }
    }
    for (Node *q = target->type_parameters; q && covered; q = q->next) {
      covered = covers_argument(path, frontend_applied_argument(seen->to, q),
                                frontend_applied_argument(to, q));
    }
    deep = deep ? deep : argument_depth(from, 16);
    unsigned outer = argument_depth(seen->from, 16);
    steps += outer <= deep;
    deep = outer < deep ? outer : deep;
    if (covered || steps >= 3) {
      return 1;
    }
  }
  return 0;
}

/* An all-optional shape without index signatures is a weak type. A
 * nonempty source must share at least one named member with it. Index
 * signatures alone do not establish that a particular key is present. */
static int weak_type(Type *type) {
  if (type->kind != ZX_OBJECT || !type->properties || type->element ||
      type->number_index || type->symbol_index || type->library_name ||
      type->disposal[0] || type->disposal[1]) {
    return 0;
  }
  for (Symbol *p = type->properties; p; p = p->next) {
    if (!p->optional) {
      return 0;
    }
  }
  return 1;
}

int check_disjoint_weak_type(Type *from, Type *to) {
  if (!weak_type(to)) {
    return 0;
  }
  if (from->kind == TYPE_LITERAL) {
    from = from->element;
  }
  if (from->kind == ZX_OBJECT) {
    if (!from->properties && !from->library_name) {
      return 0;
    }
  } else if (from->kind != ZX_FUNCTION && from->kind != ZX_ARRAY &&
             from->kind != ZX_STRING && from->kind != ZX_BOOLEAN &&
             from->kind != ZX_NUMBER && from->kind != TYPE_SYMBOL &&
             from->kind != TYPE_BIGINT) {
    return 0;
  }
  for (Symbol *p = to->properties; p; p = p->next) {
    if (!strcmp(p->name, "toString") ||
        ((from->kind == ZX_ARRAY || from->kind == ZX_STRING) &&
         !strcmp(p->name, "length"))) {
      return 0;
    }
    for (Symbol *q = from->properties; q; q = q->next) {
      if (!strcmp(p->name, q->name)) {
        return 0;
      }
    }
    /* Primitive methods are supplied by their wrapper. They count as shared
     * names before primitive_shape checks their actual signatures. */
    if (from->kind == ZX_STRING || from->kind == ZX_NUMBER ||
        from->kind == ZX_BOOLEAN || from->kind == ZX_ARRAY ||
        from->kind == TYPE_SYMBOL) {
      Frontend scratch = {0};
      int found = frontend_primitive_member(&scratch, NULL, from, p->name) != NULL;
      source_free(&scratch.arena);
      if (found) {
        return 0;
      }
    }
  }
  return 1;
}

/* A required projection supplies all of T, which in turn supplies Partial<T>.
 * Readonly changes writes, not the presence of these properties. */
static int mapped_presence(Type *type) {
  if (!type->mapped_presence) {
    return 0;
  }
  return !strcmp(type->mapped_presence->text, "Partial") ? -1 : 1;
}

/* A direct T[P] projection relates its domain contravariantly and its
 * indexed values covariantly. Utilities represent the same operation on T. */
typedef struct {
  Type *base, *keys;
  int presence, nonnull;
} Projection;

static int projection(Type *type, Projection *out) {
  Node *map = type->syntax;
  if (!map) {
    return 0;
  }
  if (map->kind == N_TYPE_PARAMETER) {
    *out = (Projection){.base = type, .presence = mapped_presence(type)};
    return 1;
  }
  if (map->kind == N_TYPE_NAME && !strcmp(map->text, "Pick") && map->items &&
      map->items->type && map->items->next && map->items->next->type) {
    *out = (Projection){.base = map->items->type, .keys = map->items->next->type};
    return 1;
  }
  if (map->kind != N_PROPERTY || !(map->flags & F_MAPPED) || map->d || !map->type ||
      !map->annotation) {
    return 0;
  }
  Node *value = map->annotation;
  int nonnull =
      value->kind == N_TYPE_NAME && !strcmp(value->text, "NonNullable") && value->items;
  if (nonnull) {
    value = value->items;
  }
  if (value->kind != N_TYPE_INDEX || value->b->kind != N_TYPE_NAME ||
      strcmp(value->b->text, map->text) || map->type->kind != TYPE_INDEXED) {
    return 0;
  }
  *out = (Projection){map->type->element, map->a->type,
                      (map->flags & F_OPTIONAL)   ? -1
                      : (map->flags & F_DEFINITE) ? 1
                                                  : 0,
                      nonnull};
  return 1;
}

/* A structural view of a primitive or a list uses the same method signatures as a
 * property read. The relation owns only the temporary built-in signatures,
 * never the declarations or the source type. */
static int primitive_shape(Type *from, Type *to, unsigned depth, const TypePair *path) {
  Frontend scratch = {0};
  Type shape = {.kind = ZX_OBJECT, .properties = from->properties};
  Type length = {.kind = ZX_NUMBER};
  const char *wrapper = from->kind == ZX_STRING   ? "String"
                        : from->kind == ZX_NUMBER ? "Number"
                                                  : "Boolean";
  Symbol *box = from->kind == ZX_ARRAY
                    ? NULL
                    : frontend_find(to->syntax ? to->syntax->scope : NULL, wrapper, 1);
  if (box && box->type && !box->scope->owner && !box->scope->external_module &&
      box->declaration && box->declaration->kind == N_INTERFACE) {
    if (box->type == to) {
      return 1;
    }
    for (Symbol *p = box->type->properties; p; p = p->next) {
      if (!check_declared_member(&shape, p->name)) {
        Symbol *field = source_alloc(&scratch.arena, sizeof *field);
        *field = *p;
        field->next = shape.properties;
        shape.properties = field;
      }
    }
  }
  for (Symbol *p = to->properties; p; p = p->next) {
    if (check_declared_member(&shape, p->name)) {
      continue;
    }
    int list = from->kind == ZX_STRING || from->kind == ZX_ARRAY;
    Type *member = list && !strcmp(p->name, "length")
                       ? &length
                       : frontend_primitive_member(&scratch, NULL, from, p->name);
    if (member) {
      Symbol *field = source_alloc(&scratch.arena, sizeof *field);
      field->name = p->name;
      field->type = member;
      field->next = shape.properties;
      shape.properties = field;
    } else if (!p->optional && strcmp(p->name, "toString")) {
      /* No later property can supply this missing name. Leave the final
       * decision to assignable, including its recursion and depth rules. */
      break;
    }
  }
  if (from->kind == ZX_STRING) {
    shape.number_index = from;
  } else if (from->kind == ZX_ARRAY) {
    shape.number_index = from->element;
  }
  int compatible = assignable(&shape, to, depth + 1, path);
  source_free(&scratch.arena);
  return compatible;
}

/* Try each member before considering a union as a whole. Decomposing a
 * partial subtree would make the complexity limit depend on union order. */
static int union_member(Type *from, Type *to, unsigned depth, const TypePair *path) {
  if (to->kind == TYPE_UNION && !(to->syntax && to->syntax->kind == N_TYPE_KEYOF)) {
    return union_member(from, to->element, depth, path) ||
           union_member(from, to->result, depth, path);
  }
  return assignable(from, to, depth + 1, path);
}

static int unit_type(Type *type) {
  if (type->kind == TYPE_UNION) {
    return unit_type(type->element) || unit_type(type->result);
  }
  return type->kind == TYPE_LITERAL || type->kind == ZX_VOID || type->kind == ZX_NULL;
}

static int discriminant(Type *target, const char *name) {
  if (target->kind == TYPE_UNION) {
    return discriminant(target->element, name) || discriminant(target->result, name);
  }
  for (Symbol *p = target->properties; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      return unit_type(p->type);
    }
  }
  return 0;
}

/* TypeScript limits the cartesian product of discriminant values to 25.
 * Each selected field has at least two alternatives, so at most four fit. */
enum { MAX_COMBINATIONS = 25 };

typedef struct {
  Symbol *field;
  Node *slot;
  Type *values[MAX_COMBINATIONS];
  size_t count;
} Discriminant;

static int collect_values(Discriminant *d, Type *type, Type *booleans) {
  if (type->kind == TYPE_UNION) {
    return collect_values(d, type->element, booleans) &&
           collect_values(d, type->result, booleans);
  }
  if (type->kind == ZX_BOOLEAN) {
    return collect_values(d, &booleans[0], booleans) &&
           collect_values(d, &booleans[1], booleans);
  }
  if (d->count == MAX_COMBINATIONS) {
    return 0;
  }
  d->values[d->count++] = type;
  return 1;
}

static int discriminated_union(Type *from, Type *to, unsigned depth,
                               const TypePair *path) {
  Type boolean = {.kind = ZX_BOOLEAN};
  Type booleans[] = {{.kind = TYPE_LITERAL, .element = &boolean, .name = "true"},
                     {.kind = TYPE_LITERAL, .element = &boolean, .name = "false"}};
  Discriminant keys[4] = {0};
  size_t count = 0, combinations = 1;
  for (Symbol *p = from->properties; p; p = p->next) {
    if ((p->type->kind != TYPE_UNION && p->type->kind != ZX_BOOLEAN) ||
        !discriminant(to, p->name)) {
      continue;
    }
    if (count == 4 || !collect_values(&keys[count], p->type, booleans)) {
      return 0;
    }
    combinations *= keys[count].count;
    if (combinations > MAX_COMBINATIONS) {
      return 0;
    }
    keys[count++].field = p;
  }
  if (!count) {
    return 0;
  }
  /* A separate shape keeps narrowing local even when a member points back
   * to its containing type. Every combination must satisfy a complete arm. */
  Arena scratch = {0};
  Type shape = *from;
  Symbol **tail = &shape.properties;
  for (Symbol *p = from->properties; p; p = p->next) {
    *tail = source_alloc(&scratch, sizeof **tail);
    **tail = *p;
    for (size_t i = 0; i < count; i++) {
      if (keys[i].field == p) {
        keys[i].field = *tail;
      }
    }
    tail = &(*tail)->next;
  }
  Node tuple;
  if (from->kind == ZX_ARRAY) {
    tuple = *from->syntax;
    shape.syntax = &tuple;
    Node **end = &tuple.items;
    size_t position = 0;
    for (Node *p = from->syntax->items; p; p = p->next, position++) {
      *end = source_alloc(&scratch, sizeof **end);
      **end = *p;
      for (size_t i = 0; i < count; i++) {
        if (strtoul(keys[i].field->name, NULL, 10) == position) {
          keys[i].slot = *end;
        }
      }
      end = &(*end)->next;
    }
  }
  int covered = 1;
  for (size_t i = 0; i < combinations && covered; i++) {
    size_t choice = i;
    for (size_t j = 0; j < count; j++) {
      Discriminant *key = &keys[j];
      key->field->type = key->values[choice % key->count];
      if (key->slot) {
        key->slot->type = key->field->type;
      }
      choice /= key->count;
    }
    covered = union_member(&shape, to, depth, path);
  }
  source_free(&scratch);
  return covered;
}

/* Together, all non-nullish values, null and undefined cover unknown. */
static unsigned unknown_constituents(Type *type) {
  if (type->kind == TYPE_UNION) {
    return unknown_constituents(type->element) | unknown_constituents(type->result);
  }
  return type->kind == ZX_NULL            ? 1
         : type->kind == ZX_VOID          ? 2
         : frontend_empty_structure(type) ? 4
                                          : 0;
}

/* A variadic slot carries the identity of the entire list. Its element
 * type alone cannot distinguish a parameter from a narrower subtype. */
static Type *variadic_parameter(Node *item) {
  Type *list =
      item && item->kind == N_TYPE_TUPLE_ITEM && (item->flags & F_REST) && item->a
          ? item->a->type
          : NULL;
  return list && list->syntax && list->syntax->kind == N_TYPE_PARAMETER ? list : NULL;
}

static Type *single_variadic(Type *type) {
  Node *items =
      type->kind == ZX_ARRAY && type->syntax && type->syntax->kind == N_TYPE_TUPLE
          ? type->syntax->items
          : NULL;
  return items && !items->next ? variadic_parameter(items) : NULL;
}

static int implements_promise_like(Type *from, Type *to, unsigned depth,
                                   const TypePair *path) {
  /* PromiseLike requires just then. Compare its callback and result as a
   * method, independently of the receiver check at a call or await. */
  Type any = {.kind = TYPE_ANY};
  /* The caller chooses the two result types. A fixed return such as
   * PromiseLike<number> cannot satisfy every choice. Erase only the
   * implementation method's own variables, preserving the enclosing T. */
  Node success = {.kind = N_TYPE_PARAMETER}, failure = {.kind = N_TYPE_PARAMETER};
  Type a = {.kind = TYPE_UNKNOWN, .syntax = &success};
  Type b = {.kind = TYPE_UNKNOWN, .syntax = &failure};
  Type output = {.kind = TYPE_UNION, .element = &a, .result = &b};
  Type result = {.kind = TYPE_PROMISE, .name = "PromiseLike", .element = &output};
  Type eventual_a = {.kind = TYPE_PROMISE, .name = "PromiseLike", .element = &a};
  Type eventual_b = {.kind = TYPE_PROMISE, .name = "PromiseLike", .element = &b};
  Type fulfilled = {.kind = TYPE_UNION, .element = &a, .result = &eventual_a};
  Type rejected = {.kind = TYPE_UNION, .element = &b, .result = &eventual_b};
  Type accept = {.kind = ZX_FUNCTION,
                 .arity = 1,
                 .required = 1,
                 .parameters = &to->element,
                 .result = &fulfilled};
  Type *reason = &any;
  Type reject = {.kind = ZX_FUNCTION,
                 .arity = 1,
                 .required = 1,
                 .parameters = &reason,
                 .result = &rejected};
  Type *parameters[] = {&accept, &reject};
  Type then = {.kind = ZX_FUNCTION,
               .method_signature = 1,
               .arity = 2,
               .parameters = parameters,
               .result = &result};
  Symbol method = {.name = "then", .type = &then};
  Type shape = {.kind = ZX_OBJECT, .properties = &method};
  for (Symbol *field = from->properties; field; field = field->next) {
    if (field->type && !strcmp(field->name, "then")) {
      Node *decl = field->type->syntax;
      TypePair pair = {from, to, path, decl ? decl->type_parameters : NULL};
      return assignable(from, &shape, depth + 1, &pair);
    }
  }
  return 0;
}

static int assignable(Type *from, Type *to, unsigned depth, const TypePair *path) {
  if (!from || !to) {
    return 0;
  }
  if (erased_parameter(path, from) || erased_parameter(path, to)) {
    return 1;
  }
  from = contextual_parameter(path, from);
  to = contextual_parameter(path, to);
  if (from->kind == TYPE_NEVER) {
    return 1;
  }
  if (to->kind == TYPE_NEVER && from->kind != TYPE_UNION) {
    return 0;
  }
  if (depth < 64 && ((from->syntax && from->syntax->kind == N_PROPERTY) ||
                     (to->syntax && to->syntax->kind == N_PROPERTY) ||
                     (to->syntax && to->syntax->kind == N_TYPE_NAME &&
                      !strcmp(to->syntax->text, "Pick")))) {
    Projection a, b;
    int target = projection(to, &b);
    if (target && projection(from, &a)) {
      if (a.presence < b.presence || a.nonnull < b.nonnull) {
        return 0;
      }
      if (a.keys && b.keys && !assignable(b.keys, a.keys, depth + 1, path)) {
        return 0;
      }
      if (a.keys && !b.keys &&
          (!a.keys->syntax || a.keys->syntax->kind != N_TYPE_KEYOF ||
           !frontend_key_subset(b.base, a.keys->syntax->a->type))) {
        return 0;
      }
      if (a.base->syntax && a.base->syntax == b.base->syntax) {
        return 1;
      }
      return assignable(a.base, b.base, depth + 1, path);
    }
    if (target && b.keys && b.presence >= 0 && frontend_empty_structure(from) &&
        from->kind == ZX_OBJECT) {
      return 0;
    }
  }
  if (to->syntax && to->syntax->kind == N_TYPE_PARAMETER) {
    Type *spread = single_variadic(from);
    if (spread && !from->readonly_array && depth < 64) {
      return assignable(spread, to, depth + 1, path);
    }
    /* A join can hold several views of one parameter, narrowed differently on
     * each path. The union fits when every member does. */
    if (from->kind == TYPE_UNION && !from->syntax && depth < 64) {
      return assignable(from->element, to, depth + 1, path) &&
             assignable(from->result, to, depth + 1, path);
    }
    /* The constraint supplies an upper bound, not a concrete substitute for
     * the target. U extends T is assignable to T, including via V extends U. */
    if (from == to || from->kind == TYPE_ANY) {
      return 1;
    }
    if (from->syntax && from->syntax->kind == N_TYPE_INTERSECTION &&
        (from->syntax->a->type == to || from->syntax->b->type == to)) {
      return 1;
    }
    /* A class extending a constructor parameter has the static side of
     * that exact base. A class with only the same constraint does not. */
    if (from->constructor && from->syntax && from->syntax->kind == N_FUNCTION) {
      Node *shape = from->syntax->annotation;
      Node *base = shape && shape->kind == N_TYPE_OBJECT ? shape->c : NULL;
      if (base && base->kind == N_TYPE_INITIALIZER && (base->flags & F_CONSTRUCT) &&
          base->a->type == to) {
        return 1;
      }
    }
    if (from->syntax == to->syntax && depth < 64) {
      return mapped_presence(from) >= mapped_presence(to) &&
             assignable(from->element, to->element, depth + 1, path);
    }
    if (mapped_presence(to) < 0 && frontend_empty_structure(from)) {
      return 1;
    }
    return depth < 64 && from->syntax && from->syntax->kind == N_TYPE_PARAMETER &&
           from->element && assignable(from->element, to, depth + 1, path);
  }
  if (to->kind == TYPE_UNION && to->syntax && to->syntax->kind == N_TYPE_KEYOF) {
    if (to->conditional && from->kind != TYPE_ANY && from->syntax &&
        from->syntax->kind == N_TYPE_KEYOF &&
        (!from->conditional || from->conditional->source != to->conditional->source ||
         from->conditional->start != to->conditional->start)) {
      return 0;
    }
    if (from == to || from->kind == TYPE_ANY ||
        (from->syntax && from->syntax->kind == N_TYPE_KEYOF &&
         frontend_key_subset(from->syntax->a->type, to->syntax->a->type))) {
      return 1;
    }
    return depth < 64 && from->syntax && from->syntax->kind == N_TYPE_PARAMETER &&
           assignable(from->element, to, depth + 1, path);
  }
  /* A symbolic intersection still requires both operands. Its unknown
   * representation only describes the lack of known concrete members. */
  if (to->kind == TYPE_UNKNOWN && to->syntax &&
      to->syntax->kind == N_TYPE_INTERSECTION) {
    return from == to ||
           (depth < 64 && assignable(from, to->syntax->a->type, depth + 1, path) &&
            assignable(from, to->syntax->b->type, depth + 1, path));
  }
  if (from == to || to->kind == TYPE_UNKNOWN || to->kind == TYPE_ANY ||
      from->kind == TYPE_ANY) {
    return 1;
  }
  if (to->conditional) {
    Node *a = from->conditional, *b = to->conditional;
    /* Instantiation can copy a conditional's syntax. Match both the
     * declaration and its checked type before accepting a deferred union. */
    if (a != b && (!a || a->source != b->source || a->start != b->start ||
                   !a->a->type || a->a->type != b->a->type)) {
      return 0;
    }
    if (to->kind == TYPE_UNION && from->kind == TYPE_UNION) {
      return 1;
    }
  }
  if (to->kind == TYPE_INDEXED) {
    return from->kind == TYPE_INDEXED && from->nonnull_generic >= to->nonnull_generic &&
           depth < 64 && assignable(from->element, to->element, depth + 1, path) &&
           assignable(from->result, to->result, depth + 1, path);
  }
  /* An expression of type void can discard its value. Only an explicit
   * undefined result guarantees that no other value is returned. */
  if (from->kind == ZX_VOID && to->kind == ZX_VOID) {
    return !to->name || from->name != NULL;
  }
  if (frontend_same_application(from, to) ||
      (path && from->kind == ZX_OBJECT && to->kind == ZX_OBJECT &&
       aligned_application(from, to, path, 0))) {
    return 1;
  }
  if (depth > 64) {
    return 0;
  }
  /* Explicit variance relates applications of the very same declaration.
   * Unannotated parameters still need the ordinary structural comparison. */
  Node *generic = from->scope && to->scope ? frontend_applied_declaration(from) : NULL;
  if (generic && generic == frontend_applied_declaration(to)) {
    int complete = 1;
    for (Node *p = generic->type_parameters; p; p = p->next) {
      unsigned variance = p->flags & (F_VARIANCE_IN | F_VARIANCE_OUT);
      Type *a = frontend_applied_argument(from, p),
           *b = frontend_applied_argument(to, p);
      if (a && b && (a->kind == TYPE_ANY || b->kind == TYPE_ANY)) {
        /* It fits in both directions, wherever the members have it. */
        continue;
      }
      if (!variance) {
        complete &= path && same_argument(path, a, b);
        continue;
      }
      if (!a || !b) {
        complete = 0;
        continue;
      }
      if (((variance & F_VARIANCE_IN) && !assignable(b, a, depth + 1, path)) ||
          ((variance & F_VARIANCE_OUT) && !assignable(a, b, depth + 1, path))) {
        return 0;
      }
    }
    if (complete) {
      return 1;
    }
  }
  if (from->kind == TYPE_UNION) {
    return assignable(from->element, to, depth + 1, path) &&
           assignable(from->result, to, depth + 1, path);
  }
  if (from->kind == ZX_STRING && from->syntax &&
      from->syntax->kind == N_TYPE_TEMPLATE &&
      (to->kind == TYPE_UNION || to->kind == TYPE_LITERAL)) {
    Node *span = from->syntax->items;
    Type *input = span && span->next && !span->next->next ? span->type : NULL;
    const char *mapping = NULL;
    if (input && input->kind == ZX_STRING && input->syntax &&
        input->syntax->kind == N_TYPE_NAME) {
      mapping = input->syntax->text;
      input = input->element;
    }
    if (input && input->syntax && input->syntax->kind == N_TYPE_PARAMETER &&
        template_bound_fits(span, input->element, mapping, to, depth)) {
      return 1;
    }
  }
  if (to->kind == TYPE_UNION) {
    if (from->kind == TYPE_UNKNOWN && !from->syntax && unknown_constituents(to) == 7) {
      return 1;
    }
    /* Preserve identity in T | null, but compare the entire constraint when
     * its alternatives span several members of the target union. */
    if (union_member(from, to, depth, path)) {
      return 1;
    }
    if (from->kind == ZX_BOOLEAN && !from->syntax) {
      /* A union can have the two values of boolean apart. */
      Type yes = {.kind = TYPE_LITERAL, .element = from, .name = "true"};
      Type no = {.kind = TYPE_LITERAL, .element = from, .name = "false"};
      return union_member(&yes, to, depth, path) && union_member(&no, to, depth, path);
    }
    if (from->kind == ZX_OBJECT || (from->kind == ZX_ARRAY && from->syntax &&
                                    from->syntax->kind == N_TYPE_TUPLE)) {
      return discriminated_union(from, to, depth, path);
    }
    return from->syntax && from->syntax->kind == N_TYPE_PARAMETER && from->element &&
           (from->element->kind == TYPE_UNION || from->element->kind == ZX_BOOLEAN) &&
           assignable(from->element, to, depth + 1, path);
  }
  if (from->syntax && from->syntax->kind == N_TYPE_PARAMETER) {
    Type *spread = single_variadic(to);
    if (spread && depth < 64) {
      Type *bound = from;
      for (unsigned i = 0;
           i < 64 && bound && bound->syntax && bound->syntax->kind == N_TYPE_PARAMETER;
           i++) {
        bound = bound->element;
      }
      return (to->readonly_array || !frontend_readonly_array(bound)) &&
             assignable(from, spread, depth + 1, path);
    }
    /* An open mapped type supplies an object even when its source parameter
     * has no known members. It still cannot promise a specific property. */
    if ((from->mapped_presence || from->mapped_readonly) && to->kind == ZX_OBJECT &&
        !to->properties && !to->number_index && !to->symbol_index &&
        (!to->element || to->element->kind == TYPE_ANY) && !to->name) {
      return 1;
    }
    Node *map = to->syntax;
    if (map && map->kind == N_PROPERTY && (map->flags & F_MAPPED) &&
        !(map->flags & F_DEFINITE) && map->a->kind == N_TYPE_KEYOF &&
        map->a->a->type == from && map->type && map->type->kind == TYPE_INDEXED &&
        map->type->element == from && map->type->result == map->a->type &&
        (!map->d || frontend_filters_keys(map->d, map->text))) {
      return 1;
    }
    return assignable(from->element, to, depth + 1, path);
  }
  if (to->kind == ZX_STRING && to->syntax && to->syntax->kind == N_TYPE_NAME &&
      to->element) {
    if (from->kind == ZX_STRING && from->syntax && from->syntax->kind == N_TYPE_NAME &&
        from->element && !strcmp(from->syntax->text, to->syntax->text)) {
      return assignable(from->element, to->element, depth + 1, path);
    }
    if (from->kind != TYPE_LITERAL || from->element->kind != ZX_STRING) {
      return 0;
    }
    char *mapped = frontend_map_string(to->syntax->text, from->name);
    int fits = !strcmp(mapped, from->name);
    free(mapped);
    Type *input = to->element;
    while (input->kind == ZX_STRING && input->syntax &&
           input->syntax->kind == N_TYPE_NAME && input->element) {
      input = input->element;
    }
    return fits && assignable(from, input, depth + 1, path);
  }
  if (to->syntax && to->syntax->kind == N_TYPE_TEMPLATE) {
    if (from->syntax && from->syntax->kind == N_TYPE_TEMPLATE) {
      return compatible_templates(from->syntax->items, to->syntax->items, depth);
    }
    return from->kind == TYPE_LITERAL && from->element->kind == ZX_STRING &&
           matches_template(to->syntax->items, from->name, strlen(from->name));
  }
  if (to->kind == ZX_STRING && to->syntax && to->syntax->kind == N_TYPE_INTERSECTION &&
      to->element && to->result) {
    return assignable(from, to->element, depth + 1, path) &&
           assignable(from, to->result, depth + 1, path);
  }
  if (from->kind == TYPE_LITERAL) {
    if (to->kind == TYPE_LITERAL) {
      /* Equal numeric values do not make unrelated enums interchangeable.
       * A string enum member requires the declared enum identity. */
      if (to->result && from->result != to->result &&
          (from->result || to->element->kind == ZX_STRING)) {
        return 0;
      }
      return from->element->kind == to->element->kind && !strcmp(from->name, to->name);
    }
    return assignable(from->element, to, depth + 1, path);
  }
  /* Numeric enum members retain their parent in result. A broad number
   * can enter that enum, while literal numbers still match a named value. */
  if (from->kind == ZX_NUMBER && to->kind == TYPE_LITERAL &&
      to->element->kind == ZX_NUMBER && to->result) {
    return 1;
  }
  /* An empty structural type, including a class with no instance members,
   * admits every non-nullish value. Enum objects retain their identity. */
  if (to->kind == ZX_OBJECT && !private_names_assignable(from, to, 0)) {
    return 0;
  }
  if (from->kind == TYPE_NON_PRIMITIVE && weak_type(to)) {
    return 1;
  }
  if (check_disjoint_weak_type(from, to)) {
    return 0;
  }
  if (frontend_empty_structure(to)) {
    return from->kind != ZX_NULL && from->kind != ZX_VOID && from->kind != TYPE_UNKNOWN;
  }
  if (to->kind == TYPE_SYMBOL && to->syntax && to->syntax->kind == N_TYPE_NAME &&
      !strcmp(to->syntax->text, "unique symbol")) {
    return from->kind == TYPE_SYMBOL && from->syntax == to->syntax;
  }
  if (from->kind == TYPE_SYMBOL && to->kind == ZX_OBJECT && to->library_name &&
      !strcmp(to->library_name, "Symbol")) {
    return 1;
  }
  if (to->kind == ZX_OBJECT && to->name) {
    if (!strcmp(to->name, "Iterable") && to->result) {
      if (from->kind == ZX_STRING) {
        return assignable(from, to->result, depth + 1, path);
      }
      if (from->kind == ZX_ARRAY) {
        return assignable(from->element, to->result, depth + 1, path);
      }
      if (from->name && from->result &&
          (!strcmp(from->name, "Generator") || !strcmp(from->name, "ArrayIterator") ||
           !strcmp(from->name, "Set") || !strcmp(from->name, "Map") ||
           !strcmp(from->name, "Iterable"))) {
        return assignable(from->result, to->result, depth + 1, path);
      }
    }
    if (!strcmp(to->name, "AsyncIterable") && to->result && from->name &&
        from->result &&
        (!strcmp(from->name, "AsyncGenerator") ||
         !strcmp(from->name, "AsyncIterable"))) {
      return assignable(from->result, to->result, depth + 1, path);
    }
    if (!strcmp(to->name, "Object")) {
      /* A declared member can hide the inherited Object method. */
      for (Symbol *p = from->properties; p; p = p->next) {
        if (!strcmp(p->name, "toString")) {
          Type text = {.kind = ZX_STRING};
          Type method = {.kind = ZX_FUNCTION, .result = &text};
          return assignable(p->type, &method, depth + 1, path);
        }
      }
      return from->kind != ZX_NULL && from->kind != ZX_VOID &&
             from->kind != TYPE_UNKNOWN;
    }
    int scalar = !strcmp(to->name, "Number")    ? ZX_NUMBER
                 : !strcmp(to->name, "String")  ? ZX_STRING
                 : !strcmp(to->name, "Boolean") ? ZX_BOOLEAN
                                                : 0;
    if (scalar) {
      return from->kind == scalar ||
             (from->kind == ZX_OBJECT && from->name && !strcmp(from->name, to->name));
    }
  }
  /* An array supplies a numeric index even when the structural target
   * has no named members. */
  if (from->kind == ZX_ARRAY && to->kind == ZX_OBJECT && to->number_index &&
      !to->element && !to->properties && !to->symbol_index && !to->library_name) {
    return assignable(from->element, to->number_index, depth + 1, path);
  }
  /* A tuple supplies individual properties in addition to its numeric
   * index. Do not let the index imply that an absent position exists. */
  if (from->kind == ZX_ARRAY && from->syntax && from->syntax->kind == N_TYPE_TUPLE &&
      to->kind == ZX_OBJECT && to->properties && !to->library_name && !to->element) {
    Type length = {.kind = ZX_NUMBER};
    Symbol size = {.name = "length", .type = &length, .next = from->properties};
    Type shape = {
        .kind = ZX_OBJECT, .properties = &size, .number_index = from->element};
    return assignable(&shape, to, depth + 1, path);
  }
  /* Strings and arrays structurally satisfy length-only views. */
  if ((from->kind == ZX_STRING || from->kind == ZX_ARRAY) && to->kind == ZX_OBJECT &&
      !to->name && !to->library_name && !to->element && !to->symbol_index &&
      !to->number_index && to->properties && !to->properties->next &&
      !strcmp(to->properties->name, "length")) {
    Type length = {.kind = ZX_NUMBER};
    return assignable(&length, to->properties->type, depth + 1, path);
  }
  if (to->kind == TYPE_NON_PRIMITIVE) {
    return from->kind == TYPE_NON_PRIMITIVE || from->kind == ZX_OBJECT ||
           from->kind == ZX_ARRAY || from->kind == ZX_FUNCTION ||
           from->kind == TYPE_ELEMENT || from->kind == TYPE_PROMISE;
  }
  if (to->number_index && to->name &&
      (from->kind == ZX_ARRAY || from->kind == ZX_STRING)) {
    if (!strcmp(to->name, "ArrayLike")) {
      return assignable(from->kind == ZX_ARRAY ? from->element : from, to->number_index,
                        depth + 1, path);
    }
    if (!strcmp(to->name, "ConcatArray") && from->kind == ZX_ARRAY &&
        !from->numeric_view) {
      return assignable(from->element, to->number_index, depth + 1, path);
    }
  }
  /* A constructor can itself be a resource. Class and interface members
   * retain their computed key on the declaration, whereas object literals
   * store a protocol slot. A string with the same spelling is not a symbol. */
  if (to->kind == ZX_OBJECT && to->library_name &&
      (!strcmp(to->library_name, "Disposable") ||
       !strcmp(to->library_name, "AsyncDisposable"))) {
    int index = !strcmp(to->library_name, "AsyncDisposable");
    Type *method = from->disposal[index];
    for (Symbol *p = from->properties; !method && p; p = p->next) {
      if (!p->optional && p->declaration &&
          frontend_disposal_key(p->declaration->d) == index) {
        method = p->type;
      }
    }
    return method && assignable(method, to->disposal[index], depth + 1, path);
  }
  int primitive =
      from->kind == ZX_STRING || from->kind == ZX_NUMBER || from->kind == ZX_BOOLEAN;
  if (primitive && to->kind == ZX_OBJECT && !to->name && !to->library_name &&
      !to->element && (!to->number_index || from->kind == ZX_STRING) &&
      !to->symbol_index && (to->properties || to->number_index)) {
    return primitive_shape(from, to, depth, path);
  }
  if (from->kind == ZX_ARRAY && to->kind == ZX_OBJECT && !to->name &&
      !to->library_name && !to->element && !to->symbol_index && to->properties) {
    if (from->numeric_view) {
      /* ArrayBufferView is structural. Check the declared buffer, offset and
       * length without adding methods from ordinary Array.prototype. */
      Type shape = {.kind = ZX_OBJECT, .properties = from->properties};
      return assignable(&shape, to, depth + 1, path);
    }
    return primitive_shape(from, to, depth, path);
  }
  /* A callable can refer back to itself through a field or its result.
   * Close only the recursive edge: the outer comparison still checks every
   * remaining property and the signatures. */
  TypePair callable = {from, to, path, NULL};
  if (from->kind == ZX_FUNCTION && to->kind == ZX_FUNCTION) {
    for (const TypePair *seen = path; seen; seen = seen->parent) {
      if (seen->from == from && seen->to == to) {
        return 1;
      }
    }
    path = &callable;
  }
  if (to->properties &&
      (((primitive || from->kind == ZX_FUNCTION) && to->kind == from->kind) ||
       ((from->kind == ZX_FUNCTION || (primitive && from->properties)) &&
        to->kind == ZX_OBJECT && !to->name))) {
    /* Functions and branded primitives must supply the required fields
     * of the target, even when both operands have the same runtime kind. */
    for (Symbol *field = to->properties; field; field = field->next) {
      Symbol *actual = from->properties;
      while (actual && strcmp(actual->name, field->name)) {
        actual = actual->next;
      }
      if ((!field->optional && (!actual || actual->optional)) ||
          (actual && !assignable(actual->type, field->type, depth + 1, path))) {
        return 0;
      }
    }
    /* Matching fields alone cannot establish call compatibility. */
    if (to->kind != ZX_FUNCTION) {
      return 1;
    }
  }
  if (to->kind == TYPE_PROMISE) {
    if (from->kind == TYPE_PROMISE) {
      return (!from->name || to->name) &&
             assignable(from->element, to->element, depth + 1, path);
    }
    if (to->name && from->kind == ZX_OBJECT) {
      return implements_promise_like(from, to, depth, path);
    }
  }
  if (from->kind != to->kind) {
    return 0;
  }
  if (from->kind == ZX_ARRAY) {
    if (from->numeric_view != to->numeric_view ||
        (from->readonly_array && !to->readonly_array)) {
      return 0;
    }
    /* An element union alone cannot distinguish [X, Y] from [Y, X] or
     * require that an array actually has the target's fixed positions. */
    if (to->syntax && to->syntax->kind == N_TYPE_TUPLE) {
      Node *target = to->syntax->items;
      Node *source =
          from->syntax && from->syntax->kind == N_TYPE_TUPLE ? from->syntax : NULL;
      if (!source) {
        /* Iterator entries and interfaces can provide fixed numeric slots
         * without using tuple syntax. */
        if (target && target->kind == N_TYPE_TUPLE_ITEM && (target->flags & F_REST)) {
          return !target->next && !variadic_parameter(target) &&
                 assignable(from->element, target->type, depth + 1, path);
        }
        size_t count = 0;
        for (Symbol *field = from->properties; field; field = field->next) {
          if (!*field->name || field->name[strspn(field->name, "0123456789")]) {
            continue;
          }
          size_t index = strtoul(field->name, NULL, 10);
          Node *slot = target;
          while (slot && index > 0) {
            index--;
            slot = slot->next;
          }
          if (!slot || !assignable(field->type, slot->type, depth + 1, path)) {
            return 0;
          }
          count++;
        }
        return count && count == to->arity;
      }
      if (to->rest_tail && from->required < to->required) {
        return 0;
      }
      size_t remaining = from->arity;
      for (Node *item = source->items; item; item = item->next) {
        if (to->rest_tail && remaining == to->rest_tail && target &&
            target->kind == N_TYPE_TUPLE_ITEM && (target->flags & F_REST)) {
          target = target->next;
        }
        remaining--;
        Type *wanted = variadic_parameter(target);
        if (wanted) {
          Type *given = variadic_parameter(item);
          if (!given || !assignable(given, wanted, depth + 1, path)) {
            return 0;
          }
          target = target->next;
          continue;
        }
        /* A fixed tuple bound guarantees each position even when the
         * actual argument is a subtype of that bound. */
        Type *given = variadic_parameter(item);
        Type *bound = given ? given->element : NULL;
        if (bound && !to->rest && bound->syntax &&
            bound->syntax->kind == N_TYPE_TUPLE && !bound->rest &&
            bound->required == bound->arity) {
          for (Node *slot = bound->syntax->items; slot; slot = slot->next) {
            if (!target || !assignable(slot->type, target->type, depth + 1, path)) {
              return 0;
            }
            target = target->next;
          }
          continue;
        }
        if (!target || !assignable(item->type, target->type, depth + 1, path)) {
          return 0;
        }
        if (target->kind != N_TYPE_TUPLE_ITEM || !(target->flags & F_REST)) {
          if (item->kind == N_TYPE_TUPLE_ITEM &&
              ((item->flags & F_REST) || target->kind != N_TYPE_TUPLE_ITEM)) {
            return 0;
          }
          target = target->next;
        }
      }
      if (target && (target->kind != N_TYPE_TUPLE_ITEM || variadic_parameter(target))) {
        return 0;
      }
    }
    /* Numeric views get their members from the view kind above, apart from
     * those an interface declares on top of one. Tuple positions are indexed
     * elements, not additional named properties. */
    int declared = to->syntax && to->syntax->kind == N_INTERFACE;
    for (Symbol *field = to->numeric_view && !declared ? NULL : to->properties; field;
         field = field->next) {
      if (field->name[0] && !field->name[strspn(field->name, "0123456789")]) {
        continue;
      }
      if (!strcmp(field->name, "length") && from->syntax &&
          from->syntax->kind == N_TYPE_TUPLE && field->type->kind == TYPE_LITERAL &&
          !from->rest && from->arity == from->required &&
          strtod(field->type->name, NULL) == from->arity) {
        continue;
      }
      Symbol *actual = from->properties;
      while (actual && strcmp(actual->name, field->name)) {
        actual = actual->next;
      }
      /* Intersecting an array with Iterable<T> materializes its protocol
       * method. Built-in arrays already provide it through their element type. */
      if (!actual && !strcmp(field->name, "[Symbol.iterator]") &&
          field->type->kind == ZX_FUNCTION && field->type->result &&
          field->type->result->name && !strcmp(field->type->result->name, "Iterator") &&
          assignable(from->element, field->type->result->result, depth + 1, path)) {
        continue;
      }
      if ((!field->optional && (!actual || actual->optional)) ||
          (actual && !assignable(actual->type, field->type, depth + 1, path))) {
        return 0;
      }
    }
    /* Fixed tuple positions were checked individually. Their element union
     * may also include a discriminant removed for this particular arm. */
    if (to->syntax && to->syntax->kind == N_TYPE_TUPLE) {
      return 1;
    }
    return assignable(from->element, to->element, depth + 1, path);
  }
  if (from->kind == ZX_FUNCTION) {
    if (to->name && !strcmp(to->name, "Function")) {
      return 1;
    }
    if (from->name && !strcmp(from->name, "Function")) {
      /* The broad Function interface has no concrete call signature. */
      return 0;
    }
    /* The implementation is private to an overload set, including when
     * the overloaded function is supplied as an argument. */
    if (from->next && from->syntax && from->syntax->kind == N_FUNCTION &&
        from->syntax->c) {
      from = from->next;
    }
    if (to->next && to->syntax && to->syntax->kind == N_FUNCTION && to->syntax->c) {
      to = to->next;
    }
    if (!from->next && !to->next) {
      if (!from->syntax || !from->syntax->type_parameters) {
        return signature_assignable(from, to, depth, path);
      }
      TypePair pair = {from, to, path, NULL};
      for (size_t i = 0; i < from->arity && i < to->arity; i++) {
        Type *param = from->parameters[i];
        if (signature_parameter(from, param) && param->syntax->annotation &&
            !assignable(to->parameters[i], param->element, depth + 1, &pair)) {
          return 0;
        }
      }
      return signature_assignable(from, to, depth, &pair);
    }
    for (Type *required = to; required; required = required->next) {
      Type *candidate = from;
      for (; candidate; candidate = candidate->next) {
        Node *decl = candidate->syntax;
        Node *erased =
            decl && (decl->kind == N_TYPE_FUNCTION || decl->kind == N_FUNCTION)
                ? decl->type_parameters
                : NULL;
        Node *target = required->syntax;
        Node *variables =
            target && (target->kind == N_TYPE_FUNCTION || target->kind == N_FUNCTION)
                ? target->type_parameters
                : NULL;
        TypePair context = {candidate, required, path, variables};
        TypePair pair = {candidate, required, &context, erased};
        if (candidate->constructor == required->constructor &&
            signature_assignable(candidate, required, depth, &pair)) {
          break;
        }
      }
      if (!candidate) {
        return 0;
      }
    }
    return 1;
  }
  if (from->kind == ZX_OBJECT) {
    /* Re-instantiating a recursive method may produce fresh views of both
     * receivers. Only close a comparison if the applications on each side
     * match the earlier pair under the current method bindings. */
    for (const TypePair *seen = path; seen; seen = seen->parent) {
      if ((seen->from == from && seen->to == to) ||
          (seen->from->kind == ZX_OBJECT && seen->to->kind == ZX_OBJECT &&
           aligned_application(from, seen->from, path, 0) &&
           aligned_application(to, seen->to, path, 0))) {
        return 1;
      }
    }
    if (stated_application(from, to, path) ||
        (path && covered_application(from, to, path))) {
      return 1;
    }
    from = frontend_expanded(from);
    to = frontend_expanded(to);
    TypePair pair = {from, to, path, NULL};
    path = &pair;
    for (int i = 0; i < 2; i++) {
      if (to->disposal[i] &&
          !assignable(from->disposal[i], to->disposal[i], depth + 1, path)) {
        return 0;
      }
    }
    if (to->syntax && (to->syntax->flags & F_MAPPED) &&
        to->syntax->kind == N_PROPERTY && to->syntax->a && to->syntax->a->type &&
        to->syntax->a->type->syntax &&
        to->syntax->a->type->syntax->kind == N_TYPE_PARAMETER &&
        from->syntax != to->syntax) {
      return 0;
    }
    for (Symbol *p = to->properties; p; p = p->next) {
      Symbol *q = from->properties;
      for (; q; q = q->next) {
        if (!strcmp(p->name, q->name)) {
          break;
        }
      }
      if (q && q->declaration != p->declaration) {
        Node *expected = p->declaration, *actual = q->declaration;
        if ((expected && (expected->flags & F_PRIVATE)) ||
            (actual && (actual->flags & F_PRIVATE))) {
          return 0;
        }
        /* An interface extending a class inherits the origin of its protected
         * members. A subclass can widen access, but an unrelated declaration
         * cannot provide that member, even if it is public. */
        if (expected && (expected->flags & F_PROTECTED)) {
          Node *owner = actual && actual->declaring_class ? actual->declaring_class
                                                          : from->syntax;
          if (!check_derives_from(owner, expected->declaring_class)) {
            return 0;
          }
        } else if (actual && (actual->flags & F_PROTECTED)) {
          return 0;
        }
      }
      if (q && q->optional && !p->optional) {
        return 0;
      }
      Type text = {.kind = ZX_STRING};
      Type method = {.kind = ZX_FUNCTION, .result = &text};
      Type *value = q ? q->type : !strcmp(p->name, "toString") ? &method : NULL;
      if (!value) {
        if (!p->optional) {
          return 0;
        }
        continue;
      }
      // Optional properties accept an explicitly supplied undefined value
      // under the frontend's strict (non-exact-optional) TypeScript rules.
      Type absent = {.kind = ZX_VOID},
           optional = {.kind = TYPE_UNION, .element = p->type, .result = &absent};
      if (!assignable(value, p->optional ? &optional : p->type, depth + 1, path)) {
        return 0;
      }
    }
    if (to->number_index) {
      Type *index = from->number_index ? from->number_index : from->element;
      /* Merged interfaces have no implicit numeric index. The wildcard
       * string signature covers a numeric signature only when both return any. */
      if (!index && from->syntax && from->syntax->kind == N_INTERFACE &&
          !(to->element && to->element->kind == TYPE_ANY &&
            to->number_index->kind == TYPE_ANY)) {
        return 0;
      }
      if (index && !assignable(index, to->number_index, depth + 1, path)) {
        return 0;
      }
      for (Symbol *p = from->properties; p; p = p->next) {
        /* Optional numeric positions can be absent. Unlike a string
         * dictionary, a numeric index must also admit the missing value. */
        Type missing = {.kind = ZX_VOID, .name = "undefined"};
        if (frontend_numeric_member_name(p->name) &&
            (!assignable(p->type, to->number_index, depth + 1, path) ||
             (p->optional &&
              !assignable(&missing, to->number_index, depth + 1, path)))) {
          return 0;
        }
      }
    }
    if (to->element) {
      // Interfaces can gain fields through declaration merging; unlike object
      // literals, their named fields do not imply a string index signature.
      if (!from->element && from->syntax && from->syntax->kind == N_INTERFACE &&
          to->element->kind != TYPE_ANY) {
        return 0;
      }
      if (from->element && !assignable(from->element, to->element, depth + 1, path)) {
        return 0;
      }
      /* A pattern index constrains matching property names only. If a
       * broad string index is also declared, both constraints apply. */
      Node *shape = to->syntax;
      if (shape && shape->kind == N_INTERFACE) {
        shape = shape->annotation;
      }
      Node *indexes = shape && shape->kind == N_TYPE_OBJECT ? shape->items : NULL;
      for (Symbol *p = from->properties; p; p = p->next) {
        int pattern = 0, broad = 0;
        for (Node *index = indexes; index; index = index->next) {
          if (!index->text || strcmp(index->text, "[]") || !index->a ||
              !index->a->type || !index->annotation || !index->annotation->type) {
            continue;
          }
          Type *domain = index->a->type;
          if (domain->kind == ZX_STRING && domain->syntax &&
              domain->syntax->kind == N_TYPE_TEMPLATE) {
            pattern = 1;
            if (matches_template(domain->syntax->items, p->name, strlen(p->name)) &&
                !assignable(p->type, index->annotation->type, depth + 1, path)) {
              return 0;
            }
          } else if (domain->kind == ZX_STRING) {
            broad = 1;
          }
        }
        if ((!pattern || broad) && !assignable(p->type, to->element, depth + 1, path)) {
          return 0;
        }
      }
    }
  }
  return 1;
}

int check_assignable(Type *from, Type *to, unsigned depth) {
  return assignable(from, to, depth, NULL);
}

int check_implementation(Type *implementation, Type *overload) {
  Type from = *implementation, to = *overload;
  TypePair impl = {&from, &to, NULL, from.syntax ? from.syntax->type_parameters : NULL};
  TypePair sig = {&from, &to, &impl, to.syntax ? to.syntax->type_parameters : NULL};
  if (to.result->kind != ZX_VOID && !assignable(from.result, to.result, 0, &sig) &&
      !assignable(to.result, from.result, 0, &sig)) {
    return 0;
  }
  /* Implementations may return a union of their overload results. Parameter
   * compatibility still follows the ordinary signature relation. */
  /* Overload implementations are compared with the return contract erased,
   * including any narrowing promised only by an overload. */
  to.predicate = NULL;
  from.result = to.result;
  from.next = to.next = NULL;
  return signature_assignable(&from, &to, 0, &sig);
}
