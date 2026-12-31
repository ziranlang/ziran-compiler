#include "../checking/check.h"
#include <stdlib.h>
#include <string.h>

/* The primitive in a union subsumes its own literals, including every
 * member of a numeric enum. Mixed enums still have a distinct string arm. */
static int absorbs_literals(Type *primitive, Type *members) {
  if (primitive->syntax || primitive->name || primitive->properties ||
      (primitive->kind != ZX_NUMBER && primitive->kind != ZX_STRING &&
       primitive->kind != ZX_BOOLEAN && primitive->kind != TYPE_BIGINT)) {
    return 0;
  }
  if (members->kind == TYPE_UNION) {
    return absorbs_literals(primitive, members->element) &&
           absorbs_literals(primitive, members->result);
  }
  return members->kind == TYPE_LITERAL && members->element->kind == primitive->kind;
}

/* Whether MEMBERS has the literal VALUE: 2 if as a declared type, 1 if written. */
static int has_literal(Type *members, Type *value) {
  if (members->kind == TYPE_UNION) {
    int a = has_literal(members->element, value),
        b = a == 2 ? a : has_literal(members->result, value);
    return a > b ? a : b;
  }
  return members->kind == TYPE_LITERAL &&
                 members->element->kind == value->element->kind &&
                 members->result == value->result && !strcmp(members->name, value->name)
             ? 2 - members->written_value
             : 0;
}

static Type *union_of(Frontend *f, Type *a, Type *b) {
  Type *t = frontend_primitive(f, TYPE_UNION);
  t->element = a;
  t->result = b;
  t->written_value = a->written_value | b->written_value;
  return t;
}

/* MEMBERS without the written literals that OTHER has too, or only without those that
 * it has as declared types. */
static Type *without_written(Frontend *f, Type *members, Type *other, int declared) {
  if (!members->written_value) {
    return members;
  }
  if (members->kind == TYPE_UNION) {
    Type *a = without_written(f, members->element, other, declared),
         *b = without_written(f, members->result, other, declared);
    return a == members->element && b == members->result ? members
           : a && b                                      ? union_of(f, a, b)
           : a                                           ? a
                                                         : b;
  }
  return members->kind == TYPE_LITERAL && has_literal(other, members) > declared
             ? NULL
             : members;
}

Type *frontend_union(Frontend *f, Type *a, Type *b) {
  if (!a || (b && a->kind == TYPE_NEVER)) {
    return b;
  }
  if (!b || b->kind == TYPE_NEVER || a == b) {
    return a;
  }
  /* A declared literal type takes the place of the same literal written here, so
   * that `kind || "x"` still has the type of `kind` if that includes "x". A literal
   * written twice is there once. */
  a = without_written(f, a, b, 1);
  if (!a) {
    return b;
  }
  b = without_written(f, b, a, 0);
  if (!b) {
    return a;
  }
  if (a->kind == TYPE_ANY || b->kind == TYPE_ANY) {
    return a->kind == TYPE_ANY ? a : b;
  }
  if (absorbs_literals(a, b)) {
    return a;
  }
  if (absorbs_literals(b, a)) {
    return b;
  }
  if (a->kind == TYPE_LITERAL && b->kind == TYPE_LITERAL &&
      a->element->kind == ZX_BOOLEAN && b->element->kind == ZX_BOOLEAN &&
      strcmp(a->name, b->name)) {
    return frontend_primitive(f, ZX_BOOLEAN);
  }
  // Indexed reads from long tables can contribute the same primitive for
  // every row. Merge equal primitives before building a nested union.
  if (a->kind == b->kind && a->kind >= ZX_NUMBER && a->kind <= ZX_STRING &&
      !a->syntax && !b->syntax && !a->name && !b->name) {
    return a;
  }
  return union_of(f, a, b);
}

/* Values from the left operand which can actually be returned by a logical
 * operator. Nullish and false branches must not leak into `optional || {}`. */
Type *frontend_logical_left(Frontend *f, Type *t, const char *op) {
  if (!t) {
    return NULL;
  }
  if (t->kind == TYPE_UNION) {
    return frontend_union(f, frontend_logical_left(f, t->element, op),
                          frontend_logical_left(f, t->result, op));
  }
  if (!strncmp(op, "??", 2)) {
    return t->kind == ZX_VOID || t->kind == ZX_NULL ? NULL : t;
  }
  int truthy = strncmp(op, "&&", 2) != 0;
  if (t->kind == TYPE_LITERAL) {
    int kind = t->element->kind;
    int value = kind == ZX_STRING    ? *t->name != 0
                : kind == ZX_BOOLEAN ? !strcmp(t->name, "true")
                : kind == ZX_NUMBER  ? strtod(t->name, NULL) != 0
                                     : 1;
    return value == truthy ? t : NULL;
  }
  if (t->kind == ZX_VOID || t->kind == ZX_NULL) {
    return truthy ? NULL : t;
  }
  if (t->kind == ZX_OBJECT || t->kind == ZX_ARRAY || t->kind == ZX_FUNCTION ||
      t->kind == TYPE_ELEMENT) {
    return truthy ? t : NULL;
  }
  if (t->kind == ZX_BOOLEAN ||
      (!truthy && (t->kind == ZX_NUMBER || t->kind == ZX_STRING))) {
    Type *value = frontend_primitive(f, TYPE_LITERAL);
    value->element = t;
    value->name = t->kind == ZX_BOOLEAN  ? (truthy ? "true" : "false")
                  : t->kind == ZX_STRING ? ""
                                         : "0";
    return value;
  }
  return t;
}

Type *frontend_logical(Frontend *f, Type *left, Type *right, Node *expression) {
  /* Every symbol is truthy and non-nullish. The other operand of || or ??
   * cannot contribute its type, even when it is a new object literal. */
  if (left->kind == TYPE_SYMBOL) {
    return !strncmp(expression->text, "&&", 2) ? right : left;
  }
  Type *keep = frontend_logical_left(f, left, expression->text);
  // In TypeScript, a union with a dynamic result is itself dynamic.
  if (keep && keep->kind == TYPE_ANY) {
    return keep;
  }
  if (right->kind == TYPE_ANY) {
    return right;
  }
  // An empty array literal adds no possible elements to a typed array.
  // Keep a distinct empty branch for tuple and readonly array receivers.
  Node *other = expression->b;
  // Logical assignments already supply the target's contextual element type.
  if (expression->text[2] != '=' && frontend_kind(keep) == ZX_ARRAY &&
      other->kind == N_ARRAY && !other->items && !other->b && right->kind == ZX_ARRAY &&
      !right->syntax) {
    if (keep->kind == ZX_ARRAY && !keep->syntax && !keep->readonly_array &&
        !keep->numeric_view) {
      return keep;
    }
    right = frontend_primitive(f, ZX_ARRAY);
    right->element = frontend_primitive(f, TYPE_NEVER);
  }
  return frontend_union(f, keep, right);
}

/* A key filter can only retain the input key or drop it. A template or
 * different output key may require a property the original type lacks. */
int frontend_filters_keys(Node *name, const char *key) {
  if (name->kind == N_TYPE_CONDITIONAL) {
    return frontend_filters_keys(name->c, key) && frontend_filters_keys(name->d, key);
  }
  return name->kind == N_TYPE_NAME && !name->items &&
         (!strcmp(name->text, key) || !strcmp(name->text, "never"));
}

/* Is every key of source also a key of target? For generic operands,
 * follow bounds and distribute the key set in the opposite direction
 * to the operand's union or intersection. */
static int key_subset(Type *source, Type *target, unsigned depth) {
  if (!source || !target || depth > 48) {
    return 0;
  }
  if (source == target || (source->syntax && source->syntax == target->syntax &&
                           source->syntax->kind == N_TYPE_PARAMETER)) {
    return 1;
  }
  Node *a = source->syntax, *b = target->syntax;
  if (source->kind == TYPE_INDEXED && target->kind == TYPE_INDEXED) {
    while (source->kind == TYPE_INDEXED && target->kind == TYPE_INDEXED &&
           source->result == target->result && depth++ < 48) {
      source = source->element;
      target = target->element;
      if (source == target) {
        return 1;
      }
    }
    return 0;
  }
  if (a && a->kind == N_PROPERTY && (a->flags & F_MAPPED) && a->a &&
      a->a->kind == N_TYPE_KEYOF && a->a->a && a->d &&
      frontend_filters_keys(a->d, a->text)) {
    return key_subset(a->a->a->type, target, depth + 1);
  }
  if (target->kind == TYPE_UNION) {
    return key_subset(source, target->element, depth + 1) &&
           key_subset(source, target->result, depth + 1);
  }
  if (a && a->kind == N_TYPE_INTERSECTION) {
    return key_subset(a->a->type, target, depth + 1) &&
           key_subset(a->b->type, target, depth + 1);
  }
  if (source->kind == TYPE_UNION) {
    return key_subset(source->element, target, depth + 1) ||
           key_subset(source->result, target, depth + 1);
  }
  if (b && b->kind == N_TYPE_INTERSECTION) {
    return key_subset(source, b->a->type, depth + 1) ||
           key_subset(source, b->b->type, depth + 1);
  }
  return b && b->kind == N_TYPE_PARAMETER &&
         key_subset(source, target->element, depth + 1);
}

int frontend_key_subset(Type *source, Type *target) {
  return key_subset(source, target, 0);
}

/* A template is a numeric index only when the number placeholder
 * occupies the whole key. Each member of a union must qualify. */
int check_numeric_index(Type *key) {
  if (key->kind == TYPE_UNION) {
    return check_numeric_index(key->element) && check_numeric_index(key->result);
  }
  if (key->kind == TYPE_LITERAL) {
    return key->element->kind == ZX_NUMBER;
  }
  if (key->kind != ZX_STRING || !key->syntax || key->syntax->kind != N_TYPE_TEMPLATE) {
    return key->kind == ZX_NUMBER;
  }
  Node *span = key->syntax->items;
  return span && !span->text_length && span->type && span->type->kind == ZX_NUMBER &&
         span->next && !span->next->text_length && !span->next->next;
}

Type *frontend_indexed(Frontend *f, Type *object, Type *key) {
  if (object->kind == TYPE_NEVER) {
    return object;
  }
  if (key->kind == TYPE_ANY &&
      (object->element || object->number_index || object->symbol_index) &&
      (object->kind == ZX_ARRAY || object->kind == ZX_OBJECT)) {
    return frontend_union(f, frontend_union(f, object->element, object->number_index),
                          object->symbol_index);
  }
  if (key->kind == TYPE_LITERAL && key->element->kind == ZX_STRING &&
      !strcmp(key->name, "toString")) {
    Type *method = check_property(f, object, key->name);
    return method ? method : frontend_object_member(f, object, key->name);
  }
  if (key->kind == TYPE_NEVER) {
    return key;
  }
  if (object->syntax && object->syntax->kind == N_PROPERTY &&
      (object->syntax->flags & F_MAPPED) && object->syntax->type && object->syntax->a &&
      object->syntax->a->type && check_assignable(key, object->syntax->a->type, 0)) {
    /* Instantiate the mapped slot with the selected key, e.g. the string
     * subset of keyof T visited by a for-in loop. */
    Node *map = object->syntax;
    if (!map->d && object->scope && key != map->a->type && key->syntax &&
        key->syntax->kind == N_TYPE_KEYOF && map->a->kind == N_TYPE_KEYOF) {
      return frontend_mapped_value(f, object->scope, map, key);
    }
    return map->type;
  }
  /* A dependent key remains tied to the object selected by the caller.
   * A constraint alone cannot establish the value for every such key. */
  Type *bound = key;
  for (int i = 0;
       i < 64 && bound && bound->syntax && bound->syntax->kind == N_TYPE_PARAMETER;
       i++) {
    Node *constraint = bound->syntax->annotation;
    /* Intersecting keyof with a primitive restricts the usable key set,
     * while retaining the relationship with the original object. */
    if (constraint && constraint->kind == N_TYPE_INTERSECTION) {
      constraint = constraint->a->kind == N_TYPE_KEYOF ? constraint->a : constraint->b;
    }
    if (constraint && constraint->kind == N_TYPE_KEYOF && constraint->a->type &&
        bound->element &&
        (bound->element->kind == TYPE_UNION || object->kind == TYPE_INDEXED ||
         (object->syntax && object->syntax->kind == N_TYPE_PARAMETER)) &&
        frontend_key_subset(constraint->a->type, object)) {
      if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER &&
          object->element && object->element->kind == ZX_OBJECT &&
          object->element->element && bound->element && !bound->element->syntax) {
        return frontend_indexed(f, object->element, bound->element);
      }
      Type *read = frontend_primitive(f, TYPE_INDEXED);
      read->element = object;
      read->result = key;
      return read;
    }
    bound = bound->element;
  }
  if (object->syntax && object->syntax->kind == N_TYPE_NAME &&
      !strcmp(object->syntax->text, "Record") && object->syntax->items &&
      object->syntax->items->next &&
      check_assignable(key, object->syntax->items->type, 0)) {
    return object->syntax->items->next->type;
  }
  /* A deferred Pick<T, K> retains the indexed access T[K] in a generic
   * body. Other keys must still be checked against the projected set. */
  Node *projection = object->syntax;
  if (projection && projection->kind == N_TYPE_NAME &&
      !strcmp(projection->text, "Pick") && projection->items &&
      projection->items->next && projection->items->type &&
      projection->items->type != object &&
      check_assignable(key, projection->items->next->type, 0)) {
    return frontend_indexed(f, projection->items->type, key);
  }
  if (bound && bound->kind != TYPE_LITERAL && bound->syntax &&
      bound->syntax->kind == N_TYPE_KEYOF &&
      frontend_key_subset(bound->syntax->a->type, object)) {
    /* Keep the key's identity until instantiation. Two different keys of T
     * need not refer to properties with the same type. */
    Type *read = frontend_primitive(f, TYPE_INDEXED);
    read->element = object;
    read->result = key;
    return read;
  }
  /* Preserve K when looking through T extends Record<K, V>. Widening K to
   * its string constraint first loses the proof that the key belongs to T. */
  if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element &&
      object->element->syntax && object->element->syntax->kind == N_TYPE_NAME &&
      !strcmp(object->element->syntax->text, "Record")) {
    return frontend_indexed(f, object->element, key);
  }
  if (bound && bound != key) {
    return frontend_indexed(f, object, bound);
  }
  if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element) {
    return frontend_indexed(f, object->element, key);
  }
  if (object->kind == TYPE_UNION) {
    Type *a = frontend_indexed(f, object->element, key),
         *b = frontend_indexed(f, object->result, key);
    if ((!a || !b) && (a || b) && frontend_kind(object) == ZX_ARRAY &&
        key->kind == TYPE_LITERAL && key->element->kind == ZX_NUMBER) {
      return frontend_union(f, a ? a : b, frontend_undefined(f));
    }
    return a && b ? frontend_union(f, a, b) : NULL;
  }
  if (key->kind == TYPE_UNION) {
    Type *a = frontend_indexed(f, object, key->element),
         *b = frontend_indexed(f, object, key->result);
    return a && b ? frontend_union(f, a, b) : NULL;
  }
  if (object->kind == TYPE_ANY) {
    return key->kind == TYPE_ANY || frontend_property_key(key) ? object : NULL;
  }
  if (key->kind == TYPE_SYMBOL) {
    /* A unique symbol selects its declared member before a general symbol
     * index. Compare declaration identities, including through aliases. */
    if (key->syntax && key->syntax->kind == N_TYPE_NAME &&
        !strcmp(key->syntax->text, "unique symbol")) {
      for (Symbol *p = object->properties; p; p = p->next) {
        Node *decl = p->declaration;
        Node *name = decl && decl->kind == N_PROPERTY ? decl->d : NULL;
        if (name && name->type && name->type->syntax == key->syntax) {
          return check_property(f, object, p->name);
        }
      }
    }
    return object->symbol_index;
  }
  int kind = key->kind == TYPE_LITERAL ? key->element->kind : key->kind;
  if (kind != ZX_STRING && kind != ZX_NUMBER) {
    return NULL;
  }
  if (key->kind == TYPE_LITERAL) {
    if (object->library_name && !strcmp(object->library_name, "globalThis")) {
      return check_property(f, object, key->name);
    }
    for (Symbol *p = object->properties; p; p = p->next) {
      if (!strcmp(p->name, key->name)) {
        return check_property(f, object, p->name);
      }
    }
  }
  if (object->kind == ZX_ARRAY && key->kind == TYPE_LITERAL &&
      !strcmp(key->name, "length")) {
    return check_property(f, object, "length");
  }
  if (object->kind == ZX_ARRAY && !object->numeric_view && key->kind == TYPE_LITERAL &&
      kind == ZX_STRING && !frontend_numeric_member_name(key->name)) {
    const ArrayMethod *method = frontend_array_method(key->name);
    if (!object->readonly_array || !method || !method->mutates) {
      return frontend_primitive_member(f, f->library, object, key->name);
    }
  }
  if (object->kind == ZX_ARRAY && check_numeric_index(key)) {
    if (object->syntax && object->syntax->kind == N_TYPE_TUPLE) {
      return key->kind == TYPE_LITERAL ? object->result : object->element;
    }
    Type *items = NULL;
    if (object->properties) {
      // Tuple numeric indexing returns the union of its actual element types.
      if (key->kind == TYPE_LITERAL) {
        return NULL;
      }
      for (Symbol *p = object->properties; p; p = p->next) {
        items = frontend_union(f, items, p->type);
      }
    }
    return items ? items : object->element;
  }
  if (object->kind == ZX_STRING && kind == ZX_NUMBER) {
    return frontend_primitive(f, ZX_STRING);
  }
  if (kind == ZX_NUMBER && object->number_index) {
    return object->number_index;
  }
  if ((object->kind == ZX_OBJECT || object->kind == ZX_FUNCTION) && object->element) {
    return object->element;
  }
  return NULL;
}
