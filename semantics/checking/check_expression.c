#include "check.h"
#include "../../core/tree.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Evaluate only constant numeric operands. In particular a name cannot be
 * treated as a global constant until the binder has resolved its symbol. */
int source_enum_number(Node *n, double *out) {
  if (n->kind == N_NUMBER) {
    *out = n->number;
    return 1;
  }
  if (n->kind == N_NAME && n->symbol &&
      n->symbol->builtin == FRONTEND_GLOBAL_CONSTANT &&
      (!strcmp(n->text, "NaN") || !strcmp(n->text, "Infinity"))) {
    *out = !strcmp(n->text, "NaN") ? NAN : INFINITY;
    return 1;
  }
  double a, b;
  if (n->kind == N_UNARY &&
      (!strcmp(n->text, "+") || !strcmp(n->text, "-") || !strcmp(n->text, "~")) &&
      source_enum_number(n->a, &a)) {
    *out = !strcmp(n->text, "~")   ? zx_unary(NULL, 3, zx_number(a)).number
           : !strcmp(n->text, "-") ? -a
                                   : a;
    return 1;
  }
  if (n->kind == N_BINARY) {
    int op = binary_id(n->text);
    /* Arithmetic and bitwise operations on numbers require no runtime state. */
    if (((op >= 0 && op <= 5) || (op >= 12 && op <= 17)) &&
        source_enum_number(n->a, &a) && source_enum_number(n->b, &b)) {
      *out = zx_binary(NULL, op, zx_number(a), zx_number(b)).number;
      return 1;
    }
  }
  return 0;
}

/* TypeScript sources are always strict: eval and arguments cannot be written. */
static void check_strict_write(Check *c, Node *target) {
  if (target->kind == N_NAME && target->text &&
      (!strcmp(target->text, "eval") || !strcmp(target->text, "arguments")) &&
      !frontend_javascript_source(target->source)) {
    for (Scope *scope = c->scope; scope; scope = scope->parent) {
      if (scope->owner && (scope->owner->flags & F_CLASS)) {
        source_diagnostic(target->source, target->start,
                          "TS1210: Invalid use of '%s' in strict mode within a class.",
                          target->text);
        return;
      }
    }
    source_diagnostic(target->source, target->start,
                      "TS1100: Invalid use of '%s' in strict mode.", target->text);
  }
}

/* Test the declaration, not just the value's type. A mutable variable can
 * hold a function or the enum object without becoming a declaration of it. */
static int immutable_binding(Node *target, Symbol *symbol) {
  Node *decl = symbol ? symbol->declaration : NULL;
  if (!decl) {
    return 0;
  }
  /* The implicit arguments object shares the function's declaration node,
   * but assigning it does not overwrite the function binding. */
  if (decl->kind == N_FUNCTION && decl->scope == symbol->scope &&
      !strcmp(symbol->name, "arguments")) {
    return 0;
  }
  if (decl->kind == N_FUNCTION ||
      (symbol->builtin == FRONTEND_WINDOW_MEMBER && !strcmp(symbol->name, "eval"))) {
    source_diagnostic(target->source, target->start,
                      "TS2630: Cannot assign to '%s' because it is a function.",
                      target->text);
  } else if (decl->kind == N_BIND && (decl->flags & F_NAMESPACE)) {
    source_diagnostic(target->source, target->start,
                      "TS2631: Cannot assign to '%s' because it is a namespace.",
                      target->text);
  } else if (decl->kind == N_BIND && (decl->flags & F_CONST) && decl->b &&
             (decl->b->flags & F_CLASS)) {
    source_diagnostic(target->source, target->start,
                      "TS2629: Cannot assign to '%s' because it is a class.",
                      target->text);
  } else if (decl->flags & F_CONST) {
    Symbol *type = frontend_find(symbol->scope, symbol->name, 1);
    if (type && type->scope == symbol->scope && type->declaration &&
        type->declaration->kind == N_TYPE && (type->declaration->flags & F_ENUM)) {
      source_diagnostic(target->source, target->start,
                        "TS2628: Cannot assign to '%s' because it is an enum.",
                        target->text);
    } else {
      source_diagnostic(target->source, target->start,
                        "TS2588: cannot assign to a constant");
    }
  } else {
    return 0;
  }
  return 1;
}

/* A union can be tested when at least one branch can hold an object. A
 * constructor on the right, by contrast, must work for every branch. */
static int primitive_instance_operand(Type *t) {
  if (t->kind == TYPE_UNION) {
    return primitive_instance_operand(t->element) &&
           primitive_instance_operand(t->result);
  }
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER && t->element) {
    return primitive_instance_operand(t->element);
  }
  return t->kind == TYPE_LITERAL || t->kind == ZX_STRING || t->kind == ZX_BOOLEAN ||
         t->kind == ZX_NUMBER || t->kind == ZX_VOID || t->kind == ZX_NULL ||
         t->kind == TYPE_BIGINT || t->kind == TYPE_SYMBOL || t->kind == TYPE_NEVER;
}

/* Built-in constructors also serve as namespaces in the type environment.
 * Resolve the binding so a local variable with the same name is checked. */
static int intrinsic_instance_target(Node *n) {
  if (n->kind != N_NAME) {
    return 0;
  }
  Symbol *s = frontend_resolve(n->symbol);
  int op;
  return frontend_builtin(n) >= 0 || frontend_view_call(n, &op) ||
         (s && s->builtin == -2 &&
          (!strcmp(s->name, "Iterator") || !strcmp(s->name, "ShadowRealm")));
}

static int instance_target(Type *t, unsigned depth) {
  if (!t || depth > 64) {
    return 0;
  }
  if (t->kind == ZX_FUNCTION || t->kind == TYPE_ANY || t->kind == TYPE_NEVER) {
    return 1;
  }
  if (t->kind == TYPE_UNION) {
    return instance_target(t->element, depth + 1) &&
           instance_target(t->result, depth + 1);
  }
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER) {
    return instance_target(t->element, depth + 1);
  }
  if (frontend_has_instance_method(t)) {
    return 1;
  }
  return t->syntax && t->syntax->kind == N_INTERFACE && t->syntax->a &&
         instance_target(t->syntax->a->type, depth + 1);
}

static Type *primitive(Check *c, int kind) {
  return frontend_primitive(c->frontend, kind);
}

/* Structural comparisons in assignments, calls and type arguments share
 * the same missing-property diagnostics. The caller handles other errors. */
int check_missing_properties(Node *node, Type *value, Type *expected) {
  if (check_disjoint_weak_type(value, expected)) {
    source_diagnostic(
        node->source, node->start,
        "TS2559: The value has no properties in common with the target type.");
    return 1;
  }
  /* A structural object can be iterable without implementing the array
   * interface. The missing array members are reported together. */
  if (expected->kind == ZX_ARRAY && !expected->syntax && !expected->numeric_view &&
      value->kind == ZX_OBJECT && !value->library_name &&
      (!value->number_index ||
       (value->syntax && value->syntax->kind == N_TYPE_OBJECT && value->syntax->items &&
        (value->syntax->items->flags & F_MAPPED))) &&
      !(value->syntax && value->syntax->kind == N_TYPE_PARAMETER)) {
    source_diagnostic(node->source, node->start,
                      "TS2740: The value is missing required array members.");
    return 1;
  }
  int open_mapping = (value->mapped_presence || value->mapped_readonly) &&
                     value->element && value->element->kind == TYPE_UNKNOWN;
  int promises = expected->kind == TYPE_PROMISE && value->kind == TYPE_PROMISE;
  if ((promises || expected->kind == ZX_OBJECT ||
       (expected->kind == ZX_ARRAY && value->kind == ZX_ARRAY && !expected->syntax)) &&
      (!expected->library_name || node->kind == N_OBJECT) &&
      (promises || open_mapping || value->kind == ZX_OBJECT ||
       value->kind == ZX_ARRAY) &&
      (!(node->flags & F_GENERATOR) || node->kind == N_ARRAY) && !value->library_name &&
      !(expected->syntax && expected->syntax->kind == N_TYPE_INTERSECTION) &&
      (open_mapping || !(value->syntax && value->syntax->kind == N_TYPE_PARAMETER)) &&
      !(expected->syntax && expected->syntax->kind == N_TYPE_PARAMETER)) {
    size_t count = 0;
    const char *name = NULL;
    Frontend scratch = {0};
    for (Symbol *p = expected->properties; p; p = p->next) {
      if (p->optional || !p->name || !strcmp(p->name, "toString") ||
          !strcmp(p->name, "valueOf") ||
          (value->kind == ZX_ARRAY && !strcmp(p->name, "length"))) {
        continue;
      }
      Symbol *q = value->properties;
      while (q && strcmp(q->name, p->name)) {
        q = q->next;
      }
      if (!q && !(value->kind == ZX_ARRAY && expected->kind == ZX_OBJECT &&
                  frontend_primitive_member(&scratch, NULL, value, p->name))) {
        count++;
        name = p->name;
      }
    }
    source_free(&scratch.arena);
    if (count == 1) {
      source_diagnostic(
          node->source, node->start,
          "TS2741: Property '%s' is missing but required in the target type.", name);
      return 1;
    }
    if (count > 1) {
      source_diagnostic(node->source, node->start,
                        count <= 5
                            ? "TS2739: The value is missing %zu required properties."
                            : "TS2740: The value is missing %zu required properties.",
                        count);
      return 1;
    }
  }
  return 0;
}

/* Distinguish missing required fields from a conflicting field type. */
void require_type(Node *node, Type *value, Type *expected) {
  if (!expected || !value || check_assignable(value, expected, 0)) {
    return;
  }
  if (value->kind == ZX_ARRAY && expected->kind == ZX_ARRAY && value->readonly_array &&
      !expected->readonly_array && expected->syntax &&
      expected->syntax->kind == N_TYPE_TUPLE && expected->rest) {
    source_diagnostic(
        node->source, node->start,
        "TS4104: A readonly tuple cannot be assigned to a mutable tuple.");
    return;
  }
  if (expected->kind == ZX_ARRAY && expected->syntax &&
      expected->syntax->kind == N_TYPE_TUPLE && value->kind == ZX_ARRAY &&
      value->syntax && value->syntax->kind == N_INTERFACE) {
    size_t missing = 0;
    for (size_t i = 0; i < expected->required; i++) {
      char name[32];
      snprintf(name, sizeof name, "%zu", i);
      Symbol *p = value->properties;
      while (p && strcmp(p->name, name)) {
        p = p->next;
      }
      missing += !p;
    }
    if (missing == 1) {
      source_diagnostic(node->source, node->start,
                        "TS2741: A required tuple position is missing.");
      return;
    }
  }
  if (check_missing_properties(node, value, expected)) {
    return;
  }
  size_t end = node->kind == N_GET     ? node->name_start
               : node->kind == N_INDEX ? node->b->start
                                       : node->start;
  source_range_diagnostic(node->source, node->start, end,
                          "TS2322: value is not assignable to the declared type");
}

/* The property a literal's member defines. A computed key of one literal type
 * names it as well as a written key does. */
static const char *object_key(Node *member) {
  if (!member->b || member->b->kind == N_STRING) {
    return member->text;
  }
  Type *key = member->b->type;
  return key && key->kind == TYPE_LITERAL &&
                 (key->element->kind == ZX_NUMBER || key->element->kind == ZX_STRING)
             ? key->name
             : NULL;
}

static int excess_field(Type *context, Type *field) {
  /* A number or symbol signature only covers its own domain. The lookup
   * already matched numeric keys against any applicable number index. */
  return !field && context && !context->conditional && context->kind == ZX_OBJECT &&
         (context->properties || context->number_index || context->symbol_index) &&
         !context->element && !context->library_name;
}

/* An explicit parameter or result type makes the signature itself the
 * location of an assignment error, even for a concise arrow. */
static int inferred_arrow(Node *expr) {
  if (!expr || expr->kind != N_FUNCTION || expr->annotation || !expr->a ||
      expr->a->kind == N_BLOCK) {
    return 0;
  }
  for (Node *p = expr->items; p; p = p->next) {
    if (p->annotation) {
      return 0;
    }
  }
  return 1;
}

static Node arrow_result(Node *fn) {
  Node body = *fn->a;
  if ((fn->flags & F_ARROW) && fn->text_length && body.kind == N_BINARY &&
      !strcmp(body.text, ",")) {
    body.start = fn->text_length;
  }
  return body;
}

/* A type variable local to one overload cannot escape into the contextual
 * signature of a non-generic implementation. */
static Type *overload_context_type(Check *c, Type *signature, Type *value) {
  if (value && value->syntax && value->syntax->kind == N_TYPE_PARAMETER &&
      signature->syntax) {
    for (Node *p = signature->syntax->type_parameters; p; p = p->next) {
      if (p == value->syntax) {
        return p->annotation ? value->element : primitive(c, TYPE_ANY);
      }
    }
  }
  return value;
}

static Type *contextual_function(Check *c, Type *expected) {
  expected = check_without(c->frontend, check_without(c->frontend, expected, ZX_VOID),
                           ZX_NULL);
  if (expected && expected->kind == ZX_FUNCTION && expected->next && expected->syntax &&
      expected->syntax->kind == N_TYPE_FUNCTION && expected->syntax->type_parameters) {
    Type *combined = primitive(c, ZX_FUNCTION);
    *combined = *expected;
    combined->next = NULL;
    combined->parameters =
        source_alloc(&c->frontend->arena, (expected->arity + 1) * sizeof(Type *));
    combined->result = NULL;
    for (Type *sig = expected; sig; sig = sig->next) {
      if (sig->arity != expected->arity || sig->rest != expected->rest ||
          sig->required != expected->required) {
        return expected;
      }
      for (size_t i = 0; i < sig->arity; i++) {
        combined->parameters[i] =
            check_union(c->frontend, combined->parameters[i],
                        overload_context_type(c, sig, sig->parameters[i]));
      }
      combined->result = check_union(c->frontend, combined->result,
                                     overload_context_type(c, sig, sig->result));
    }
    return combined;
  }
  /* A union with a single callable alternative still supplies a signature. */
  if (expected && expected->kind == TYPE_UNION &&
      ((expected->element->kind == ZX_FUNCTION) !=
       (expected->result->kind == ZX_FUNCTION))) {
    expected =
        expected->element->kind == ZX_FUNCTION ? expected->element : expected->result;
  }
  if (expected && expected->kind == TYPE_UNION &&
      expected->element->kind == ZX_FUNCTION && expected->result->kind == ZX_FUNCTION) {
    Type *a = expected->element, *b = expected->result;
    /* Overloads can contribute different return types, but every input
     * position must have an unambiguous type in the entire union. */
    Type *result = a->result;
    for (int side = 0; side < 2; side++) {
      for (Type *sig = side ? b : a->next; sig; sig = sig->next) {
        if (sig->arity != a->arity || sig->rest != a->rest ||
            sig->required != a->required) {
          return expected;
        }
        for (size_t i = 0; i < a->arity; i++) {
          if (!check_assignable(a->parameters[i], sig->parameters[i], 0) ||
              !check_assignable(sig->parameters[i], a->parameters[i], 0)) {
            return expected;
          }
        }
        result = check_union(c->frontend, result, sig->result);
      }
    }
    Type *combined = primitive(c, ZX_FUNCTION);
    *combined = *a;
    combined->next = NULL;
    combined->result = result;
    expected = combined;
  }
  return expected;
}

static Type *literal_context(Check *c, Node *object, Type *expected) {
  Type *context = check_without(c->frontend,
                                check_without(c->frontend, expected, ZX_VOID), ZX_NULL);
  return check_object_context(c, object, context);
}

/* A contextual literal is checked one field at a time. If a surviving
 * initializer already fails its field type, that field is the assignment
 * error. The enclosing check still covers missing fields and spreads. */
static int const_assertion(Node *n);

static void require_initializer(Check *c, Node *at, Node *expr, Type *value,
                                Type *target) {
  if (expr && const_assertion(expr) && expr->a->kind == N_OBJECT) {
    expr = expr->a;
  }
  /* A concise arrow reports an incompatible result on its expression. Use
   * the binding for an incompatible parameter or for a block-bodied arrow. */
  if (at->kind != N_CAST && inferred_arrow(expr) && value &&
      value->kind == ZX_FUNCTION && target &&
      (target->kind == ZX_FUNCTION || target->kind == TYPE_UNION) &&
      !check_assignable(value, target, 0)) {
    Type signature = *value;
    signature.result = frontend_primitive(c->frontend, TYPE_NEVER);
    Type *context = contextual_function(c, target);
    if (context && context->kind == ZX_FUNCTION && context->result &&
        !check_assignable(value->result, context->result, 0) &&
        check_assignable(&signature, target, 0)) {
      Node body = arrow_result(expr);
      require_type(&body, value, target);
      return;
    }
  }
  /* Accessor literals lower to a descriptor call and an asserted shape.
   * Its properties still identify the individual source keys. */
  if (expr && expr->kind == N_CAST && expr->a->kind == N_CALL &&
      (expr->a->flags & F_LITERAL_DESCRIPTOR) && target && target->kind == ZX_OBJECT &&
      (target->number_index || target->element) && value && value->kind == ZX_OBJECT) {
    int conflict = 0;
    for (Symbol *p = value->properties; p; p = p->next) {
      Type *field = check_context_property(c->frontend, target, p->name);
      if (field && p->declaration && !check_assignable(p->type, field, 0)) {
        require_type(p->declaration, p->type, field);
        conflict = 1;
      }
    }
    if (conflict) {
      return;
    }
  }
  if (expr && expr->kind == N_OBJECT && target &&
      (target->kind == ZX_OBJECT || target->kind == TYPE_UNION) && value &&
      value->kind == ZX_OBJECT) {
    /* Match the branch used to diagnose a tagged literal. A key from another
     * branch can otherwise hide the excess property error behind TS2322. */
    Type *context = literal_context(c, expr, target);
    for (Node *p = expr->items; p; p = p->next) {
      const char *name = p->flags & F_SPREAD ? NULL : object_key(p);
      if (!name || !p->a || !p->a->type) {
        continue;
      }
      Type *field = check_context_property(c->frontend, context, name);
      if (excess_field(context, field) ||
          (field && !check_assignable(p->a->type, field, 0) &&
           !check_object_overwritten(c->frontend, p))) {
        return;
      }
    }
  }
  if (at->kind == N_CAST && at->name_start && !strcmp(at->text, "satisfies")) {
    Node keyword = *at;
    keyword.start = at->name_start;
    if (value->kind == ZX_ARRAY && target->kind == ZX_ARRAY &&
        frontend_readonly_array(value) && !frontend_readonly_array(target)) {
      source_diagnostic(
          at->source, keyword.start,
          "TS4104: A readonly array cannot be assigned to a mutable array.");
      return;
    }
    if (!check_assignable(value, target, 0) &&
        !check_missing_properties(&keyword, value, target)) {
      source_diagnostic(at->source, keyword.start,
                        "TS1360: Type does not satisfy the expected type.");
    }
    return;
  }
  require_type(at, value, target);
}

/* A union of arrays accepts only values valid for every receiver. */
static int accepts_array_item(Type *value, Type *array) {
  if (array->kind == TYPE_UNION) {
    return accepts_array_item(value, array->element) &&
           accepts_array_item(value, array->result);
  }
  return check_assignable(value, array->element, 0);
}

/* What typeof gives. */
static Type *typeof_names(Frontend *f) {
  static const char *const names[] = {"string", "number",    "bigint", "boolean",
                                      "symbol", "undefined", "object", "function"};
  Type *all = NULL;
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    all = frontend_union(f, all,
                         frontend_literal(f, &(Node){.text = names[i]}, ZX_STRING));
  }
  return all;
}

/* A cast may leave the set of literals that its operand is declared with. */
static Type *literal_base(Frontend *f, Type *t) {
  return t->kind == TYPE_UNION
             ? check_union(f, literal_base(f, t->element), literal_base(f, t->result))
         : t->kind == TYPE_LITERAL ? t->element
                                   : t;
}

/* Arithmetic results and numeric comparison targets have no declaration or
 * mutable signature. Keep them separate from frontend_primitive, whose callers
 * can attach syntax, properties or a name. Only cache written literals here,
 * so a declared literal or a const context keeps its own widening rules. */
enum { NUMBER_SLOT_BITS = 10 };

struct CheckedNumbers {
  Type *number;

  struct {
    uint64_t bits;
    Type *type;
  } literals[1u << NUMBER_SLOT_BITS];
};

static struct CheckedNumbers *checked_numbers(Check *c) {
  Frontend *f = c->frontend;
  if (!f->checked_numbers) {
    f->checked_numbers = source_alloc(&f->arena, sizeof *f->checked_numbers);
    f->checked_numbers->number = primitive(c, ZX_NUMBER);
  }
  return f->checked_numbers;
}

static Type *literal(Check *c, Node *n, int kind) {
  if (!c->const_context && kind == ZX_NUMBER) {
    uint64_t bits;
    memcpy(&bits, &n->number, sizeof bits);
    /* Compare all bits, including the sign of zero. A collision simply
     * replaces the cache entry, never a type referenced by the tree. */
    size_t slot = ((bits ^ (bits >> 32)) * UINT64_C(11400714819323198485)) >>
                  (64 - NUMBER_SLOT_BITS);
    struct CheckedNumbers *cache = checked_numbers(c);
    if (!cache->literals[slot].type || cache->literals[slot].bits != bits) {
      cache->literals[slot].bits = bits;
      cache->literals[slot].type = frontend_written_literal(c->frontend, n, kind);
    }
    return cache->literals[slot].type;
  }
  return c->const_context ? frontend_literal(c->frontend, n, kind)
                          : frontend_written_literal(c->frontend, n, kind);
}

/* After a write, a union target holds one of the alternatives that accept
 * the written object or array, with that alternative's declared members. */
static Type *assigned_alternatives(Frontend *f, Type *target, Type *value) {
  if (target->kind != TYPE_UNION) {
    return check_assignable(value, target, 0) ? target : NULL;
  }
  Type *left = assigned_alternatives(f, target->element, value);
  Type *right = assigned_alternatives(f, target->result, value);
  return left && right ? frontend_union(f, left, right) : left ? left : right;
}

/* An assigned union keeps its primitive alternatives. Each object or array
 * alternative takes the declared alternatives that accept it, so a binding
 * keeps one identity for a type that reaches it through several modules. */
static Type *assigned_union(Frontend *f, Type *target, Type *value) {
  if (value->kind == TYPE_UNION) {
    Type *left = assigned_union(f, target, value->element);
    Type *right = assigned_union(f, target, value->result);
    return left && right ? check_union(f, left, right) : left ? left : right;
  }
  if (value->kind != ZX_OBJECT && value->kind != ZX_ARRAY) {
    return value;
  }
  Type *accepting = assigned_alternatives(f, target, value);
  return accepting ? accepting : value;
}

/* Whether TARGET has no type of its own and takes that of each value written to it: a
 * variable declared without a type and value, or an element of []. */
static int evolves(Node *target) {
  if (target->kind == N_INDEX) {
    return check_evolving_literal(target->a) != NULL;
  }
  Node *decl =
      target->kind == N_NAME && target->symbol ? target->symbol->declaration : NULL;
  return decl && decl->kind == N_BIND && !decl->annotation && check_no_value(decl->b) &&
         ((decl->flags & F_VAR) || target->symbol->type->kind == TYPE_UNKNOWN);
}

/* What a read gives after a write of VALUE to TARGET. A declared any or unknown keeps
 * its type, which also ends an earlier typeof narrowing. */
static Type *assigned_top(Node *target, Type *declared, Type *value) {
  /* A broad primitive accepts a literal without retaining its exact value on
   * the next read. Boolean and literal unions still discriminate branches.
   * The assignment expression itself keeps the value on the right. */
  if (declared && value->kind == TYPE_LITERAL && value->element &&
      (value->element->kind == ZX_STRING || value->element->kind == ZX_NUMBER ||
       value->element->kind == TYPE_BIGINT) &&
      (declared->kind == value->element->kind ||
       (declared->kind == TYPE_UNION &&
        check_assignable(value->element, declared, 0)))) {
    return value->element;
  }
  int top = declared && (declared->kind == TYPE_ANY || declared->kind == TYPE_UNKNOWN);
  return top && !evolves(target) ? declared : value;
}

/* An assignment evaluates to the written value. An empty array literal has
 * no elements, even when its destination accepts a wider mutable array. */
static Type *assignment_value(Check *c, Node *rhs, Type *value) {
  if (rhs->kind == N_ARRAY && !rhs->items && !rhs->b && value->kind == ZX_ARRAY &&
      !value->syntax) {
    Type *empty = primitive(c, ZX_ARRAY);
    empty->element = primitive(c, TYPE_NEVER);
    return empty;
  }
  return value;
}

static Type *strip_nullish(Frontend *f, Type *t) {
  return check_without(f, check_without(f, t, ZX_NULL), ZX_VOID);
}

/* Unlike void, the undefined type participates in strict null checks. */
static unsigned nullish_parts(Type *t) {
  if (t->kind == TYPE_UNION) {
    return nullish_parts(t->element) | nullish_parts(t->result);
  }
  if (t->kind == ZX_NULL) {
    return 1;
  }
  return t->kind == ZX_VOID && t->name && !strcmp(t->name, "undefined") ? 2 : 0;
}

/* A property path can be named in a diagnostic only when its root is a
 * reference. Calls and other computed receivers describe the object instead. */
static int named_operand(Node *value) {
  while (value->kind == N_GET ||
         (value->kind == N_INDEX && value->b->kind == N_STRING)) {
    value = value->a;
  }
  return value->kind == N_NAME;
}

/* Recover with the present alternatives. A wholly nullish operand has
 * already been diagnosed and should not also get an arithmetic error. */
static Type *present_operand(Check *c, Node *value, size_t at, Type *type) {
  if (type->kind == TYPE_UNKNOWN && !type->syntax) {
    if (named_operand(value)) {
      source_diagnostic(value->source, at, "TS18046: The value is of type 'unknown'.");
    } else {
      source_diagnostic(value->source, at, "TS2571: Object is of type 'unknown'.");
    }
    return NULL;
  }
  unsigned parts = nullish_parts(type);
  if (!parts) {
    return type;
  }
  const char *what = parts == 1   ? "null"
                     : parts == 2 ? "undefined"
                                  : "null or undefined";
  if (value->kind == N_NULL || value->kind == N_UNDEFINED) {
    source_diagnostic(value->source, at, "TS18050: The value '%s' cannot be used here.",
                      what);
  } else if (!(at < value->start && value->source->text[at] == '(') &&
             named_operand(value)) {
    size_t end = value->kind == N_GET && value->name_start
                     ? value->name_start + strlen(value->text)
                     : at;
    source_range_diagnostic(value->source, at, end, "TS%u: The value is possibly %s.",
                            18046 + parts, what);
  } else {
    source_diagnostic(value->source, at, "TS%u: Object is possibly %s.", 2530 + parts,
                      what);
  }
  return strip_nullish(c->frontend, type);
}

static int contains_symbol(Type *type) {
  return type && (type->kind == TYPE_SYMBOL ||
                  (type->kind == TYPE_UNION &&
                   (contains_symbol(type->element) || contains_symbol(type->result))));
}

/* Addition with a string or any implicitly converts its operands. Two
 * incompatible concrete operands instead receive the binary operator error. */
static int check_symbol_conversion(Node *n, Type *a, Type *b) {
  int left = contains_symbol(a), right = contains_symbol(b);
  if (!left && !right) {
    return 0;
  }
  if (n->flags & F_TEMPLATE) {
    source_diagnostic(
        n->source, n->name_start ? n->name_start : n->b->start,
        "TS2731: Implicit conversion of a 'symbol' to a 'string' will fail at runtime. "
        "Consider wrapping this expression in 'String(...)'.");
  } else {
    source_diagnostic(
        n->source, left ? n->start : (n->name_start ? n->name_start : n->b->start),
        "TS2469: The '%s' operator cannot be applied to type 'symbol'.", n->text);
  }
  return 1;
}

static int contains_bigint(Type *t) {
  return t->kind == TYPE_BIGINT ||
         (t->kind == TYPE_LITERAL && t->element->kind == TYPE_BIGINT) ||
         (t->kind == TYPE_UNION &&
          (contains_bigint(t->element) || contains_bigint(t->result)));
}

static int numeric_operand(Check *c, Type *type) {
  if (type->kind == TYPE_UNION) {
    return numeric_operand(c, type->element) && numeric_operand(c, type->result);
  }
  return contains_bigint(type) || check_assignable(type, checked_numbers(c)->number, 0);
}

/* Symbol and Symbol.for calls acquire the unique identity of their
 * declaration. A reference to another symbol retains its own identity. */
static int symbol_initializer(Node *expr, Node *annotation, Type *declared) {
  if (!expr || expr->kind != N_CALL || !annotation || !declared ||
      declared->kind != TYPE_SYMBOL || declared->syntax != annotation) {
    return 0;
  }
  int id = frontend_builtin(expr->a);
  return id == ZX_BUILTIN_SYMBOL || id == ZX_BUILTIN_SYMBOL_FOR;
}

/* The input to next is distinct from the yielded item. An iterable
 * describes that input on the iterator returned by its protocol method. */
static Type *iterator_input(Frontend *f, Type *source) {
  if (!source || !source->name) {
    return NULL;
  }
  const char *name = source->name;
  int async = !strncmp(name, "Async", 5);
  if (async) {
    name += 5;
  }
  if (!strcmp(name, "Iterable")) {
    Type *method = check_property(
        f, source, async ? "[Symbol.asyncIterator]" : "[Symbol.iterator]");
    if (!method || !method->result) {
      return NULL;
    }
    source = method->result;
  } else if (strcmp(name, "Generator") && strcmp(name, "Iterator")) {
    return NULL;
  }
  Type *next = check_property(f, source, "next");
  return next && next->kind == ZX_FUNCTION && next->arity ? next->parameters[0] : NULL;
}

static void check_iteration_input(Check *c, Type *source, Node *at, Type *input,
                                  int code) {
  if (source->kind == TYPE_UNION) {
    check_iteration_input(c, source->element, at, input, code);
    check_iteration_input(c, source->result, at, input, code);
    return;
  }
  Type *sent = iterator_input(c->frontend, source);
  if (sent &&
      !check_assignable(input ? input : frontend_undefined(c->frontend), sent, 0)) {
    if (input) {
      source_diagnostic(at->source, at->start,
                        "TS2766: The delegated iterator cannot accept the value sent "
                        "to the containing generator.");
    } else {
      source_diagnostic(at->source, at->start,
                        "TS%d: Cannot iterate because the iterator expects a value "
                        "other than undefined.",
                        code);
    }
  }
}

/* Spreads, patterns and for-of supply no value to next(). Delegating
 * yield* instead forwards the enclosing generator's input. */
static Type *implicit_iteration(Check *c, Type *source, Node *at, int code) {
  if (source->kind == TYPE_UNION) {
    Type *a = implicit_iteration(c, source->element, at, code);
    Type *b = implicit_iteration(c, source->result, at, code);
    return a && b ? check_union(c->frontend, a, b) : NULL;
  }
  if (source->syntax && source->syntax->kind == N_TYPE_PARAMETER && source->element &&
      source->element->kind == ZX_ARRAY) {
    source = source->element;
  }
  Type *item = frontend_iteration_element_at(c->frontend, source, at);
  if (item) {
    check_iteration_input(c, source, at, NULL, code);
  }
  return item;
}

/* The parser lowers each interpolation to (prefix + value) + suffix.
 * Rebuild the type spans from checked operands without evaluating them again. */
static Type *template_expression_type(Check *c, Node *expr) {
  Node *literal = source_node(expr->source, N_TYPE_TEMPLATE, expr->start);
  Type *placeholder = NULL;
  for (;;) {
    Node *text = expr->kind == N_STRING ? expr : expr->b;
    Node *span = source_node(text->source, N_STRING, text->start);
    span->text = text->text;
    span->text_length = text->text_length;
    span->type = placeholder;
    span->next = literal->items;
    literal->items = span;
    if (expr->kind == N_STRING) {
      break;
    }
    placeholder = expr->a->b->type;
    expr = expr->a->a;
  }
  Type *result = primitive(c, ZX_STRING);
  result->syntax = literal;
  return result;
}

static int property_key_operand(Type *t) {
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER && t->element) {
    return property_key_operand(t->element);
  }
  if (t->kind == TYPE_UNION) {
    return property_key_operand(t->element) && property_key_operand(t->result);
  }
  int kind = frontend_kind(t);
  return t->kind == TYPE_ANY || t->kind == TYPE_NEVER || t->kind == TYPE_SYMBOL ||
         kind == ZX_NUMBER || kind == ZX_STRING;
}

static int object_operand(Type *t) {
  if (t->syntax && t->syntax->kind == N_TYPE_PARAMETER && t->element) {
    return object_operand(t->element);
  }
  if (t->kind == TYPE_UNION) {
    return object_operand(t->element) && object_operand(t->result);
  }
  return t->kind == TYPE_ANY || t->kind == TYPE_NEVER || t->kind == ZX_OBJECT ||
         t->kind == ZX_FUNCTION || t->kind == ZX_ARRAY || t->kind == TYPE_ELEMENT ||
         t->kind == TYPE_NON_PRIMITIVE || t->kind == TYPE_PROMISE;
}

/* Comparing generic signatures erases type parameters to their constraints.
 * An unconstrained parameter can be instantiated for either signature. */
static Type *signature_bound(Type *t) {
  while (t && t->syntax && t->syntax->kind == N_TYPE_PARAMETER) {
    if (!t->syntax->annotation) {
      return NULL;
    }
    t = t->element;
  }
  return t;
}

typedef struct Comparison Comparison;

struct Comparison {
  Type *a, *b;
  const Comparison *parent;
};

static int operands_overlap(Type *, Type *, int, const Comparison *);

/* Whether A and B apply declarations that three comparisons around them apply, too. A
 * method that gives Box<T[]> has another type at each step, and no step says more. */
static int nested_applications(Type *a, Type *b, const Comparison *parent) {
  Node *left = frontend_applied_declaration(a),
       *right = frontend_applied_declaration(b);
  int count = 0;
  for (; left && right && parent && count < 3; parent = parent->parent) {
    count += frontend_applied_declaration(parent->a) == left &&
             frontend_applied_declaration(parent->b) == right;
  }
  return count == 3;
}

/* Once the source and target shapes are chosen, every nested required
 * property must be present in that direction. Literal values can still
 * overlap in either direction, e.g. {x: 1, y: number} and {x: number, y: 2}. */
static int comparable_members(Type *from, Type *to, const Comparison *parent) {
  if (from == to) {
    return 1;
  }
  for (const Comparison *p = parent; p; p = p->parent) {
    if (p->a == from && p->b == to) {
      return 1;
    }
  }
  if (nested_applications(from, to, parent)) {
    return 1;
  }
  Comparison pair = {from, to, parent};
  int common = 0;
  for (Symbol *q = to->properties; q; q = q->next) {
    Symbol *p = from->properties;
    while (p && strcmp(p->name, q->name)) {
      p = p->next;
    }
    if (!p) {
      if (!q->optional) {
        return 0;
      }
      continue;
    }
    common = 1;
    if (p->declaration != q->declaration &&
        ((p->declaration && (p->declaration->flags & F_PRIVATE)) ||
         (q->declaration && (q->declaration->flags & F_PRIVATE)))) {
      return 0;
    }
    /* Optional properties can also read as undefined. The declared
     * member types alone do not include that part of the read type. */
    if ((p->optional && (q->optional || (nullish_parts(q->type) & 2))) ||
        (q->optional && (nullish_parts(p->type) & 2))) {
      continue;
    }
    Type *a = p->type, *b = q->type;
    if (a->kind == ZX_OBJECT && b->kind == ZX_OBJECT && b->properties && !a->element &&
        !b->element && !a->number_index && !b->number_index && !a->symbol_index &&
        !b->symbol_index) {
      if (!comparable_members(a, b, &pair)) {
        return 0;
      }
    } else if (!operands_overlap(a, b, 1, &pair)) {
      return 0;
    }
  }
  return common;
}

static int operands_overlap(Type *a, Type *b, int equality, const Comparison *parent) {
  if (a == b || a->kind == TYPE_ANY || b->kind == TYPE_ANY) {
    return 1;
  }
  for (const Comparison *p = parent; p; p = p->parent) {
    if (p->a == a && p->b == b) {
      return 1;
    }
  }
  Comparison pair = {a, b, parent};
  if (a->kind == TYPE_UNION) {
    return operands_overlap(a->element, b, equality, &pair) ||
           operands_overlap(a->result, b, equality, &pair);
  }
  if (b->kind == TYPE_UNION) {
    return operands_overlap(a, b->element, equality, &pair) ||
           operands_overlap(a, b->result, equality, &pair);
  }
  /* A tuple's element union loses both its length and positional types.
   * Fixed tuples must have a common length and overlap at each position. */
  if (a->kind == ZX_ARRAY && b->kind == ZX_ARRAY && !a->rest && !b->rest && a->syntax &&
      a->syntax->kind == N_TYPE_TUPLE && b->syntax && b->syntax->kind == N_TYPE_TUPLE) {
    Node *x = a->syntax->items, *y = b->syntax->items;
    while (x && y) {
      if (x->kind == N_TYPE_TUPLE_ITEM && y->kind == N_TYPE_TUPLE_ITEM &&
          (x->flags & y->flags & F_OPTIONAL)) {
        return 1;
      }
      if (x->type && y->type && !operands_overlap(x->type, y->type, 1, &pair)) {
        return 0;
      }
      x = x->next;
      y = y->next;
    }
    Node *extra = x ? x : y;
    return !extra || (extra->kind == N_TYPE_TUPLE_ITEM && (extra->flags & F_OPTIONAL));
  }
  if (a->kind == ZX_ARRAY && b->kind == ZX_ARRAY) {
    /* An array narrowed by kind alone has no element constraint yet. */
    return !a->element || !b->element ||
           operands_overlap(a->element, b->element, equality, &pair);
  }
  /* A branded primitive can equal a literal of its underlying kind even
   * though the literal alone does not satisfy the brand on assignment. */
  if ((a->kind == TYPE_LITERAL && a->element->kind == b->kind && b->properties) ||
      (b->kind == TYPE_LITERAL && b->element->kind == a->kind && a->properties)) {
    return 1;
  }
  int param_a = a->syntax && a->syntax->kind == N_TYPE_PARAMETER;
  int param_b = b->syntax && b->syntax->kind == N_TYPE_PARAMETER;
  if (param_a != param_b) {
    Type *param = param_a ? a : b, *other = param_a ? b : a;
    if (!param->syntax->annotation) {
      return equality || frontend_kind(other) != ZX_NUMBER;
    }
    if (equality && param->element &&
        (other->kind == TYPE_LITERAL || other->kind == ZX_STRING ||
         other->kind == ZX_NUMBER || other->kind == ZX_BOOLEAN)) {
      return operands_overlap(param->element, other, equality, &pair);
    }
  }
  if (!equality) {
    if (a->kind == TYPE_LITERAL) {
      a = a->element;
    }
    if (b->kind == TYPE_LITERAL) {
      b = b->element;
    }
    if ((a->kind == TYPE_BIGINT && b->kind == ZX_NUMBER) ||
        (b->kind == TYPE_BIGINT && a->kind == ZX_NUMBER)) {
      return 1;
    }
  }
  if (check_assignable(a, b, 0) || check_assignable(b, a, 0)) {
    return 1;
  }
  if (a->kind == ZX_FUNCTION && b->kind == ZX_FUNCTION &&
      a->constructor == b->constructor && a->result && b->result) {
    int generic = (a->syntax && a->syntax->type_parameters) ||
                  (b->syntax && b->syntax->type_parameters);
    /* Methods are bivariant. Constructors retain the parameter direction
     * checked by assignability, except where omitted arguments overlap. */
    for (size_t i = 0; i < a->arity && i < b->arity; i++) {
      if (!a->rest && !b->rest && i >= a->required && i >= b->required) {
        continue;
      }
      Type *left = signature_bound(a->parameters[i]);
      Type *right = signature_bound(b->parameters[i]);
      if ((!generic && a->constructor) ||
          (left && right && !operands_overlap(left, right, 1, &pair))) {
        return 0;
      }
    }
    Type *left = signature_bound(a->result), *right = signature_bound(b->result);
    return !left || !right || operands_overlap(left, right, 1, &pair);
  }
  if (a->kind != ZX_OBJECT || b->kind != ZX_OBJECT || !a->properties ||
      !b->properties || a->number_index || b->number_index || a->element ||
      b->element || a->symbol_index || b->symbol_index) {
    return 0;
  }
  return comparable_members(a, b, parent) || comparable_members(b, a, parent);
}

int check_equality_overlap(Type *a, Type *b) {
  return operands_overlap(a, b, 1, NULL);
}

/* A loop with an existing target lowers the head to a temporary and
 * assigns the original target at the beginning of each iteration. */
static Node *for_in_target(Node *loop) {
  Node *first = loop->d->kind == N_BLOCK ? loop->d->items : NULL;
  if (first && first->kind == N_EXPR && first->a->kind == N_BINARY &&
      (first->a->flags & F_FOR_IN_WRITE)) {
    return first->a->a;
  }
  return loop->a->items->a;
}

/* A for-in key stays a string, but inside a loop over a numeric index
 * signature TypeScript also admits it as a numeric index. */
static int numeric_loop_key(Node *key) {
  if (key->kind != N_NAME || !key->symbol) {
    return 0;
  }
  for (Scope *scope = key->scope; scope; scope = scope->parent) {
    Node *loop = scope->owner;
    if (!loop || loop->kind != N_FOR_IN || !loop->a->items) {
      continue;
    }
    Node *target = for_in_target(loop);
    if (target->kind == N_NAME && target->symbol == key->symbol) {
      Type *source = loop->b->type;
      if (loop->b->kind == N_NAME && (loop->b->flags & F_UNASSIGNED_READ) &&
          loop->b->symbol) {
        source = loop->b->symbol->type;
      }
      return frontend_kind(source) == ZX_ARRAY ||
             (source && source->number_index && !source->element);
    }
  }
  return 0;
}

static Type *declared_read(Check *c, Node *n, Type *read) {
  /* A use before assignment still has a declared type for operator and call checks. */
  if (read->kind == TYPE_ANY && n->kind == N_NAME && n->symbol &&
      check_tracks_assignment(n->symbol->declaration) && !check_known(c, n)) {
    return frontend_symbol_type(c->frontend, n->symbol);
  }
  return read;
}

static void incompatible_operands(Node *n) {
  source_range_diagnostic(
      n->source, n->start, n->name_start,
      "TS2365: Operator '%s' cannot be applied to these operand types.", n->text);
}

/* A compound assignment first applies the underlying operator to the
 * narrowed read type, then checks its result against the writable type. */
static Type *arithmetic(Check *c, Node *n, Type *a, Type *b) {
  int add = !strcmp(n->text, "+") || !strcmp(n->text, "+=");
  int string = frontend_kind(a) == ZX_STRING || frontend_kind(b) == ZX_STRING;
  if (add && (string || a->kind == TYPE_ANY || b->kind == TYPE_ANY)) {
    if (check_symbol_conversion(n, a, b)) {
      return primitive(c, TYPE_ANY);
    }
    return primitive(c, string ? ZX_STRING : TYPE_ANY);
  }
  size_t right = n->name_start ? n->name_start : n->b->start;
  a = present_operand(c, n->a, n->start, a);
  b = present_operand(c, n->b, right, b);
  if (add && (!a || !b)) {
    check_symbol_conversion(n, a, b);
    return primitive(c, TYPE_ANY);
  }
  int left_ok = !a || numeric_operand(c, a), right_ok = !b || numeric_operand(c, b);
  if (!left_ok || !right_ok) {
    if (add) {
      if (a && b) {
        incompatible_operands(n);
      }
    } else {
      if (!left_ok) {
        source_diagnostic(
            n->source, n->start,
            "TS2362: the left operand of an arithmetic operation must be numeric");
      }
      if (!right_ok) {
        source_diagnostic(
            n->source, right,
            "TS2363: the right operand of an arithmetic operation must be numeric");
      }
    }
    return primitive(c, add ? TYPE_ANY : ZX_NUMBER);
  }
  if (!a || !b) {
    return primitive(c, TYPE_ANY);
  }
  if (contains_bigint(a) || contains_bigint(b)) {
    if (literal_base(c->frontend, a)->kind == TYPE_BIGINT &&
        literal_base(c->frontend, b)->kind == TYPE_BIGINT &&
        strncmp(n->text, ">>>", 3)) {
      return frontend_bigint(c->frontend);
    }
    if (a->kind != TYPE_ANY && b->kind != TYPE_ANY) {
      incompatible_operands(n);
    }
    return primitive(c, TYPE_ANY);
  }
  return checked_numbers(c)->number;
}

static int can_be_nullish(const Type *type) {
  if (!type || type->kind == TYPE_ANY || type->kind == TYPE_UNKNOWN ||
      type->kind == ZX_VOID || type->kind == ZX_NULL) {
    return 1;
  }
  return type->kind == TYPE_UNION &&
         (can_be_nullish(type->element) || can_be_nullish(type->result));
}

/* A redundant optional access on a required value cannot short-circuit.
 * Earlier links in the same chain can still contribute undefined. */
int check_optional_descent(Node *n) {
  for (; n; n = n->a) {
    if ((n->flags & F_OPTIONAL) && n->a && can_be_nullish(n->a->type)) {
      return 1;
    }
    if (!(n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL ||
          n->kind == N_NON_NULL || n->kind == N_CAST)) {
      return 0;
    }
  }
  return 0;
}

/* The arguments and keys after a link of an optional chain run only when its
 * receiver is present. check_expression drops the fact after the chain. */
static void narrow_optional_chain(Check *c, Node *link) {
  Node *value = link->a;
  if (!c->chain || !(link->flags & F_OPTIONAL) || !value->type ||
      (value->kind != N_NAME && value->kind != N_GET) || !can_be_nullish(value->type)) {
    return;
  }
  Type *present = strip_nullish(c->frontend, value->type);
  if (!present) {
    return;
  }
  if (!c->chain->entered || c->flow != c->chain->flow) {
    c->chain->entered = 1;
    c->chain->before = c->flow;
  }
  check_remember(c, value, present);
  c->chain->flow = c->flow;
}

/* The operands may be skipped, so a write inside them joins both paths. */
static void leave_optional_chain(Check *c, OptionalChain *chain) {
  if (!chain->entered) {
    return;
  }
  if (c->flow == chain->flow) {
    c->flow = chain->before;
    return;
  }
  Check skipped = *c, taken = *c;
  skipped.flow = c->flow = chain->before;
  check_join_flow(c, &skipped, &taken);
}

static Node *enclosing_class(Scope *scope) {
  Node *owner = scope->owner;
  if (owner && owner->kind == N_FUNCTION && (owner->flags & F_CLASS)) {
    return owner->annotation;
  }
  return owner && owner->kind == N_BLOCK ? owner->declaring_class : NULL;
}

static int constructor_accessible(Check *c, Node *shape) {
  if (!shape || !(shape->flags & F_CLASS) ||
      !(shape->flags & (F_PRIVATE | F_PROTECTED))) {
    return 1;
  }
  for (Scope *scope = c->scope; scope; scope = scope->parent) {
    Node *owner = enclosing_class(scope);
    if (check_same_class(owner, shape) ||
        ((shape->flags & F_PROTECTED) && check_derives_from(owner, shape))) {
      return 1;
    }
  }
  return 0;
}

static void check_constructor_access(Check *c, Node *n, Node *shape) {
  if (constructor_accessible(c, shape)) {
    return;
  }
  source_diagnostic(n->source, n->start,
                    shape->flags & F_PRIVATE
                        ? "TS2673: Constructor is private and only accessible within "
                          "its class declaration."
                        : "TS2674: Constructor is protected and only accessible within "
                          "its class declaration and subclasses.");
}

/* Restricted members of a union must come from one declaration. Two
 * unrelated classes can each declare the same spelling without giving the
 * union a common accessible property. */
static int common_member_origin(Type *type, const char *name, Node **origin,
                                int *shared) {
  if (type->kind == TYPE_UNION) {
    return common_member_origin(type->element, name, origin, shared) &&
           common_member_origin(type->result, name, origin, shared);
  }
  Node *owner = NULL;
  for (Symbol *p = type->properties; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      Node *d = p->declaration;
      if (d && (d->flags & (F_PRIVATE | F_PROTECTED))) {
        owner = d->declaring_class;
      }
      break;
    }
  }
  if (*shared && *origin != owner && !check_same_class(*origin, owner)) {
    return 0;
  }
  *shared = 1;
  *origin = owner;
  return 1;
}

static void check_access(Check *c, Node *n, Type *object, const char *name) {
  /* A string-literal bracket access is allowed for soft-private TS fields.
   * ECMAScript #private accesses are checked separately by the class parser. */
  if (!object || n->kind == N_INDEX || !name) {
    return;
  }
  for (unsigned depth = 0; depth < 64 && object->syntax &&
                           object->syntax->kind == N_TYPE_PARAMETER && object->element;
       depth++) {
    object = object->element;
  }
  Symbol *member = object->properties;
  while (member && strcmp(member->name, name)) {
    member = member->next;
  }
  Node *decl = member ? member->declaration : NULL;
  Node *origin = decl ? decl->declaring_class : NULL;
  if (!origin) {
    return;
  }
  /* An explicitly typed this can access protected instance members of
   * its base. Private members still require the declaring class scope. */
  if ((decl->flags & F_PROTECTED) && n->a && n->a->kind == N_NAME &&
      !strcmp(n->a->text, "this") && !object->constructor) {
    return;
  }
  /* A mixin's anonymous base has no single class declaration. The derived
   * class still owns its inherited protected members on both sides. */
  Node *instance =
      object->constructor && object->result ? object->result->syntax : object->syntax;
  int wrong_receiver = 0;
  for (Scope *scope = c->scope; scope; scope = scope->parent) {
    Node *owner = enclosing_class(scope);
    if (check_same_class(owner, origin)) {
      return;
    }
    if ((decl->flags & F_PROTECTED) &&
        (check_derives_from(owner, origin) || check_derives_from(owner, instance))) {
      /* Subclasses can access inherited protected instance members through
       * their own instances or descendants, but not through a sibling. */
      if (object->constructor || check_derives_from(object->syntax, owner) ||
          (n->kind == N_GET && n->c) || /* lowered super lookup with a lexical home */
          (n->a && n->a->kind == N_NAME && !strcmp(n->a->text, "super"))) {
        return;
      }
      wrong_receiver = 1;
    }
  }
  size_t at = n->name_start ? n->name_start : n->start;
  source_diagnostic(
      n->source, at,
      decl->flags & F_PRIVATE ? "TS2341: Property '%s' is private and only accessible "
                                "within its declaring class."
      : wrong_receiver ? "TS2446: Protected property '%s' must be accessed through an "
                         "instance of the enclosing class or a subclass."
                       : "TS2445: Property '%s' is protected and only accessible "
                         "within its declaring class and subclasses.",
      name);
}

/* Search the static declarations of this class and its bases. A namespace
 * merged with a class may add other exports, but those are not static members. */
static int class_static_member(Check *c, Node *shape, const char *name) {
  for (unsigned depth = 0;
       shape && shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS) && depth < 64;
       depth++) {
    const char *id = shape->symbol ? shape->symbol->name : shape->text;
    Scope *scope = shape->symbol ? shape->symbol->scope : c->scope;
    Symbol *value = id ? frontend_find(scope, id, 0) : NULL;
    Node *decl = value ? value->declaration : NULL;
    if (decl && decl->kind == N_BIND) {
      Node *factory = parse_class_factory(decl->b);
      Node *statics =
          factory && check_same_class(shape, factory->annotation) ? factory->b : NULL;
      if (decl->annotation &&
          check_same_class(shape, decl->annotation->declaring_class)) {
        statics = decl->annotation;
      }
      for (Node *member = statics ? statics->items : NULL; member;
           member = member->next) {
        if (member->text && !strcmp(member->text, name)) {
          return 1;
        }
      }
    }
    Type *parent = shape->c ? shape->c->type : NULL;
    shape = parent ? parent->syntax : NULL;
  }
  return 0;
}

static Type *property_value(Check *c, Type *object, const char *name, int read) {
  Type *value = check_property(c->frontend, object, name);
  /* A missing field of a fresh empty literal contributes undefined on a
   * read. An assignment must still be valid on the widened receiver. */
  if (!value && object->kind == TYPE_UNION && read) {
    Type *left = object->element, *right = object->result;
    Type *other = left->syntax && left->syntax->kind == N_OBJECT     ? right
                  : right->syntax && right->syntax->kind == N_OBJECT ? left
                                                                     : NULL;
    Type *field = other ? check_property(c->frontend, other, name) : NULL;
    if (field) {
      value = check_union(c->frontend, field, frontend_undefined(c->frontend));
    }
  }
  return value;
}

static Type *property(Check *c, Node *n, Type *object, const char *name) {
  if (object->kind == TYPE_UNKNOWN && !object->syntax && n->kind == N_GET &&
      frontend_builtin(n->a) < 0) {
    source_diagnostic(n->source, n->start,
                      (n->a->kind == N_NAME || n->a->kind == N_GET)
                          ? "TS18046: The value is of type 'unknown'."
                          : "TS2571: Object is of type 'unknown'.");
    return primitive(c, TYPE_ANY);
  }
  int allowed = 1;
  if (n->a && n->a->kind == N_NAME && !strcmp(n->a->text, "super")) {
    for (Symbol *member = object->properties; member; member = member->next) {
      Node *decl = member->declaration;
      if (strcmp(member->name, name) || !decl) {
        continue;
      }
      size_t at = n->name_start ? n->name_start : n->start;
      if (decl->flags & F_ABSTRACT) {
        source_diagnostic(n->source, at,
                          "TS2513: Abstract member cannot be accessed via super.");
        allowed = 0;
      } else if (!object->constructor && object->syntax &&
                 (object->syntax->flags & F_CLASS) && !(decl->flags & F_METHOD_NAME) &&
                 !decl->c) {
        source_diagnostic(n->source, at,
                          "TS2855: Class field '%s' is not accessible via super.",
                          name);
        allowed = 0;
      }
      break;
    }
  }
  if (object->kind == TYPE_UNION && n->kind == N_GET) {
    Node *origin = NULL;
    int shared = 0;
    if (!common_member_origin(object, name, &origin, &shared)) {
      source_diagnostic(n->source, n->name_start ? n->name_start : n->start,
                        "TS2339: Property '%s' does not exist on this union.", name);
      return primitive(c, TYPE_ANY);
    }
    if (origin) {
      while (object->kind == TYPE_UNION) {
        object = object->element;
      }
    }
  }
  if (allowed) {
    check_access(c, n, object, name);
  }
  Type *value = property_value(c, object, name, c->array_target != n->a);
  if (!value) {
    value = frontend_primitive_member(c->frontend, c->scope, object, name);
  }
  /* A generic index can select its own field only after specialization.
   * Report the cycle at the first demand for the instantiated property. */
  if (value && value->kind == TYPE_INDEXED && value->element == object &&
      value->syntax && value->syntax->kind == N_TYPE_INDEX &&
      value->syntax->b->kind == N_TYPE_NAME && value->result->kind == TYPE_LITERAL &&
      !strcmp(value->result->name, name)) {
    source_diagnostic(
        n->source, n->start,
        "TS2589: Type instantiation is excessively deep and possibly infinite.");
    return primitive(c, TYPE_ANY);
  }
  if (value) {
    return value;
  }
  Type *bound = object->syntax && object->syntax->kind == N_TYPE_PARAMETER
                    ? object->element
                    : object;
  if (bound && nullish_parts(bound)) {
    Type *nonnull = strip_nullish(c->frontend, bound);
    if (nonnull) {
      value = check_property(c->frontend, nonnull, name);
      if (!value) {
        value = frontend_primitive_member(c->frontend, c->scope, nonnull, name);
      }
      if (value) {
        present_operand(c, n->a, n->start, bound);
        return value;
      }
    }
  }
  if (object->kind == ZX_OBJECT && class_static_member(c, object->syntax, name)) {
    source_diagnostic(n->source, n->name_start ? n->name_start : n->start,
                      "TS2576: Property '%s' is a static member of the class.", name);
    return primitive(c, TYPE_ANY);
  }
  const char *suggestion = frontend_suggest_member(c->frontend, object, name);
  if (suggestion) {
    size_t at = n->kind == N_INDEX ? n->b->start
                : n->name_start    ? n->name_start
                                   : n->start;
    source_diagnostic(
        n->source, at,
        "TS2551: Property '%s' does not exist on this type. Did you mean '%s'?", name,
        suggestion);
  } else if (n->kind == N_INDEX) {
    source_diagnostic(n->source, n->start,
                      "TS7053: value cannot be indexed by this expression");
  } else {
    source_diagnostic(n->source, n->name_start ? n->name_start : n->start,
                      "TS2339: property %s does not exist on this type", name);
  }
  return primitive(c, TYPE_ANY);
}

static int check_field_write(Frontend *, Node *, Type *);

/* A setter may accept a wider type than the getter exposes. Its parameter
 * was resolved in the declaration scope, including any generic arguments. */
static Type *setter_parameter(Node *member, Type *object) {
  const char *name = member->kind == N_GET ? member->text
                     : member->kind == N_INDEX && member->b->kind == N_STRING
                         ? member->b->text
                         : NULL;
  for (Symbol *p = name && object ? object->properties : NULL; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      Node *setter = p->declaration ? p->declaration->c : NULL;
      Node *param = setter && setter->kind == N_TYPE_FUNCTION ? setter->items : NULL;
      return param && param->annotation ? param->annotation->type : NULL;
    }
  }
  return NULL;
}

static int class_key_reference(Node *n) {
  return n && n->kind == N_NAME && !strncmp(n->text, "[[ClassKey", 10);
}

static Type *writable_member(Check *c, Node *member, Type *current) {
  // A remembered access can skip its children. Resolve the receiver
  // before looking up the writable field, rather than using its cache.
  Node *saved = c->array_target;
  if ((member->kind == N_INDEX && member->b->kind != N_STRING) ||
      (member->kind == N_GET && !strcmp(member->text, "length"))) {
    c->array_target = member->a;
  }
  Type *object = check_expression(c, member->a, NULL);
  c->array_target = saved;
  object = declared_read(c, member->a, object);
  if (!check_field_write(c->frontend, member, object)) {
    return NULL;
  }
  Type *write = setter_parameter(member, object);
  if (write) {
    return write;
  }
  if (object->numeric_view && member->kind == N_GET) {
    source_error(member->source, member->start,
                 "TS2540: typed array metadata is read only");
  }
  if (frontend_readonly_array(object) &&
      (member->kind == N_INDEX || frontend_kind(object) == ZX_ARRAY)) {
    source_diagnostic(member->source, member->start,
                      "TS2542: cannot write to a readonly array");
    return NULL;
  }
  if (object->kind == TYPE_ANY) {
    /* A guard narrows later reads, never what the member accepts. Resolve
     * declared host event handlers against the original receiver. */
    if (object->library_name &&
        (member->kind == N_GET || member->b->kind == N_STRING)) {
      return check_property(c->frontend, object,
                            member->kind == N_GET ? member->text : member->b->text);
    }
    return object;
  }
  if (member->kind == N_GET) {
    if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element &&
        object->element->kind == ZX_OBJECT && object->element->element &&
        !check_declared_member(object->element, member->text)) {
      source_diagnostic(member->source, member->name_start,
                        "TS2339: Property '%s' is not declared on the generic type.",
                        member->text);
      return NULL;
    }
    return check_property(c->frontend, object, member->text);
  } else if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER) {
    /* A generic constraint is not a writable index signature. */
    Type *key = check_expression(c, member->b, NULL);
    Type *bound = object->element;
    if (bound && bound->kind == ZX_OBJECT && bound->element) {
      Node *decl = member->b->symbol ? member->b->symbol->declaration : NULL;
      Node *annotation = decl ? decl->annotation : NULL;
      if ((annotation && annotation->kind == N_TYPE_KEYOF &&
           annotation->a->type == object) ||
          (key->syntax && (key->syntax->kind == N_TYPE_KEYOF ||
                           key->syntax->kind == N_TYPE_PARAMETER))) {
        Type *slot = primitive(c, TYPE_INDEXED);
        slot->element = object;
        slot->result = key;
        return slot;
      }
      if (key->kind == ZX_STRING || key->kind == ZX_NUMBER || key->kind == TYPE_UNION) {
        source_diagnostic(member->source, member->start,
                          "TS2862: A generic type can only be indexed for reading.");
        return NULL;
      }
    }
    if (bound && bound->properties) {
      Type *keys =
          key->syntax && key->syntax->kind == N_TYPE_PARAMETER ? key->element : key;
      if (keys && keys->kind == TYPE_UNION) {
        return frontend_write_index(c->frontend, bound, keys);
      }
    }
    return check_index(c->frontend, object, key);
  } else if (object->syntax && object->syntax->kind == N_TYPE_TUPLE) {
    return current;
  } else if (class_key_reference(member->b)) {
    /* The generated write installs this declaration, whose compatibility
     * with an index signature is checked once against the class shape. */
    return current;
  } else if (object->kind == ZX_OBJECT || object->kind == ZX_FUNCTION ||
             (object->kind == TYPE_UNION && frontend_kind(object) != ZX_ARRAY)) {
    Type *symbol = frontend_symbol_member(c->frontend, object,
                                          frontend_symbol_key(c->frontend, member->b));
    if (symbol) {
      return symbol;
    }
    Type *key = check_expression(c, member->b, NULL);
    Type *indexed = frontend_write_index(c->frontend, object, key);
    return indexed ? indexed : current;
  } else if (object->element) {
    return frontend_kind(object) == ZX_ARRAY ? frontend_element(c->frontend, object)
                                             : object->element;
  }
  return current;
}

/* A union permits an index when at least one of its alternatives has
 * the position. A shorter alternative contributes undefined to the read. */
static int missing_tuple_index(Type *type, double index) {
  if (type->kind == TYPE_UNION) {
    return missing_tuple_index(type->element, index) &&
           missing_tuple_index(type->result, index);
  }
  return type->kind == ZX_ARRAY && type->syntax && type->syntax->kind == N_TYPE_TUPLE &&
         !type->rest && index >= type->arity;
}

static Node *binding_property(Node *pattern, const char *name) {
  for (Node *part = pattern->items; part; part = part->next) {
    if (part->text && !strcmp(part->text, name)) {
      return part;
    }
  }
  return NULL;
}

/* An inferred parameter needs its whole pattern type before a sibling's
 * type is known. A deferred closure does not read the sibling at this point. */
static void sibling_default_read(Node *pattern, Node *part, Node *expr,
                                 unsigned depth) {
  if (!expr || expr->kind == N_FUNCTION || depth > 512) {
    return;
  }
  if (expr->kind == N_NAME && expr->symbol) {
    for (Node *prior = pattern->items; prior != part; prior = prior->next) {
      Node *name = prior->a;
      if (name && name->kind == N_NAME && name->symbol == expr->symbol) {
        source_diagnostic(
            name->source, name->start,
            "TS7022: '%s' is referenced in its own initializer and needs a type.",
            name->text);
        break;
      }
    }
    return;
  }
  sibling_default_read(pattern, part, expr->a, depth + 1);
  sibling_default_read(pattern, part, expr->b, depth + 1);
  sibling_default_read(pattern, part, expr->c, depth + 1);
  for (Node *item = expr->items; item; item = item->next) {
    sibling_default_read(pattern, part, item, depth + 1);
  }
}

static void inferred_object_defaults(Node *pattern, Node *initial) {
  if (pattern->kind != N_OBJECT || (initial && initial->kind != N_OBJECT)) {
    return;
  }
  for (Node *part = pattern->items; part; part = part->next) {
    if (!part->b || !part->text || (initial && binding_property(initial, part->text))) {
      continue;
    }
    sibling_default_read(pattern, part, part->b, 0);
    inferred_object_defaults(part->a, part->b);
  }
}

/* A fresh object must match the keys in a binding pattern. A
 * rest binding or a dynamic key can consume other properties as well. */
static void binding_excess(Node *pattern, Node *literal) {
  for (Node *part = pattern->items; part; part = part->next) {
    if ((part->flags & F_REST) || !part->text) {
      return;
    }
  }
  for (Node *field = literal->items; field; field = field->next) {
    if (field->flags & F_SPREAD) {
      if (field->a->kind == N_OBJECT) {
        binding_excess(pattern, field->a);
      }
      continue;
    }
    const char *name = field->text;
    if (field->b) {
      Type *key = field->b->type;
      name = key && key->kind == TYPE_LITERAL ? key->name : NULL;
    }
    if (name && !binding_property(pattern, name)) {
      source_diagnostic(field->source, field->start,
                        "TS2353: Unknown property '%s' in object literal.", name);
    }
  }
}

/* Counts the arrays among a union's members and gives the last one. */
static size_t array_members(Type *t, Type **array) {
  if (t->kind == TYPE_UNION) {
    return array_members(t->element, array) + array_members(t->result, array);
  }
  if (t->kind == ZX_ARRAY) {
    *array = t;
    return 1;
  }
  return 0;
}

/* A destructuring declaration contextually types a literal as a tuple. Reuse
 * the checked elements, descending only where the target also destructures. */
static Type *binding_source(Frontend *f, Scope *scope, Node *target, Node *value,
                            Type *type, int parameter) {
  if (!target || !value) {
    return type;
  }
  if (target->kind == N_OBJECT && value->kind == N_OBJECT && type->kind == ZX_OBJECT) {
    /* An empty declaration pattern imposes no context. An assignment
     * pattern, even an empty one, always supplies a target shape. */
    if (target->items) {
      binding_excess(target, value);
    }
    /* Refine only fields of this fresh initializer. A spread or duplicate
     * key may have replaced the original property. */
    for (Node *part = target->items; part; part = part->next) {
      if (!part->text || !part->a || part->a->kind == N_NAME) {
        continue;
      }
      Symbol *field = type->properties;
      while (field && strcmp(field->name, part->text)) {
        field = field->next;
      }
      for (Node *p = value->items; field && p; p = p->next) {
        if (p->a && p->text && !strcmp(p->text, part->text) &&
            p->a->type == field->type) {
          field->type = binding_source(f, scope, part->a, p->a, field->type, parameter);
          break;
        }
      }
    }
    return type;
  }
  /* TypeScript considers an object pattern tuple-like when it names index zero. */
  if ((target->kind != N_ARRAY &&
       !(target->kind == N_OBJECT && binding_property(target, "0"))) ||
      value->kind != N_ARRAY || value->b ||
      (type->syntax && type->syntax->kind == N_TYPE_TUPLE)) {
    return type;
  }
  for (Node *p = value->items; p; p = p->next) {
    if ((p->flags & F_SPREAD) || !p->type) {
      return type;
    }
  }
  Node *tuple = source_node(value->source, N_TYPE_TUPLE, value->start);
  Node **tail = &tuple->items;
  Node *part = target->items;
  size_t position = 0;
  for (Node *p = value->items; p; p = p->next, position++) {
    if (target->kind == N_OBJECT) {
      char name[32];
      snprintf(name, sizeof name, "%zu", position);
      part = binding_property(target, name);
    }
    while (part && (part->flags & F_REST)) {
      part = part->a->kind == N_ARRAY ? part->a->items : NULL;
    }
    *tail = source_node(value->source, N_TYPE_NAME, p->start);
    (*tail)->type = binding_source(f, scope, part ? part->a : NULL, p,
                                   frontend_widen(f, p->type), parameter);
    tail = &(*tail)->next;
    part = part ? part->next : NULL;
  }
  /* A parameter may accept more positions than its default supplies. The
   * omitted suffix is optional, with types from individual binding defaults.
   * A rest binding alone doesn't extend the initializer's tuple. */
  if (parameter && target->kind == N_ARRAY) {
    for (; part && !(part->flags & F_REST); part = part->next) {
      Type *item = frontend_primitive(f, TYPE_ANY);
      if (part->b) {
        item = frontend_widen(f, frontend_infer(f, scope, part->b));
        item = frontend_union(f, item, frontend_undefined(f));
      } else if (part->kind != N_EMPTY) {
        if (part->a->kind == N_NAME) {
          source_diagnostic(part->source, part->a->start,
                            "TS7031: binding element implicitly has an 'any' type");
        } else {
          frontend_implicit_bindings(part->a);
        }
      }
      *tail = source_node(part->source, N_TYPE_TUPLE_ITEM, part->start);
      (*tail)->flags = F_OPTIONAL;
      (*tail)->type = item;
      tail = &(*tail)->next;
    }
  }
  return frontend_type(f, scope, tuple);
}

Type *check_binding_default(Frontend *f, Scope *scope, Node *target, Node *value,
                            Type *type) {
  return binding_source(f, scope, target, value, type, 1);
}

static int array_only(Type *type) {
  if (type->kind == TYPE_UNION) {
    return array_only(type->element) && array_only(type->result);
  }
  return type->kind == ZX_ARRAY;
}

static Type *pattern_source(Check *c, Node *n, Type *type) {
  if (n->kind == N_ARRAY && n->pattern_source != PATTERN_ITERATE) {
    n->pattern_source = array_only(type) ? PATTERN_INDEX : PATTERN_ITERATE;
  }
  /* A pattern can be checked again with another type. */
  for (Node *b = n->kind == N_OBJECT ? n->items : NULL; b; b = b->next) {
    if (b->text && !b->c && b->pattern_source != PATTERN_OTHER) {
      b->pattern_source =
          check_own_member(c->frontend, type, b->text) ? PATTERN_OWN : PATTERN_OTHER;
    }
  }
  if (n->kind == N_OBJECT && !n->items && type->kind == TYPE_UNKNOWN && !type->syntax) {
    source_diagnostic(n->source, n->start, "TS2571: Object is of type 'unknown'.");
  }
  if (n->kind == N_OBJECT && !n->items &&
      (type->kind == ZX_VOID || type->kind == ZX_NULL)) {
    source_diagnostic(n->source, n->start,
                      type->kind == ZX_VOID ? "TS2532: Object is possibly 'undefined'."
                                            : "TS2531: Object is possibly 'null'.");
  }
  if (n->kind == N_ARRAY && type->kind != ZX_ARRAY && type->kind != TYPE_NEVER &&
      !implicit_iteration(c, type, n, 2765)) {
    source_diagnostic(n->source, n->start,
                      "TS2488: An array pattern requires an iterable.");
    return primitive(c, TYPE_ANY);
  }
  return type;
}

static Type *pattern_index(Check *c, Node *part, Type *type, size_t index) {
  if (type->kind == TYPE_NEVER) {
    return type;
  }
  if (missing_tuple_index(type, index)) {
    /* Even after reporting the missing slot, its value is undefined.
     * A default consumes it, and a nested pattern must still check it. */
    if (!part->b) {
      source_diagnostic(part->source, part->start,
                        type->kind == TYPE_UNION
                            ? "TS2339: Property '%zu' does not exist on this union."
                            : "TS2493: Tuple has no element at index %zu.",
                        index);
    }
    return frontend_undefined(c->frontend);
  }
  Type *item = frontend_index_type(c->frontend, type, index);
  return item ? item : frontend_iteration_element(c->frontend, type);
}

static Type *computed_pattern_item(Check *c, Type *object, Node *part) {
  Node *key = part->c;
  Type *index = check_expression(c, key, NULL);
  if (!frontend_property_key(index)) {
    source_diagnostic(part->source, part->start,
                      "TS2464: A computed property name must be of type 'string', "
                      "'number', 'symbol', or 'any'.");
    source_diagnostic(key->source, key->start,
                      "TS2538: This type cannot be used as an index type.");
    return primitive(c, TYPE_ANY);
  }
  Type *item = check_index(c->frontend, object, index);
  if (item) {
    return item;
  }
  if (object->kind == ZX_ARRAY && frontend_kind(index) == ZX_NUMBER) {
    return frontend_element(c->frontend, object);
  }
  if (object->kind == TYPE_NEVER) {
    return object;
  }
  if (index->kind == TYPE_ANY && object->kind != TYPE_ANY && object->kind != ZX_ARRAY &&
      !check_index_signature(object, ZX_STRING) &&
      !check_index_signature(object, ZX_NUMBER)) {
    source_diagnostic(key->source, key->start,
                      "TS2538: This type cannot be used as an index type.");
  } else if (index->kind == TYPE_LITERAL &&
             (index->element->kind == ZX_STRING || index->element->kind == ZX_NUMBER)) {
    item = frontend_primitive_member(c->frontend, c->scope, object, index->name);
    if (item) {
      return item;
    }
    source_diagnostic(key->source, key->start,
                      "TS2339: Property '%s' does not exist on this type.",
                      index->name);
  } else if (index->kind == ZX_STRING || index->kind == ZX_NUMBER) {
    source_diagnostic(key->source, key->start,
                      "TS2537: Type has no matching index signature for type '%s'.",
                      index->kind == ZX_STRING ? "string" : "number");
  }
  return primitive(c, TYPE_ANY);
}

/* Invalid assignment targets are a syntactic restriction even when the
 * receiver is known to be present and the chain cannot short-circuit. */
static int optional_target(Node *n) {
  for (; n && (n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL ||
               n->kind == N_NON_NULL);
       n = n->a) {
    if (n->flags & F_OPTIONAL) {
      return 1;
    }
  }
  return 0;
}

/* A part of a pattern takes ITEM or, where that is undefined, its default. */
static Type *defaulted(Check *c, Type *item, Type *initial) {
  Type *present = check_without(c->frontend, item, ZX_VOID);
  return present ? check_flow_union(c->frontend, present, initial) : initial;
}

/* A destructuring read uses the same flow location as an ordinary access.
 * These temporary references are only looked up, never added to the flow. */
static Type *pattern_read(Check *c, Node *source, Node *pattern, Node *part,
                          size_t index, Type *item) {
  if (!source || (part->flags & F_REST) || part->c) {
    return item;
  }
  Node key = {.kind = N_NUMBER, .number = index};
  Node access = {.kind = pattern->kind == N_ARRAY ? N_INDEX : N_GET,
                 .a = source,
                 .b = &key,
                 .text = part->text};
  Narrow *fact = check_fact(c, &access);
  Type *known = fact ? fact->type : NULL;
  if (known && part->a && part->a->kind == N_NAME && !check_covers(item, known)) {
    Node *read = source_alloc(&c->frontend->arena, sizeof *read);
    Node *place = source_alloc(&c->frontend->arena, sizeof *place);
    *read = access;
    *place = key;
    read->b = place;
    check_doubt(c, read, fact->since, frontend_resolve(part->a->symbol), item);
  }
  return known ? known : item;
}

static void assign_pattern(Check *c, Node *n, Type *t, Node *value) {
  if (n->kind == N_GET || n->kind == N_INDEX) {
    Type *current = check_expression(c, n, NULL);
    require_type(n, t, writable_member(c, n, current));
    return;
  }
  if (n->kind == N_NAME) {
    Symbol *symbol = frontend_resolve(n->symbol);
    if (!symbol) {
      frontend_infer(c->frontend, c->scope, n);
      return;
    }
    check_strict_write(c, n);
    if (immutable_binding(n, symbol)) {
      return;
    }
    Type *declared = frontend_symbol_type(c->frontend, symbol);
    require_type(n, t, declared);
    check_assign(c, n, assigned_top(n, declared, t));
    return;
  }
  t = pattern_source(c, n, t);
  int object = n->kind == N_OBJECT && value && value->kind == N_OBJECT;
  if (object) {
    binding_excess(n, value);
  }
  /* In [x, [y]] = [1, [2]], the second target receives just [2], not
   * the widened union of both source elements. A spread ends the known
   * positional prefix. Reuse the types from checking the RHS once. */
  int literal = n->kind == N_ARRAY && value && value->kind == N_ARRAY && !value->b;
  Node *position = literal ? value->items : NULL;
  size_t index = 0;
  for (Node *part = n->items; part; part = part->next, index++) {
    if (position && (position->flags & F_SPREAD)) {
      literal = 0;
      position = NULL;
    }
    Node *element = position;
    if (position) {
      position = position->next;
    }
    if (part->kind == N_EMPTY) {
      continue;
    }
    Type *item;
    Node suffix = {
        .kind = N_ARRAY, .items = element, .source = n->source, .start = part->start};
    if (part->flags & F_REST) {
      item = frontend_rest_type(c->frontend, t, n, index);
      if (literal && part->a->kind == N_NAME) {
        /* A literal tail preserves the individual positions of its values. */
        Node target = {.kind = N_ARRAY};
        item = binding_source(c->frontend, c->scope, &target, &suffix, item, 0);
      }
      /* A nested array pattern consumes the remaining literal positions. */
      element = literal && part->a->kind == N_ARRAY ? &suffix : NULL;
    } else if (literal) {
      item = element ? element->type : frontend_undefined(c->frontend);
    } else if (n->kind == N_ARRAY) {
      item = pattern_index(c, part, t, index);
    } else if (part->c) {
      item = computed_pattern_item(c, t, part);
    } else if (t->kind == TYPE_NEVER) {
      /* An empty iterable has no values from which to read a field. */
      item = t;
    } else if (part->b && value && value->kind == N_OBJECT &&
               !check_property(c->frontend, t, part->text)) {
      item = frontend_undefined(c->frontend);
    } else {
      item = property(c, part, t, part->text);
    }
    item = pattern_read(c, value, n, part, index, item);
    if (!item) {
      item = primitive(c, TYPE_UNKNOWN);
    }
    if (part->b) {
      Type *initial = check_expression(c, part->b, NULL);
      item = defaulted(c, item, initial);
    }
    if (optional_target(part->a)) {
      check_expression(c, part->a, NULL);
      source_diagnostic(part->source, part->a->start,
                        n->kind == N_OBJECT && (part->flags & F_REST)
                            ? "TS2778: The target of an object rest assignment may not "
                              "be an optional property access."
                            : "TS2779: The left-hand side of an assignment may not be "
                              "an optional property access.");
    } else {
      if (object && part->text && !(part->flags & F_REST)) {
        for (Node *entry = value->items; entry; entry = entry->next) {
          if (entry->text && !strcmp(entry->text, part->text) && entry->a &&
              entry->a->type == item) {
            element = entry->a;
          }
        }
      }
      assign_pattern(c, part->a, item, element);
    }
  }
}

static void pattern(Check *c, Node *n, Type *t, int annotated, Node *source) {
  if (n->kind == N_NAME) {
    Symbol *s = frontend_resolve(n->symbol);
    if (s) {
      s->type = t;
    }
    return;
  }
  t = pattern_source(c, n, t);
  n->plain_items = check_plain_items(t);
  size_t index = 0;
  for (Node *b = n->items; b; b = b->next, index++) {
    if (b->kind != N_EMPTY) {
      int invalid_rest = (b->flags & F_REST) && n->kind == N_OBJECT &&
                         t->kind != TYPE_ANY &&
                         !(t->syntax && t->syntax->kind == N_TYPE_PARAMETER &&
                           t->element && t->element->kind == TYPE_UNKNOWN) &&
                         !check_assignable(t, primitive(c, TYPE_NON_PRIMITIVE), 0);
      if (invalid_rest) {
        source_diagnostic(b->source, b->a->start,
                          "TS2700: Rest types may only be created from object types.");
      }
      if (n->kind == N_OBJECT && !(b->flags & F_REST) && !b->c) {
        check_access(c, b, t, b->text);
      }
      Type *item = invalid_rest         ? primitive(c, TYPE_ANY)
                   : b->flags & F_REST  ? frontend_rest_type(c->frontend, t, n, index)
                   : n->kind == N_ARRAY ? pattern_index(c, b, t, index)
                   : b->c               ? computed_pattern_item(c, t, b)
                                        : property_value(c, t, b->text, 1);
      if (!item && n->kind == N_OBJECT && !b->c && !(b->flags & F_REST)) {
        item = frontend_primitive_member(c->frontend, c->scope, t, b->text);
      }
      item = pattern_read(c, source, n, b, index, item);
      if (!item && n->kind == N_OBJECT && (t->kind != TYPE_UNKNOWN || !t->syntax) &&
          t->kind != TYPE_NEVER) {
        if (b->b && !annotated && t->kind == ZX_OBJECT) {
          item = frontend_undefined(c->frontend);
        } else {
          source_diagnostic(b->source, b->start,
                            "TS2339: Property '%s' does not exist on this type.",
                            b->text);
          item = primitive(c, TYPE_ANY);
        }
      }
      if (!item) {
        item = primitive(c, TYPE_UNKNOWN);
      }
      if (b->b) {
        Type *present = check_without(c->frontend, item, ZX_VOID);
        /* Later binding keys see both paths through a conditional default. */
        Check skipped = *c;
        Type *initial = check_expression(c, b->b, annotated ? present : NULL);
        if (c->flow != skipped.flow) {
          Check taken = *c;
          c->flow = skipped.flow;
          check_join_flow(c, &skipped, &taken);
        }
        if (!annotated) {
          /* An inferred binding can take either the present value or its default. */
          Node *decl =
              b->a->kind == N_NAME && b->a->symbol ? b->a->symbol->declaration : NULL;
          int fixed = decl && decl->kind == N_BIND && (decl->flags & F_CONST);
          initial =
              binding_source(c->frontend, c->scope, b->a, b->b,
                             fixed ? initial : frontend_widen(c->frontend, initial), 0);
          present = defaulted(c, item, initial);
        } else {
          require_type(b, initial, present ? present : item);
          if (!present) {
            present = frontend_widen(c->frontend, initial);
          }
        }
        item = present;
      }
      /* A repeated var binding retains its original declared type, including
       * when the same variable supplies the source of an object rest. */
      if (n->kind == N_OBJECT && (b->flags & F_REST) && b->a->kind == N_NAME) {
        Symbol *s = b->a->symbol;
        Node *decl = s ? s->declaration : NULL;
        if (decl && (decl->flags & F_VAR) && decl->a->kind == N_NAME && s->type) {
          if (!check_assignable(item, s->type, 0) ||
              !check_assignable(s->type, item, 0)) {
            source_diagnostic(
                b->source, b->a->start,
                "TS2403: subsequent variable declarations must have the same type");
          }
          continue;
        }
      }
      pattern(c, b->a, item, annotated, NULL);
    }
  }
}

void check_pattern(Check *c, Node *n, Type *t, int annotated) {
  pattern(c, n, t, annotated, NULL);
}

/* Track paths that can still reach the end of the constructor with the
 * field unassigned. A throw never produces an instance. Returning this
 * before assignment remains an error even if a later path assigns it. */
enum { FIELD_PENDING = 1, FIELD_EARLY_RETURN = 2 };

/* A private access may have been lowered to a local slot or a map lookup. */
Node *check_private_access(Node *n) {
  if (n->kind == N_NAME && n->declaring_class && n->text && n->text[0] == '#') {
    return n;
  }
  if (n->kind != N_GET) {
    return NULL;
  }
  if (n->flags & F_PRIVATE) {
    return n;
  }
  Node *base = n->a;
  if (base->kind == N_CAST) {
    base = base->a;
  }
  return base->kind == N_CALL && (base->flags & F_PRIVATE_RECEIVER) ? base : NULL;
}

static int field_paths(Node *n, Node *field) {
  const char *key = field->text;
  if (!n) {
    return FIELD_PENDING;
  }
  switch (n->kind) {
  case N_BLOCK: {
    int paths = FIELD_PENDING;
    for (Node *s = n->items; s && (paths & FIELD_PENDING); s = s->next) {
      paths = (paths & FIELD_EARLY_RETURN) | field_paths(s, field);
    }
    return paths;
  }
  case N_IF:
    return field_paths(n->b, field) | field_paths(n->c, field);
  case N_THROW:
    return 0;
  case N_RETURN:
    return FIELD_EARLY_RETURN;
  case N_TRY: {
    int paths = field_paths(n->a, field);
    if (n->c) {
      paths |= field_paths(n->c, field);
    }
    return n->d && !field_paths(n->d, field) ? 0 : paths;
  }
  case N_EXPR: {
    /* Installing a parameter property does not initialize a separate
     * declaration with the same name. */
    if ((n->flags & F_PARAMETER_PROPERTY) ||
        (n->a->kind == N_BINARY && (n->a->flags & F_METHOD_INSTALL))) {
      return FIELD_PENDING;
    }
    Node *expr = n->a;
    if (expr->kind == N_BINARY && !strcmp(expr->text, "=")) {
      /* Running field decorators with undefined is not a source assignment. */
      if ((expr->flags & F_FIELD_VALUE) && expr->b->kind == N_CALL &&
          (expr->b->flags & F_OMITTED)) {
        return FIELD_PENDING;
      }
      Node *left = expr->a;
      Node *slot = check_private_access(left);
      if (slot && !strcmp(slot->text, key) &&
          (slot->kind == N_NAME || (slot->items && slot->items->kind == N_NAME &&
                                    !strcmp(slot->items->text, "this")))) {
        return 0;
      }
      const char *name = left->kind == N_GET ? left->text
                         : left->kind == N_INDEX && left->b->kind == N_STRING
                             ? left->b->text
                             : NULL;
      if (((name && !strcmp(name, key)) || (field->d && left->kind == N_INDEX &&
                                            check_same_reference(field->d, left->b))) &&
          left->a->kind == N_NAME && !strcmp(left->a->text, "this")) {
        return 0;
      }
    }
    break;
  }
  }
  return FIELD_PENDING;
}

/* A method name is checked in its declaration context, outside the flow
 * of its body. Its key still needs normal lookup and type checking. */
static Type *check_member_name(Check *c, Node *key, Type *expected) {
  Check name = *c;
  name.in_member_name = 1;
  return check_expression(&name, key, expected);
}

static void check_class_key(Check *c, Node *key, Node *factory, int nested) {
  if (!key) {
    return;
  }
  nested |= key->kind == N_FUNCTION;
  if (key->kind == N_NAME && key->symbol) {
    Node *decl = key->symbol->declaration;
    if (decl && decl->kind == N_BIND && decl->b == factory) {
      source_diagnostic(key->source, key->start,
                        "TS2449: Class '%s' used before its declaration.", key->text);
    }
    if (!nested && !check_known(c, key) && decl && decl->kind == N_BIND &&
        (decl->flags & F_VAR) && !(decl->flags & (F_AMBIENT | F_EXPORT)) &&
        !decl->annotation && !decl->b && decl->a->kind == N_NAME) {
      source_diagnostic(
          decl->source, decl->start,
          "TS7034: Variable '%s' implicitly has type 'any' in some locations "
          "where its type cannot be determined.",
          key->text);
      source_diagnostic(key->source, key->start,
                        "TS7005: Variable '%s' implicitly has an 'any' type.",
                        key->text);
    }
  }
  check_class_key(c, key->a, factory, nested);
  check_class_key(c, key->b, factory, nested);
  check_class_key(c, key->c, factory, nested);
  for (Node *item = key->items; item; item = item->next) {
    check_class_key(c, item, factory, nested);
  }
}

/* Override checks use the public method signature. The implicit receiver
 * refers to a different class on each side and method parameters are
 * bivariant, unlike parameters of a function-valued field. */
static int override_assignable(Frontend *f, Symbol *actual, Symbol *expected) {
  Node *decl = actual->declaration;
  if (!(decl->flags & F_METHOD_NAME) || actual->type->kind != ZX_FUNCTION ||
      expected->type->kind != ZX_FUNCTION || actual->type->next ||
      expected->type->next) {
    return check_assignable(actual->type, expected->type, 0);
  }
  Type from = *actual->type, to = *expected->type;
  from.receiver = to.receiver = NULL;
  if (decl->b && !decl->b->annotation) {
    from.result = frontend_widen(f, from.result);
  }
  if (expected->declaration && expected->declaration->b &&
      !expected->declaration->b->annotation) {
    to.result = frontend_widen(f, to.result);
  }
  if (check_assignable(&from, &to, 0)) {
    return 1;
  }
  if (from.required > to.arity ||
      (to.result->kind != ZX_VOID && !check_assignable(from.result, to.result, 0))) {
    return 0;
  }
  from.result = to.result;
  to.required = 0;
  return check_assignable(&to, &from, 0);
}

static int unique_symbol_key(Node *key);

static int dynamic_override(Node *field) {
  Node *key = field->d;
  if (!key || !key->type || key->type->kind == TYPE_LITERAL || unique_symbol_key(key)) {
    return 0;
  }
  if (key->kind == N_GET && frontend_builtin(key->a) == ZX_BUILTIN_SYMBOL) {
    return 0;
  }
  return key->type->kind == ZX_STRING || key->type->kind == ZX_NUMBER ||
         (key->type->kind == TYPE_SYMBOL && !key->type->syntax);
}

static void check_missing_overrides(Frontend *f, Node *members, Type *base) {
  if (members && base && base->kind != TYPE_UNKNOWN && base->kind != TYPE_ANY) {
    for (Node *field = members->items; field; field = field->next) {
      const char *name = field->text;
      if (field->d && field->d->type && field->d->type->kind == TYPE_LITERAL &&
          field->d->type->element->kind == ZX_STRING) {
        name = field->d->type->name;
      }
      if (!(field->flags & F_OVERRIDE) || !field->text || dynamic_override(field) ||
          check_property(f, base, name)) {
        continue;
      }
      const char *suggestion = frontend_suggest_member(f, base, name);
      if (suggestion) {
        source_diagnostic(
            field->source, field->name_start,
            "TS4117: No base member named '%s' to override. Did you mean '%s'?",
            field->text, suggestion);
      } else {
        source_diagnostic(
            field->source, field->name_start,
            "TS4113: Member '%s' cannot override a member absent from the base class.",
            field->text);
      }
    }
  }
}

static void check_static_overrides(Check *c, Node *shape, Node *members) {
  if (!shape->c || !shape->c->text || !members) {
    return;
  }
  for (Node *field = members->items; field; field = field->next) {
    if (field->flags & F_OVERRIDE) {
      Symbol *base = frontend_find(c->scope, shape->c->text, 0);
      if (base) {
        check_missing_overrides(c->frontend, members,
                                frontend_symbol_type(c->frontend, base));
      }
      break;
    }
  }
}

/* An ambient namespace stores class constructors as properties. Resolve a
 * sibling base there before looking in the surrounding lexical scope. */
static void check_ambient_overrides(Check *c, Node *statics, Node *space) {
  if (statics->flags & F_NAMESPACE) {
    for (Node *member = statics->items; member; member = member->next) {
      if (member->annotation && member->annotation->kind == N_TYPE_OBJECT) {
        check_ambient_overrides(c, member->annotation, statics);
      }
    }
    return;
  }
  Node *shape = statics->declaring_class;
  if (!shape || !shape->c || !shape->c->text) {
    return;
  }
  Node *base = NULL;
  for (Node *prop = space ? space->items : NULL; prop; prop = prop->next) {
    if (prop->annotation && prop->annotation->declaring_class && prop->annotation->a &&
        prop->annotation->a->a && prop->annotation->a->a->text &&
        !strcmp(prop->annotation->a->a->text, shape->c->text)) {
      base = prop->annotation;
      break;
    }
  }
  for (Node *field = shape->items; field; field = field->next) {
    if (field->flags & F_OVERRIDE) {
      check_missing_overrides(c->frontend, shape,
                              frontend_type(c->frontend, c->scope,
                                            base ? base->declaring_class : shape->c));
      break;
    }
  }
  if (base) {
    check_missing_overrides(c->frontend, statics,
                            frontend_type(c->frontend, c->scope, base));
  } else {
    check_static_overrides(c, shape, statics);
  }
}

/* Report incompatible overrides on their declarations. A missing member
 * or a private member from another class remains a class-level error. */
static int check_overrides(Frontend *f, Type *instance, Type *base, Node *constructor) {
  int incompatible = 0;
  if (constructor) {
    check_missing_overrides(f, constructor->annotation, base);
  }
  for (Symbol *expected = base->properties; expected; expected = expected->next) {
    Symbol *actual = instance->properties;
    while (actual && strcmp(actual->name, expected->name)) {
      actual = actual->next;
    }
    if (!actual || !actual->declaration ||
        actual->declaration == expected->declaration || !actual->type ||
        !expected->type ||
        (expected->declaration && (expected->declaration->flags & F_PRIVATE)) ||
        (actual->declaration->flags & F_PRIVATE)) {
      continue;
    }
    /* Two computed keys with the same spelling need not be the same
     * property. Only statically known names can establish an override. */
    Node *key = actual->declaration->kind == N_PROPERTY ? actual->declaration->d : NULL;
    if (key && (!key->type || key->type->kind != TYPE_LITERAL) &&
        frontend_builtin(key) != ZX_BUILTIN_WELL_KNOWN_SYMBOL) {
      continue;
    }
    /* Only emitted fields can overwrite a base field. An assignment on
     * every path through the derived constructor initializes the new slot. */
    Node *field = actual->declaration;
    if (constructor && !field->b && !field->c && field->annotation &&
        !(field->flags & (F_AMBIENT | F_ABSTRACT | F_TYPE_ONLY | F_METHOD_NAME)) &&
        expected->declaration &&
        !(expected->declaration->flags & (F_ABSTRACT | F_TYPE_ONLY | F_METHOD_NAME)) &&
        !(constructor->annotation->flags & F_AMBIENT) &&
        ((field->flags & F_DEFINITE) || field_paths(constructor->a, field))) {
      source_diagnostic(field->source, field->start,
                        "TS2612: Property '%s' will overwrite the base property. "
                        "Add an initializer or a 'declare' modifier.",
                        field->text);
    }
    /* An accessor occupies a prototype descriptor while an instance field
     * creates an own property. Structural compatibility alone misses this
     * difference. Even an invalid abstract field initializer creates storage. */
    Node *inherited = expected->declaration;
    if (constructor && inherited && (inherited->flags & F_CLASS_MEMBER) &&
        inherited->kind == N_PROPERTY && field->kind == N_PROPERTY &&
        (!(inherited->flags & F_ABSTRACT) ||
         (inherited->b && !inherited->c && !(inherited->flags & F_METHOD_NAME))) &&
        !frontend_javascript_source(field->source)) {
      int method = !field->c && (field->flags & F_METHOD_NAME);
      int base_method = !inherited->c && (inherited->flags & F_METHOD_NAME);
      const char *message = NULL;
      if (inherited->c && !field->c) {
        message =
            method
                ? "TS2426: Base accessor '%s' is overridden as a method."
                : "TS2610: Base accessor '%s' is overridden as an instance property.";
      } else if (!inherited->c && field->c) {
        message = base_method
                      ? "TS2423: Base method '%s' is overridden as an accessor."
                      : "TS2611: Base property '%s' is overridden as an accessor.";
      } else if (method && !base_method) {
        message = "TS2425: Base property '%s' is overridden as a method.";
      }
      if (message) {
        source_diagnostic(field->source,
                          field->name_start ? field->name_start : field->start, message,
                          actual->name);
      }
    }
    if (!override_assignable(f, actual, expected)) {
      Node *member = actual->declaration;
      source_diagnostic(member->source,
                        member->name_start ? member->name_start : member->start,
                        "TS2416: Property '%s' is not assignable to the same property "
                        "in the base type.",
                        actual->name);
      incompatible = 1;
    }
  }
  return incompatible;
}

/* Computed accessors retain separate runtime descriptors. Once both keys
 * resolve to the same literal or unique symbol, share their contextual type. */
static void pair_computed_accessors(Node *getter, Node *setter) {
  getter->flags &= ~F_READONLY;
  if (setter->annotation) {
    if (!getter->b->annotation) {
      getter->b->annotation = setter->annotation;
    }
    return;
  }
  for (Node *part = setter->c->items; part; part = part->next) {
    Node *method = part->a;
    /* A decorated descriptor reads the replacement binding. Its initializer
     * still owns the original signature and untyped setter parameter. */
    if (method->kind == N_NAME && method->symbol && method->symbol->declaration &&
        method->symbol->declaration->kind == N_BIND) {
      method = method->symbol->declaration->b;
    }
    if (!strcmp(part->text, "set") && method && method->kind == N_FUNCTION &&
        method->items) {
      Node *value = method->items;
      while (value->next) { /* A method on the prototype has its receiver first. */
        value = value->next;
      }
      setter->annotation = value->annotation = getter_type(getter->b);
      setter->flags &= ~F_OMITTED;
    }
  }
}

/* A repeated property access in a computed name is a collision only if it
 * denotes one specific key. Its getter and setter still run as separate
 * definitions, so both expressions are evaluated in declaration order. */
static void check_computed_member(Check *c, Node *members, Node *field) {
  Node *key = field->d;
  if (!key || frontend_javascript_source(field->source) ||
      (key->kind != N_NAME && (key->kind != N_GET || key->a->kind != N_NAME ||
                               !strcmp(key->a->text, "Symbol")))) {
    return;
  }
  for (Node *other = members->items; other != field; other = other->next) {
    if (!other->d || strcmp(field->text, other->text)) {
      continue;
    }
    Type *type = frontend_infer(c->frontend, c->scope, key);
    if (type->kind != TYPE_LITERAL && !(type->kind == TYPE_SYMBOL && type->syntax) &&
        !unique_symbol_key(key)) {
      return;
    }
    if (field->c && other->c && !!field->b != !!other->b) {
      pair_computed_accessors(field->b ? field : other, field->b ? other : field);
      continue;
    }
    int methods = !field->c && !other->c && (field->flags & F_METHOD_NAME) &&
                  (other->flags & F_METHOD_NAME);
    const char *message = methods ? "TS2393: Duplicate function implementation."
                                  : "TS2300: Duplicate identifier '%s'.";
    source_diagnostic(other->source, other->name_start, message, other->text);
    source_diagnostic(field->source, field->name_start, message, field->text);
  }
}

static void check_class_fields(Check *c, Node *n) {
  Node *shape = n->annotation;
  if (!(n->flags & F_CLASS) || !shape || shape->kind != N_TYPE_OBJECT ||
      (shape->flags & F_AMBIENT)) {
    return;
  }
  for (int i = 0; i < 2; i++) {
    Node *members = i ? n->b : shape;
    for (Node *field = members ? members->items : NULL; field; field = field->next) {
      Node *method = i ? field->a : field->b;
      if ((field->flags & F_METHOD_NAME) && method && method->kind == N_FUNCTION &&
          method->c) {
        /* Duplicate implementations invalidate the entire overload group. */
        for (Node *other = members->items; other; other = other->next) {
          Node *body = i ? other->a : other->b;
          if (other != field && (other->flags & F_METHOD_NAME) && body &&
              body->kind == N_FUNCTION && !strcmp(field->text, other->text)) {
            for (Node *sig = method->c; sig; sig = sig->next) {
              source_diagnostic(sig->source, sig->start,
                                "TS2393: Duplicate function implementation.");
            }
            break;
          }
        }
      }
      check_class_key(c, field->d, n, 0);
      check_computed_member(c, members, field);
      if (field->d && (field->flags & F_OVERRIDE)) {
        frontend_infer(c->frontend, c->scope, field->d);
        if (dynamic_override(field)) {
          source_diagnostic(field->source, field->name_start,
                            "TS4127: A member with a dynamic name cannot have an "
                            "'override' modifier.");
        }
      }
      /* Instance keys are checked when the shape is resolved. Static keys
       * are evaluated outside that shape, on the constructor itself. */
      if (i && field->d) {
        Type *key = frontend_infer(c->frontend, c->scope, field->d);
        if (key->kind == TYPE_UNKNOWN && field->d->kind == N_CALL) {
          key = check_member_name(c, field->d, NULL);
        }
        if (!frontend_property_key(key)) {
          source_diagnostic(field->source,
                            field->name_start ? field->name_start : field->start,
                            "TS2464: invalid computed property key");
        }
      }
      if (i) {
        Type *key = field->d ? field->d->type : NULL;
        const char *name =
            key && key->kind == TYPE_LITERAL && key->element->kind == ZX_STRING
                ? key->name
                : field->text;
        if (name && !strcmp(name, "prototype")) {
          size_t at = field->name_start ? field->name_start : field->start;
          if ((field->flags & F_METHOD_NAME) && !field->c) {
            source_diagnostic(field->source, at,
                              "TS2300: Duplicate identifier 'prototype'.");
          }
          source_diagnostic(field->source, at,
                            "TS2699: Static property 'prototype' conflicts with the "
                            "built-in constructor property.");
        }
      }
      if (field->d && (field->flags & F_MISSING_IMPLEMENTATION)) {
        Type *key = check_member_name(c, field->d, NULL);
        if (key->kind == TYPE_SYMBOL || key->kind == TYPE_LITERAL) {
          source_diagnostic(field->source, field->start,
                            "TS2391: Function implementation is missing or not "
                            "immediately following the declaration.");
        }
      }
    }
  }
  for (int i = 0; i < 2; i++) {
    Node *members = i ? n->b : shape;
    for (Node *field = members ? members->items : NULL; field; field = field->next) {
      if (field->c && (field->flags & F_OMITTED)) {
        source_diagnostic(
            field->source, field->name_start ? field->name_start : field->start,
            "TS7032: Setter '%s' implicitly has an 'any' type.", field->text);
      }
    }
  }
  Scope *field_scope = frontend_field_scope(c->frontend, n->scope, n);
  for (Node *key = shape->b; key; key = key->next) {
    if (key->annotation && field_paths(n->a, key) &&
        !check_assignable(frontend_undefined(c->frontend),
                          frontend_type(c->frontend, field_scope, key->annotation),
                          0)) {
      source_diagnostic(key->source, key->start,
                        "TS2564: property %s has no initializer and is not definitely "
                        "assigned in the constructor",
                        key->text);
    }
  }
  for (Node *field = shape->items; field; field = field->next) {
    if (field->annotation && field->annotation->kind == N_TYPE_FUNCTION &&
        field->annotation->a && (field->annotation->a->flags & F_OMITTED)) {
      source_diagnostic(
          field->source, field->start,
          "TS7010: '%s' lacks a return-type annotation and implicitly has an "
          "'any' return type.",
          field->text);
    }
    int initialized =
        field->b && !(field->b->kind == N_CALL && (field->b->flags & F_OMITTED));
    if ((field->flags & F_TYPE_ONLY) || initialized || field->c || !field->annotation ||
        !field->text || !strcmp(field->text, "[]") ||
        (field->flags & (F_DEFINITE | F_OPTIONAL | F_AMBIENT | F_ABSTRACT))) {
      continue;
    }
    size_t start = field->name_start ? field->name_start : field->start;
    char first = field->source->text[start];
    if (first == '\'' || first == '"' || (first >= '0' && first <= '9')) {
      continue;
    }
    Type *type = frontend_type(c->frontend, field_scope, field->annotation);
    /* When a field collides with an accessor, definite assignment uses
     * the property's read type, including an implicit any setter. */
    for (Node *other = shape->items; other; other = other->next) {
      if (other == field || strcmp(other->text, field->text)) {
        continue;
      }
      if (other->c && !other->b) {
        type = other->annotation
                   ? frontend_type(c->frontend, field_scope, other->annotation)
                   : primitive(c, TYPE_ANY);
      } else if (other->flags & F_OPTIONAL) {
        type = check_union(c->frontend, type, frontend_undefined(c->frontend));
      }
    }
    if (!check_assignable(frontend_undefined(c->frontend), type, 0) &&
        field_paths(n->a, field)) {
      source_diagnostic(field->source, field->start,
                        "TS2564: property %s has no initializer and is not definitely "
                        "assigned in the constructor",
                        field->text);
    }
  }
}

/* A destructuring parameter gets its implicit type from the bindings,
 * including nested patterns. Defaults and object rest supply their own types. */
void frontend_implicit_bindings(Node *pattern) {
  for (Node *part = pattern->items; part; part = part->next) {
    if (part->kind == N_EMPTY || part->b ||
        ((part->flags & F_REST) &&
         (pattern->kind == N_OBJECT || part == pattern->items))) {
      continue;
    }
    if (part->a->kind == N_NAME) {
      source_diagnostic(part->source, part->a->start,
                        "TS7031: binding element implicitly has an 'any' type");
    } else {
      frontend_implicit_bindings(part->a);
    }
  }
}

/* Whether a literal keeps its type where WANTED is expected. A type parameter bound to
 * strings is inferred from the literal itself. */
static int expects_literal(Type *wanted) {
  if (!wanted) {
    return 0;
  }
  if (wanted->kind == TYPE_UNION) {
    return expects_literal(wanted->element) || expects_literal(wanted->result);
  }
  if (wanted->syntax && wanted->syntax->kind == N_TYPE_PARAMETER) {
    Type *bound = wanted->element;
    return bound && (frontend_kind(bound) == ZX_STRING ||
                     frontend_kind(bound) == ZX_NUMBER || expects_literal(bound));
  }
  return wanted->kind == TYPE_LITERAL;
}

/* A contextual union can admit both synchronous and asynchronous factories.
 * Only the protocol implemented by this generator supplies its context. */
static Type *generator_protocol(Type *type, int async) {
  if (!type) {
    return NULL;
  }
  if (type->kind == TYPE_UNION) {
    Type *left = generator_protocol(type->element, async),
         *right = generator_protocol(type->result, async);
    return left && right ? NULL : left ? left : right;
  }
  if (!type->name || (!strncmp(type->name, "Async", 5)) != async) {
    return NULL;
  }
  const char *name = type->name + (async ? 5 : 0);
  return !strcmp(name, "Generator") || !strcmp(name, "Iterator") ||
                 !strcmp(name, "Iterable")
             ? type
             : NULL;
}

static Type *function(Check *c, Node *n, Type *expected) {
  if (c->invocation && c->invocation->function == n && c->invocation->context) {
    expected = c->invocation->context;
  }
  expected = contextual_function(c, expected);
  if ((n->flags & F_CLASS) && !(n->flags & F_CHECKED)) {
    /* Check definite assignment in declaration order. A later recursive
     * field type should not preempt an earlier uninitialized field. */
    if (n->type_parameters) {
      frontend_declare_type_parameters(c->frontend, n->scope, n);
    }
    check_class_fields(c, n);
  }
  if ((n->flags & F_GETTER) && n->annotation &&
      n->annotation->kind == N_TYPE_PREDICATE) {
    frontend_type(c->frontend, n->scope, n->annotation);
  }
  /* A predicate may query typeof on its own contextually typed parameter. */
  if (n->annotation && n->annotation->kind == N_TYPE_PREDICATE && expected &&
      expected->kind == ZX_FUNCTION && !(n->flags & F_CHECKED)) {
    size_t index = 0;
    for (Node *p = n->items; p && index < expected->arity; p = p->next, index++) {
      if (!p->annotation && !p->b && p->a->kind == N_NAME) {
        check_pattern(c, p->a, expected->parameters[index], 1);
      }
    }
  }
  Type *t = frontend_infer(c->frontend, n->scope, n);
  if (n->flags & F_CHECKED) {
    return t;
  }
  n->flags |= F_CHECKED;
  if ((n->flags & F_CLASS) && n->annotation && n->annotation->kind == N_TYPE_OBJECT) {
    Node *shape = n->annotation;
    if (shape->c && shape->c->type) {
      if (!check_overrides(c->frontend, t->result, shape->c->type, n)) {
        shape->c->flags |= F_CHECKED;
      }
      check_static_overrides(c, shape, n->b);
    }
    for (Node *implementation = shape->d; implementation;
         implementation = implementation->next) {
      Type *target = frontend_type(c->frontend, n->scope, implementation);
      if (check_assignable(n->type->result, target, 0)) {
        implementation->flags |= F_CHECKED;
      } else if (!check_overrides(c->frontend, t->result, target, NULL)) {
        if (check_disjoint_weak_type(n->type->result, target)) {
          source_diagnostic(
              n->source, shape->name_start,
              "TS2559: The class has no properties in common with its target type.");
          continue;
        }
        int is_class = target->syntax && (target->syntax->flags & F_CLASS);
        source_diagnostic(n->source, shape->name_start,
                          is_class
                              ? "TS2720: Class incorrectly implements class '%s'."
                              : "TS2420: Class incorrectly implements interface '%s'.",
                          implementation->text ? implementation->text : "interface");
      }
    }
  }
  Check child = *c;
  check_enter_function(&child, n);
  size_t i = 0;
  Node *first = n->items;
  int implicit_receiver = 0;
  if (t->receiver) {
    if (t->implicit_receiver && expected && expected->kind == ZX_FUNCTION &&
        expected->receiver && !expected->implicit_receiver) {
      t->receiver = first->type = expected->receiver;
    } else if (!first->annotation) {
      if (expected && expected != t && expected->kind == ZX_FUNCTION &&
          expected->receiver && !expected->implicit_receiver) {
        t->receiver = first->type = expected->receiver;
      } else if (t->implicit_receiver) {
        implicit_receiver = 1;
      } else {
        source_diagnostic(first->source, first->start,
                          "TS7006: Parameter 'this' implicitly has an 'any' type.");
      }
    }
    check_pattern(&child, first->a, t->receiver, 1);
    first = first->next;
  }
  /* Parameter defaults and the body use the same receiver. Only arrows
   * inherit it from the enclosing context. */
  if (!(n->flags & F_ARROW)) {
    child.implicit_this =
        (n->flags & F_ORDINARY_FUNCTION) &&
        (implicit_receiver ||
         (!t->receiver &&
          !(expected && expected->kind == ZX_FUNCTION && expected->receiver)));
  }
  /* The lowered resume function executes the generator's own body. Its
   * positional parameters still refer to the outer rest tuple. */
  if (!n->text || strcmp(n->text, "#resume")) {
    child.tuple_parameters = NULL;
    child.tuple_context = NULL;
  }
  for (Node *p = first; p; p = p->next, i++) {
    Type *value = t->parameters[i];
    /* A default supplies a value on omission. A contextual parameter type
     * still governs both the initializer and subsequent uses in the body. */
    int contextual = !p->annotation && expected && (!p->b || expected->result) &&
                     expected != t && expected->kind == ZX_FUNCTION &&
                     (i < expected->arity || expected->rest);
    if (!contextual && !p->annotation && !frontend_javascript_source(p->source)) {
      inferred_object_defaults(p->a, p->b);
    }
    if (!contextual && (p->flags & F_REST) && !p->annotation && !p->b && expected &&
        expected != t && expected->kind == ZX_FUNCTION && i == expected->arity) {
      p->type = frontend_parameter_tuple(c->frontend, p, expected, i);
      value = t->parameters[i] = p->type->element;
    } else if (contextual) {
      value = t->parameters[i] =
          expected->parameters[i < expected->arity ? i : expected->arity - 1];
      /* A rest binding receives the remaining parameter list. The call
       * signature instead accepts each of its possible elements. */
      if (p->flags & F_REST) {
        if (expected->syntax == n && value->syntax &&
            value->syntax->kind == N_TYPE_TUPLE) {
          p->type = value;
          value = t->parameters[i] = value->element;
        } else if (expected->rest && i + 1 == expected->arity &&
                   value->kind == TYPE_UNION && check_tuple_alternatives(value)) {
          p->type = value;
        } else if (!expected->rest || i + 1 < expected->arity) {
          p->type = frontend_parameter_tuple(c->frontend, p, expected, i);
          value = t->parameters[i] = p->type->element;
        }
      }
      if (expected->rest && i + 1 >= expected->arity && !(p->flags & F_REST) &&
          value->syntax && value->syntax->kind == N_TYPE_PARAMETER && value->element &&
          check_tuple_alternatives(value->element)) {
        value = value->element;
      }
      if (expected->rest && i + 1 >= expected->arity && !(p->flags & F_REST) &&
          value->kind == TYPE_UNION && check_tuple_alternatives(value)) {
        if (i + 1 == expected->arity) {
          child.tuple_parameters = p;
          child.tuple_context = value;
        }
        value = t->parameters[i] =
            frontend_index_type(c->frontend, value, i + 1 - expected->arity);
      }
      if (p->b) {
        /* Contextual defaults widen literal parameters in the body. */
        value = t->parameters[i] = frontend_widen(c->frontend, value);
      }
    } else if (value->kind == TYPE_UNKNOWN && !p->annotation && expected &&
               expected->kind == TYPE_ANY && expected->name &&
               !strcmp(expected->name, "WebIDL")) {
      value = t->parameters[i] = expected;
    } else if (!p->annotation && !p->b &&
               (p->a->kind != N_NAME || value->kind == TYPE_UNKNOWN ||
                ((p->flags & F_OPTIONAL) && value->kind == TYPE_UNION &&
                 value->element->kind == TYPE_UNKNOWN))) {
      if (p->a->kind != N_NAME) {
        frontend_implicit_bindings(p->a);
      } else if (p->flags & F_REST) {
        source_diagnostic(p->source, p->start,
                          "TS7019: Rest parameter implicitly has an 'any[]' type.");
      } else {
        source_diagnostic(
            p->source, p->start,
            "TS7006: parameter requires a type or a contextual function type");
      }
      if (p->a->kind == N_NAME) {
        value = t->parameters[i] = primitive(c, TYPE_ANY);
      }
    }
    if (p->b) {
      /* Omission is legal at the call site, but does not add undefined
       * to an explicitly declared type when checking the default. */
      Type *declared =
          p->annotation ? frontend_type(c->frontend, n->scope, p->annotation) : value;
      /* The call signature stores a rest element. The initializer supplies
       * the entire binding, even when the parser has rejected its default. */
      if ((p->flags & F_REST) && !p->annotation) {
        declared = NULL;
        if (contextual) {
          declared = primitive(c, ZX_ARRAY);
          declared->element = value;
        }
      }
      Type *initial = check_expression(&child, p->b, declared);
      require_type(p, initial, declared);
      if ((p->flags & F_REST) && !p->annotation) {
        p->type = declared ? declared : initial;
      }
      Type *present = check_without(c->frontend, value, ZX_VOID);
      value = present ? present : initial;
    } else if ((p->flags & F_OPTIONAL) && p->a->kind != N_NAME && n->a) {
      source_diagnostic(p->source, p->a->start,
                        "TS2463: A binding pattern parameter cannot be optional in an "
                        "implementation signature.");
      value = check_without(c->frontend, value, ZX_VOID);
      if (!value) {
        value = primitive(c, TYPE_ANY);
      }
    }
    if (p->flags & F_REST) {
      if (!p->annotation && !p->b &&
          !(p->type &&
            ((p->type->syntax && p->type->syntax->kind == N_TYPE_TUPLE) ||
             (p->type->kind == TYPE_UNION && check_tuple_alternatives(p->type))))) {
        p->type = primitive(c, ZX_ARRAY);
        p->type->element = value;
      }
      value = p->type;
    }
    p->type = value;
    check_pattern(&child, p->a, value, p->annotation != NULL);
  }
  child.labels = NULL;
  child.result = NULL;
  GeneratorTypes inferred = {0};
  if (n->flags & F_GENERATOR) {
    int infer = n->annotation && (n->annotation->flags & F_GENERATOR);
    Type *protocol =
        infer ? (expected && expected->kind == ZX_FUNCTION ? expected->result : NULL)
              : t->result;
    child.yield_context = generator_protocol(protocol, !!(n->a->flags & F_ASYNC));
    child.generator = infer && child.yield_context ? &inferred : NULL;
    Type *input = iterator_input(c->frontend, child.yield_context);
    if (input) {
      for (Node *slot = n->a->items; slot; slot = slot->next) {
        if (slot->kind == N_VARIABLES && slot->items &&
            (slot->items->flags & F_GENERATOR)) {
          slot->items->annotation->type = input;
        }
      }
    }
  } else if (!n->text || strcmp(n->text, "#resume")) {
    child.yield_context = NULL;
    child.generator = NULL;
  }
  /* A generic callback is checked in its own parameter scope. Its inferred
   * result is compared with the contextual signature after instantiation. */
  child.expected_result =
      n->annotation ? t->result
      : !n->type_parameters && expected && expected->kind == ZX_FUNCTION
          ? expected->result
          : NULL;
  child.in_loop = 0;
  child.break_target = NULL;
  child.loop_breaks = child.loop_repeats = NULL;
  child.continue_target = NULL;
  child.returns =
      c->invocation && c->invocation->function == n ? &c->invocation->exits : NULL;
  child.in_async = !!(n->flags & F_ASYNC);
  child.may_wait = child.in_async ||
                   ((n->flags & F_GENERATOR) && (n->a->flags & F_ASYNC)) ||
                   (n->text && !strcmp(n->text, "#resume") && c->may_wait);
  if (child.in_async && child.expected_result &&
      child.expected_result->kind == TYPE_PROMISE) {
    child.expected_result = child.expected_result->element;
  }
  if ((n->flags & F_GENERATOR) && child.expected_result &&
      child.expected_result->kind == TYPE_UNION && child.yield_context &&
      !child.generator) {
    child.expected_result = child.yield_context;
  }
  /* A generator body returns the iterator object, so an Iterable annotation
   * expects the iterator its method produces. */
  if ((n->flags & F_GENERATOR) && child.expected_result &&
      child.expected_result->name &&
      (!strcmp(child.expected_result->name, "Iterable") ||
       !strcmp(child.expected_result->name, "AsyncIterable"))) {
    Type *iterator = check_property(c->frontend, child.expected_result,
                                    (n->a->flags & F_ASYNC) ? "[Symbol.asyncIterator]"
                                                            : "[Symbol.iterator]");
    if (iterator && iterator->result) {
      child.expected_result = iterator->result;
    }
  }
  if (n->a->kind == N_BLOCK) {
    int terminal = check_statement(&child, n->a);
    if (child.generator == &inferred && t->result && t->result->name &&
        !strcmp(t->result->name, "Generator")) {
      /* Compare the inferred generator at its binding, after all direct and
       * delegated yields have contributed their actual element types. */
      t->result = frontend_inferred_generator(
          c->frontend, inferred.item ? inferred.item : primitive(c, TYPE_NEVER),
          inferred.end ? inferred.end : primitive(c, ZX_VOID));
    }
    if (child.returns && !terminal) {
      check_record_exit(&child, child.returns);
    }
    if ((n->flags & F_GETTER) && !terminal && !child.result) {
      source_diagnostic(n->source, n->name_start,
                        "TS2378: A 'get' accessor must return a value.");
    }
    if (n->annotation && !terminal && child.expected_result &&
        (!child.in_async || t->result->kind == TYPE_PROMISE) &&
        !(n->flags & (F_GENERATOR | F_CLASS)) &&
        child.expected_result->kind != ZX_VOID &&
        child.expected_result->kind != TYPE_ANY &&
        ((!child.result && child.expected_result->kind == TYPE_UNKNOWN) ||
         !check_assignable(frontend_undefined(c->frontend), child.expected_result,
                           0))) {
      const char *message =
          child.expected_result->kind == TYPE_NEVER
              ? "TS2534: A function returning 'never' cannot have a reachable end "
                "point."
          : child.result
              ? "TS2366: Function lacks ending return statement and return type does "
                "not include 'undefined'."
              : "TS2355: A function whose declared type is neither 'undefined', "
                "'void', "
                "nor 'any' must return a value.";
      source_diagnostic(n->annotation->source, n->annotation->start, "%s", message);
    }
    if (!n->annotation) {
      t->result = child.result                            ? child.result
                  : terminal && frontend_never_returns(n) ? primitive(c, TYPE_NEVER)
                                                          : primitive(c, ZX_VOID);
      if (!terminal && child.result) {
        t->result =
            check_union(c->frontend, t->result, frontend_undefined(c->frontend));
      }
    }
  } else {
    Type *value = child.in_async
                      ? check_await_operand(&child, n->a, child.expected_result)
                      : check_expression(&child, n->a, child.expected_result);
    if (child.in_async) {
      value = frontend_awaited(c->frontend, value);
    }
    if (child.expected_result && child.expected_result->kind != ZX_VOID &&
        child.expected_result != child.context_only &&
        (n->annotation || inferred_arrow(n))) {
      Node body = arrow_result(n);
      require_type(&body, value, child.expected_result);
    }
    if (!n->annotation) {
      t->result = value;
    }
  }
  if (child.returns && n->a->kind != N_BLOCK) {
    check_record_exit(&child, child.returns);
  }
  /* A function that returns one written literal returns any value of its kind, unless a
   * literal is expected of it. Several literals stay a union of them, as in tsc. */
  if (!n->annotation && t->result->kind == TYPE_LITERAL &&
      !expects_literal(child.expected_result)) {
    t->result = frontend_widen(c->frontend, t->result);
  }
  if (n->flags & F_ASYNC) {
    if (n->annotation && t->result->kind != TYPE_PROMISE) {
      source_diagnostic(
          n->source, n->annotation->start,
          "TS1064: the return type of an async function must be Promise<T>");
    }
    if (!n->annotation) {
      t->result =
          frontend_promise(c->frontend, frontend_awaited(c->frontend, t->result));
    }
  }
  return t;
}

/* The result that a function declaration infers follows the flow of its body, which is
 * checked at the first use when that comes before the block is done. */
static void declared_function(Check *c, Node *name) {
  Symbol *s = name->symbol ? name->symbol : frontend_find(c->scope, name->text, 0);
  s = s ? frontend_resolve(s) : NULL;
  Node *n = s ? s->declaration : NULL;
  if (!n || n->kind != N_FUNCTION || n->annotation || n->c || n->type_parameters ||
      (n->flags & (F_CLASS | F_GENERATOR | F_CHECKED))) {
    return;
  }
  for (DeferredBlock *block = c->deferred; block; block = block->outer) {
    if (block->scope == s->scope) {
      check_expression(block->declarations, n, NULL);
      return;
    }
  }
}

static size_t argument_count(Node *list) {
  size_t count = 0;
  for (; list; list = list->next) {
    count++;
  }
  return count;
}

static Type *string_call(Check *c, Node *node, const char *name, size_t count) {
  Frontend *f = c->frontend;
  const ZxStringMethod *method = frontend_string_method(name);
  if (!method) {
    source_error(node->source, node->start, "unsupported string method %s", name);
  }
  if (count < method->required || count > method->maximum) {
    source_error(node->source, node->start, "TS2554: invalid argument count for %s",
                 name);
  }
  size_t i = 0;
  for (Node *arg = node->items; arg; arg = arg->next, i++) {
    int kind = i ? method->second : method->first;
    if (kind == ZX_REPLACEMENT) {
      Type *callback = primitive(c, ZX_FUNCTION);
      callback->arity = 3;
      callback->parameters = source_alloc(&f->arena, 3 * sizeof *callback->parameters);
      callback->parameters[0] = callback->parameters[2] = primitive(c, ZX_STRING);
      callback->parameters[1] = primitive(c, ZX_NUMBER);
      Type *pattern = node->items->type;
      if (pattern && pattern->name && !strcmp(pattern->name, "RegExp")) {
        /* Captured groups, offset, source and optionally named groups. */
        callback->arity = 2;
        callback->rest = 1;
        callback->parameters[1] = primitive(c, TYPE_ANY);
      }
      callback->result = primitive(c, ZX_STRING);
      Type *actual =
          check_expression(c, arg, arg->kind == N_FUNCTION ? callback : NULL);
      require_type(arg, actual,
                   actual->kind == ZX_FUNCTION ? callback : primitive(c, ZX_STRING));
      continue;
    }
    Type *expected;
    if (kind == ZX_PATTERN) {
      expected = check_union(f, primitive(c, ZX_STRING), frontend_regexp(f));
    } else if (i == 2 && !strcmp(name, "localeCompare")) {
      expected = primitive(c, ZX_OBJECT);
    } else if (kind == ZX_FONT_SIZE) {
      expected = check_union(f, primitive(c, ZX_STRING), primitive(c, ZX_NUMBER));
    } else if (kind == ZX_LOCALES) {
      expected = frontend_locales_argument(f);
    } else {
      expected = primitive(c, kind);
    }
    if (i >= method->required && method->maximum != SIZE_MAX) {
      expected = check_union(f, expected, frontend_undefined(f));
    }
    if ((arg->flags & F_SPREAD) && method->maximum == SIZE_MAX) {
      Type *items = primitive(c, ZX_ARRAY);
      items->element = expected;
      require_type(arg, check_expression(c, arg->a, items), items);
    } else {
      Type *actual = check_expression(c, arg, expected);
      if (!check_assignable(actual, expected, 0)) {
        source_diagnostic(
            arg->source, arg->start,
            "TS2345: Argument is not assignable to the string method parameter.");
      }
    }
  }
  return frontend_string_result(f, method);
}

/* An unannotated [] starts without element evidence. Store an independent
 * array per flow point, linked to the original literal. Reads snapshot its
 * elements, so an alias does not keep evolving with subsequent writes. */
static Type *array_flow(Check *c, Node *origin, Type *element) {
  Type *array = primitive(c, ZX_ARRAY);
  array->syntax = origin;
  array->element = element ? element : primitive(c, TYPE_NEVER);
  return array;
}

static void add_array_element(Check *c, Node *name, Type *element) {
  Node *origin = check_evolving_literal(name);
  Type *prior = origin ? check_known(c, name) : NULL;
  if (prior && prior->kind == ZX_ARRAY && prior->syntax == origin) {
    Type *items =
        check_union(c->frontend, prior->element, frontend_widen(c->frontend, element));
    check_assign(c, name, array_flow(c, origin, items));
  }
}

static Type *array_read(Check *c, Node *name, Type *flow, Type *declared) {
  Node *origin = check_evolving_literal(name);
  if (!origin || (flow && (flow->kind != ZX_ARRAY || flow->syntax != origin))) {
    return flow ? flow : declared;
  }
  if (c->array_target == name) {
    return declared;
  }
  int captured = 0;
  for (Scope *s = c->scope; s && s != name->symbol->scope; s = s->parent) {
    if (s->owner && s->owner->kind == N_FUNCTION) {
      captured = 1;
      break;
    }
  }
  if (!captured && !flow) {
    return declared;
  }
  if (captured || flow->element->kind == TYPE_NEVER) {
    Node *binding = name->symbol->declaration->a;
    source_diagnostic(binding->source, binding->start,
                      "TS7034: Variable '%s' implicitly has type 'any[]' in some "
                      "locations where its type cannot be determined.",
                      name->text);
    source_diagnostic(name->source, name->start,
                      "TS7005: Variable '%s' implicitly has an 'any[]' type.",
                      name->text);
    return declared;
  }
  Type *value = primitive(c, ZX_ARRAY);
  value->element = flow->element;
  return value;
}

static Type *array_call(Check *c, Node *n, Type *receiver, const ArrayMethod *method,
                        size_t count, Type *context) {
  Frontend *f = c->frontend;
  if (method->mutates && frontend_readonly_array(receiver)) {
    source_error(n->source, n->start, "TS2339: %s is unavailable on a readonly array",
                 method->name);
  }
  if (count < method->min || count > method->max) {
    source_error(n->source, n->start, "TS2554: invalid argument count for %s",
                 method->name);
  }
  Type *item = frontend_element(f, receiver);
  Type *mapped = NULL, *accumulator = item;
  int kind = method->arguments, invalid_item = 0;
  if (kind == ARRAY_REDUCER && n->a->annotation) {
    if (n->a->annotation->next || count != 2) {
      source_error(
          n->source, n->start,
          "TS2558: typed reduction needs one type argument and an initializer");
    }
    accumulator = frontend_type(f, c->scope, n->a->annotation);
    Node *initial = n->items->next;
    require_type(initial, check_expression(c, initial, accumulator), accumulator);
  } else if (kind == ARRAY_REDUCER && count == 2) {
    accumulator =
        frontend_widen(c->frontend, check_expression(c, n->items->next, NULL));
  }
  size_t i = 0;
  for (Node *arg = n->items; arg; arg = arg->next, i++) {
    if (kind == ARRAY_VISITOR || kind == ARRAY_REDUCER || kind == ARRAY_COMPARATOR) {
      Type *callback = primitive(c, ZX_FUNCTION);
      callback->arity = kind == ARRAY_REDUCER ? 4 : kind == ARRAY_COMPARATOR ? 2 : 3;
      callback->parameters =
          source_alloc(&f->arena, callback->arity * sizeof *callback->parameters);
      size_t start = 0;
      if (kind == ARRAY_REDUCER) {
        callback->parameters[start++] = accumulator;
      }
      callback->parameters[start++] = item;
      if (kind == ARRAY_COMPARATOR) {
        callback->parameters[start] = item;
        callback->result = primitive(c, ZX_NUMBER);
      } else {
        callback->parameters[start++] = primitive(c, ZX_NUMBER);
        callback->parameters[start] = receiver;
        callback->result =
            kind == ARRAY_REDUCER ? accumulator : primitive(c, TYPE_UNKNOWN);
      }
      Type *declared = NULL;
      if (method->result == ARRAY_MAPPED && !receiver->numeric_view) {
        if (n->a->annotation) {
          if (n->a->annotation->next) {
            source_error(n->source, n->start, "TS2558: map takes one type argument");
          }
          declared = frontend_type(f, c->scope, n->a->annotation);
          callback->result = declared;
        } else if (context && context->kind == ZX_ARRAY && context->element) {
          callback->result = context->element;
        }
      }
      /* Promise.all supplies the shape of each resolved element. The
       * callback can return it directly or inside a promise. Check the
       * actual result at the outer assignment after unwrapping. */
      Type *prior = c->context_only;
      int hint =
          context && context == prior && !declared && method->result == ARRAY_MAPPED;
      if (hint) {
        c->context_only = callback->result;
      }
      Type *fn = check_expression(c, arg, callback);
      c->context_only = prior;
      if (hint) {
        callback->result = primitive(c, TYPE_UNKNOWN);
      }
      if (kind == ARRAY_COMPARATOR && fn->kind == ZX_VOID) {
        break;
      }
      if (fn->kind == TYPE_ANY) {
        mapped = callback->result;
        break;
      }
      if (fn->kind != ZX_FUNCTION || !check_assignable(fn, callback, 0)) {
        source_error(arg->source, arg->start, "TS2345: incompatible callback for %s",
                     method->name);
      }
      mapped = declared ? declared : fn->result;
      if (receiver->numeric_view && method->result == ARRAY_MAPPED) {
        require_type(arg, mapped, item);
      }
      break;
    }
    if (kind == ARRAY_CONCAT) {
      Type *value = check_expression(c, arg, NULL);
      if (!check_assignable(value, item, 0)) {
        Type *element = frontend_element(f, value);
        if (!element || !check_assignable(element, item, 0)) {
          source_diagnostic(arg->source, arg->start,
                            "TS2769: No overload matches this call.");
        }
      }
    } else if (kind == ARRAY_ITEMS || (kind == ARRAY_SEARCH && i == 0) ||
               (kind == ARRAY_REPLACE && i == 1) || (kind == ARRAY_SPLICE && i >= 2)) {
      Type *element;
      if ((arg->flags & F_SPREAD) && (kind == ARRAY_ITEMS || kind == ARRAY_SPLICE)) {
        Type *spread = check_expression(c, arg->a, NULL);
        element = frontend_iteration_element(f, spread);
        if (!element) {
          source_error(arg->source, arg->start, "TS2488: spread requires an iterable");
        }
      } else {
        element = check_expression(c, arg, item);
      }
      if (kind == ARRAY_ITEMS && n->a->kind == N_GET) {
        add_array_element(c, n->a->a, element);
      }
      /* Report the first incompatible argument per call, then continue
       * checking the remaining expressions and subsequent statements. */
      if (!invalid_item && !accepts_array_item(element, receiver)) {
        source_diagnostic(
            arg->source, arg->start,
            "TS2345: argument is not assignable to the array element type");
        invalid_item = 1;
      }
    } else {
      Type *index = primitive(c, ZX_NUMBER);
      if (i >= method->min) {
        index = frontend_union(f, index, frontend_undefined(f));
      }
      require_type(arg, check_expression(c, arg, index), index);
    }
  }
  return frontend_array_result(f, method, receiver, mapped, accumulator, n->items);
}

static Type *check_numeric_source(Check *c, Node *arg, Type *source, Type *expected) {
  if (source->kind == TYPE_ANY) {
    return source;
  }
  Type *element = frontend_element(c->frontend, source);
  if (!element || !check_assignable(element, expected, 0)) {
    source_error(arg->source, arg->start,
                 "TS2345: incompatible typed array element type");
  }
  return element;
}

static Type *check_codec(Check *c, Node *n, Type *fn, size_t count) {
  if (count < fn->required || count > fn->arity) {
    source_error(n->source, n->start, "TS2554: invalid codec arguments");
  }
  size_t i = 0;
  for (Node *arg = n->items; arg; arg = arg->next, i++) {
    Type *target = fn->parameters[i];
    require_type(arg, check_expression(c, arg, target), target);
  }
  return fn->result;
}

static Type *view_constructor(Check *c, Node *n, int kind, int op) {
  Frontend *f = c->frontend;
  size_t count = argument_count(n->items);
  if ((op == ZX_TA_NEW) != !!(n->flags & F_CONSTRUCT)) {
    source_error(n->source, n->start, "TS2348: use new only with a constructor");
  }
  if (n->a->annotation) {
    source_error(n->source, n->start,
                 "TS2558: explicit constructor type arguments are unsupported");
  }
  Type *number = primitive(c, ZX_NUMBER);
  Type *item =
      kind == ZX_TA_BIG_I64 || kind == ZX_TA_BIG_U64 ? frontend_bigint(f) : number;
  Node *arg = n->items;
  if (op == ZX_TA_FROM_HEX || op == ZX_TA_FROM_BASE64) {
    Type *fn = frontend_byte_codec(
        f, n, op == ZX_TA_FROM_HEX ? "setFromHex" : "setFromBase64");
    check_codec(c, n, fn, count);
    return frontend_view_type(f, kind);
  }
  if (op == ZX_TA_IS_VIEW) {
    if (count != 1) {
      source_error(n->source, n->start, "TS2554: isView requires one argument");
    }
    check_expression(c, arg, NULL);
    return primitive(c, ZX_BOOLEAN);
  }
  if (op == ZX_TA_OF) {
    for (; arg; arg = arg->next) {
      require_type(arg, check_expression(c, arg, item), item);
    }
  } else if (op == ZX_TA_FROM) {
    if (count < 1 || count > 2) {
      source_error(n->source, n->start,
                   "TS2554: from requires a source and optional mapper");
    }
    Type *source = check_expression(c, arg, NULL);
    if (count == 1) {
      check_numeric_source(c, arg, source, item);
    } else {
      Type *element = frontend_from_element(f, source);
      if (!element) {
        source_error(arg->source, arg->start,
                     "TS2345: from requires an iterable or array-like source");
      }
      Type *callback = primitive(c, ZX_FUNCTION);
      callback->arity = 2;
      callback->parameters = source_alloc(&f->arena, 2 * sizeof *callback->parameters);
      callback->parameters[0] = element;
      callback->parameters[1] = number;
      callback->result = item;
      require_type(arg->next, check_expression(c, arg->next, callback), callback);
    }
  } else if (zx_buffer_kind(kind)) {
    if (!count || count > 2) {
      source_error(n->source, n->start,
                   "TS2554: expected byte length and optional buffer options");
    }
    require_type(arg, check_expression(c, arg, number), number);
    if (arg->next) {
      Type *options = frontend_buffer_options(f);
      require_type(arg->next, check_expression(c, arg->next, options), options);
    }
  } else if (kind == ZX_TA_DATA_VIEW && !arg) {
    source_error(n->source, n->start, "TS2554: DataView requires an ArrayBuffer");
  } else if (arg) {
    Type *first = check_expression(c, arg, NULL);
    /* Dynamic values are validated by the typed array runtime. */
    int dynamic = first->kind == TYPE_ANY;
    if (kind == ZX_TA_DATA_VIEW && !zx_buffer_kind(first->numeric_view) && !dynamic) {
      source_error(arg->source, arg->start, "TS2345: DataView requires an ArrayBuffer");
    }
    if (zx_buffer_kind(first->numeric_view) || dynamic) {
      if (count > 3) {
        source_error(n->source, n->start,
                     "TS2554: expected a buffer, byte offset and length");
      }
      for (arg = arg->next; arg; arg = arg->next) {
        Type *optional = frontend_union(f, number, frontend_undefined(f));
        require_type(arg, check_expression(c, arg, optional), optional);
      }
    } else {
      if (count != 1) {
        source_error(n->source, n->start, "TS2554: offsets require an ArrayBuffer");
      }
      if (frontend_kind(first) != ZX_NUMBER) {
        check_numeric_source(c, arg, first, item);
      }
    }
  }
  return frontend_backed_view(f, kind,
                              op == ZX_TA_NEW && n->items ? n->items->type : NULL);
}

static Type *view_method(Check *c, Node *n, Type *receiver, const char *name,
                         size_t count) {
  if (receiver->numeric_view == ZX_TA_U8) {
    Type *codec = frontend_byte_codec(c->frontend, n, name);
    if (codec) {
      return check_codec(c, n, codec, count);
    }
  }
  if (!strcmp(name, "subarray") || !strcmp(name, "valueOf")) {
    if (count > (!strcmp(name, "subarray") ? 2u : 0u)) {
      source_error(n->source, n->start, "TS2554: invalid argument count for %s", name);
    }
    for (Node *arg = n->items; arg; arg = arg->next) {
      Type *optional = frontend_union(c->frontend, primitive(c, ZX_NUMBER),
                                      frontend_undefined(c->frontend));
      require_type(arg, check_expression(c, arg, optional), optional);
    }
    return receiver;
  }
  if (!strcmp(name, "set")) {
    if (!count || count > 2) {
      source_error(n->source, n->start,
                   "TS2554: set requires a source and optional offset");
    }
    check_numeric_source(c, n->items, check_expression(c, n->items, NULL),
                         receiver->element);
    if (count == 2) {
      Node *offset = n->items->next;
      Type *optional = frontend_union(c->frontend, primitive(c, ZX_NUMBER),
                                      frontend_undefined(c->frontend));
      require_type(offset, check_expression(c, offset, optional), optional);
    }
    return primitive(c, ZX_VOID);
  }
  static const char *const dynamic[] = {"splice", "toSpliced", "pop",
                                        "shift",  "unshift",   "push",
                                        "flat",   "flatMap",   "concat"};
  for (size_t i = 0; i < sizeof dynamic / sizeof *dynamic; i++) {
    if (!strcmp(name, dynamic[i])) {
      source_error(n->source, n->start, "TS2339: %s is unavailable on typed arrays",
                   name);
    }
  }
  return NULL;
}

/* Await calls then on the operand itself. Each union alternative must
 * support that receiver through at least one of its overloads. */
static int invalid_then_receiver(Check *c, Node *site, Type *value) {
  Frontend *f = c->frontend;
  if (value->kind == TYPE_UNION) {
    return invalid_then_receiver(c, site, value->element) ||
           invalid_then_receiver(c, site, value->result);
  }
  if (value->kind != ZX_OBJECT && value->kind != ZX_FUNCTION) {
    return 0;
  }
  Type *then = check_property(f, value, "then");
  if (!then || then->kind != ZX_FUNCTION) {
    return 0;
  }
  /* Instantiate a generic receiver in the same scope as an ordinary
   * method call, including the enclosing class type arguments. */
  if (!then->next && then->receiver && !then->implicit_receiver && then->syntax &&
      then->syntax->type_parameters) {
    Node operand = {.kind = N_NAME,
                    .type = value,
                    .source = site->source,
                    .start = site->start,
                    .text = "this"};
    Node member = {.kind = N_GET,
                   .a = &operand,
                   .text = "then",
                   .source = site->source,
                   .start = site->start};
    Node call = {
        .kind = N_CALL, .a = &member, .source = site->source, .start = site->start};
    then = frontend_instantiate_call(f, c->scope, &call, then, NULL);
  }
  for (Type *fn = then; fn; fn = fn->next) {
    if (!fn->receiver || fn->implicit_receiver || fn->receiver->kind == ZX_VOID ||
        check_assignable(value, fn->receiver, 0)) {
      return 0;
    }
  }
  return 1;
}

/* An awaited expression may supply T directly or via a promise. Keep the
 * direct context for literals and give promise producers the wrapped type. */
Type *check_await_operand(Check *c, Node *n, Type *expected) {
  if (expected && n && n->kind == N_CALL) {
    int id = frontend_builtin(n->a);
    if (id == FRONTEND_PROMISE || id == FRONTEND_PROMISE_RESOLVE) {
      expected = frontend_promise(c->frontend, expected);
    }
  }
  if (expected && n && n->kind == N_CONDITIONAL) {
    expected =
        check_union(c->frontend, expected, frontend_promise(c->frontend, expected));
  }
  return check_expression(c, n, expected);
}

static Type *promise_call(Check *c, Node *n, int id, Type *expected) {
  Frontend *f = c->frontend;
  Node *arg = n->items, *type = n->a->annotation;
  if ((id == FRONTEND_PROMISE) != !!(n->flags & F_CONSTRUCT) || (type && type->next) ||
      (arg && arg->next) || (id == FRONTEND_PROMISE && !arg) ||
      (id == FRONTEND_PROMISE_WITH_RESOLVERS && arg)) {
    source_error(n->source, n->start, "TS2554: invalid promise invocation");
  }
  Type *element = type ? frontend_type(f, c->scope, type) : NULL;
  if (id == FRONTEND_PROMISE_WITH_RESOLVERS) {
    Type *promise = expected ? check_property(f, expected, "promise") : NULL;
    if (!element && promise && promise->kind == TYPE_PROMISE) {
      element = promise->element;
    }
    return frontend_resolvers(f, element ? element : primitive(c, TYPE_UNKNOWN));
  }
  if (expected && expected->kind == TYPE_UNION &&
      expected->result->kind == TYPE_PROMISE &&
      expected->result->element == expected->element && expected != c->context_only) {
    expected = expected->result;
  }
  if (id == FRONTEND_PROMISE) {
    if (!element && expected && expected->kind == TYPE_PROMISE) {
      element = expected->element;
    }
    if (!element) {
      element = primitive(c, TYPE_UNKNOWN);
    }
    Type *executor = frontend_promise_executor(f, element);
    require_type(arg, check_expression(c, arg, executor), executor);
  } else {
    Type *context = NULL;
    if (id == FRONTEND_PROMISE_RESOLVE) {
      context = element                                      ? element
                : expected && expected->kind == TYPE_PROMISE ? expected->element
                                                             : NULL;
    }
    Type *prior = c->context_only;
    if (id == FRONTEND_PROMISE_RESOLVE && !context && expected && expected == prior &&
        expected->kind == TYPE_UNION && expected->result->kind == TYPE_PROMISE) {
      context = c->context_only = expected->result->element;
    }
    Type *value = check_expression(c, arg, context);
    c->context_only = prior;
    if (id == FRONTEND_PROMISE_RESOLVE) {
      if (value->kind == TYPE_PROMISE) {
        value = value->element;
      }
      require_type(arg ? arg : n, value, element);
      if (!element) {
        element = frontend_widen(c->frontend, value);
      }
    } else if (!element) {
      element = primitive(c, TYPE_NEVER);
    }
  }
  return frontend_promise(f, element);
}

#include "collection_check.h"
#include "known_arguments.h"

static Type *array_factory(Check *c, Node *n, int id) {
  Frontend *f = c->frontend;
  Node *arg = n->items, *annotation = n->a->annotation;
  if (id != ZX_BUILTIN_ARRAY && (n->flags & F_CONSTRUCT)) {
    source_error(n->source, n->start, "TS2350: array factory is not a constructor");
  }
  Type *element = annotation ? frontend_type(f, c->scope, annotation) : NULL;
  if (annotation && annotation->next &&
      (id == ZX_BUILTIN_ARRAY_OF || !arg || !arg->next || annotation->next->next)) {
    source_error(n->source, n->start, "TS2558: invalid array factory type arguments");
  }
  if (id == ZX_BUILTIN_ARRAY && arg && !arg->next &&
      frontend_kind(check_expression(c, arg, NULL)) == ZX_NUMBER) {
    if (!element) {
      element = primitive(c, TYPE_ANY);
    }
  } else if (id == ZX_BUILTIN_ARRAY_OF || id == ZX_BUILTIN_ARRAY) {
    int invalid = 0;
    for (; arg; arg = arg->next) {
      Type *value = check_expression(c, arg, element);
      if (!element) {
        element = frontend_widen(c->frontend, value);
      } else if (!annotation &&
                 (value->kind == ZX_NULL || value->kind == ZX_VOID ||
                  element->kind == ZX_NULL || element->kind == ZX_VOID)) {
        element = check_union(f, element, frontend_widen(c->frontend, value));
      } else if (!invalid && !check_assignable(value, element, 0)) {
        source_diagnostic(
            arg->source, arg->start,
            "TS2345: Array element is not assignable to the inferred type.");
        invalid = 1;
      }
    }
  } else {
    if (!arg || (arg->next && arg->next->next)) {
      source_error(n->source, n->start,
                   "TS2554: Array.from requires a source and optional mapper");
    }
    Type *source = check_expression(c, arg, NULL);
    if (arg->kind == N_ARRAY && !arg->b && !arg->items && !annotation) {
      source->element = primitive(c, TYPE_NEVER);
    }
    Type *item = id == FRONTEND_ARRAY_FROM_ASYNC
                     ? frontend_async_iteration_element(f, source)
                     : NULL;
    if (!item) {
      item = frontend_from_element(f, source);
    }
    if (!item) {
      source_error(arg->source, arg->start,
                   "TS2769: expected an iterable or array-like source");
    }
    if (id == FRONTEND_ARRAY_FROM_ASYNC && item->kind == TYPE_PROMISE) {
      item = item->element;
    }
    require_type(arg, item, element);
    if (!element) {
      element = item;
    }
    if (arg->next) {
      Type *mapper = primitive(c, ZX_FUNCTION);
      mapper->arity = 2;
      mapper->parameters = source_alloc(&f->arena, 2 * sizeof *mapper->parameters);
      mapper->parameters[0] = element;
      mapper->parameters[1] = primitive(c, ZX_NUMBER);
      mapper->result = annotation && annotation->next
                           ? frontend_type(f, c->scope, annotation->next)
                           : primitive(c, TYPE_UNKNOWN);
      Type *fn = check_expression(c, arg->next, mapper);
      int any = fn->kind == TYPE_ANY;
      if (!any && (fn->kind != ZX_FUNCTION || !check_assignable(fn, mapper, 0))) {
        source_error(arg->next->source, arg->next->start,
                     "TS2345: incompatible Array.from mapper");
      }
      element = any || (annotation && annotation->next)
                    ? mapper->result
                    : frontend_widen(c->frontend, fn->result);
    }
  }
  Type *result = primitive(c, ZX_ARRAY);
  result->element = element ? element : primitive(c, TYPE_UNKNOWN);
  if (id == FRONTEND_ARRAY_FROM_ASYNC) {
    if (result->element->kind == TYPE_PROMISE) {
      result->element = result->element->element;
    }
    return frontend_promise(f, result);
  }
  return result;
}

static Type *check_part(Check *c, Node *n, Type *expected);

/* A fulfilled handler replaces the original value, a rejected handler
 * adds a possible recovery value, and finally preserves the original one. */
static Type *promise_reaction(Check *c, Node *n, Type *receiver, Type *context) {
  Frontend *f = c->frontend;
  const char *method = n->a->text;
  int then = !strcmp(method, "then"), cleanup = !strcmp(method, "finally");
  Type *result = receiver->element;
  n->a->type = check_property(f, receiver, method);
  for (Node *arg = n->items; arg; arg = arg->next) {
    int fulfilled = then && arg == n->items;
    Type *fn = primitive(c, ZX_FUNCTION);
    if (!cleanup) {
      fn->arity = fn->required = 1;
      fn->parameters = source_alloc(&f->arena, sizeof *fn->parameters);
      fn->parameters[0] = fulfilled ? receiver->element : primitive(c, TYPE_ANY);
    }
    /* The outer Promise supplies a return inference hint. A handler can
     * infer a different result, which is checked at the enclosing assignment. */
    Type *prior = c->context_only;
    Type *unknown = primitive(c, TYPE_UNKNOWN);
    fn->result = unknown;
    if (!cleanup && context && context->kind == TYPE_PROMISE) {
      fn->result = c->context_only = check_union(f, context->element, context);
    }
    Type *handler = check_expression(c, arg, fn);
    c->context_only = prior;
    fn->result = unknown;
    Type *present = strip_nullish(f, handler);
    if (!present) {
      continue;
    }
    require_type(arg, present, fn);
    if (cleanup) {
      continue;
    }
    Type *returned = present->kind == ZX_FUNCTION && present->result
                         ? frontend_awaited(f, present->result)
                         : primitive(c, TYPE_ANY);
    if (fulfilled && (check_assignable(frontend_undefined(f), handler, 0) ||
                      check_assignable(primitive(c, ZX_NULL), handler, 0))) {
      returned = check_union(f, returned, receiver->element);
    }
    result = fulfilled ? returned : check_union(f, result, returned);
  }
  return frontend_promise_type(f, result, receiver->name != NULL);
}

static int check_nongeneric_arguments(Node *node, Type *callee) {
  Node *target = node->a;
  if (callee->kind == ZX_FUNCTION && !callee->next &&
      (!callee->syntax || !callee->syntax->type_parameters) && target->annotation &&
      (target->kind == N_NAME || target->kind == N_GET || target->kind == N_INDEX)) {
    source_diagnostic(node->source, target->annotation->start,
                      "TS2558: Expected 0 type arguments, but got %zu.",
                      argument_count(target->annotation));
    return 1;
  }
  return 0;
}

/* An invalid target still evaluates its arguments. A spread marker is a
 * list entry and only its operand is an expression. */
static Type *check_invalid_call(Check *c, Node *call) {
  for (Node *arg = call->items; arg; arg = arg->next) {
    check_expression(c, arg->flags & F_SPREAD ? arg->a : arg, NULL);
  }
  return primitive(c, TYPE_ANY);
}

/* An immediate call supplies positional context. Expand fixed tuples without
 * changing the call tree or evaluating the arguments during checking. */
static Type *invocation_context(Check *c, Node *fn, Node *arguments) {
  if (fn->type_parameters || (fn->flags & (F_CLASS | F_GENERATOR)) ||
      !(fn->flags & (F_ARROW | F_ORDINARY_FUNCTION))) {
    return NULL;
  }
  Node *first = fn->items;
  if (first && first->a->kind == N_NAME && !strcmp(first->a->text, "this")) {
    first = first->next;
  }
  int infer = 0;
  for (Node *p = first; p; p = p->next) {
    if (!p->annotation && !p->b) {
      infer = 1;
    }
  }
  if (!infer) {
    return NULL;
  }
  Type *context = primitive(c, ZX_FUNCTION);
  context->arity = argument_count(first);
  context->parameters =
      source_alloc(&c->frontend->arena, context->arity * sizeof *context->parameters);
  context->syntax = fn;
  Node *arg = arguments, *slot = NULL;
  size_t i = 0;
  for (Node *p = first; p; p = p->next, i++) {
    Type *value = NULL;
    int infer_param = !p->annotation && !p->b;
    Node *tuple = (p->flags & F_REST) && infer_param
                      ? source_node(p->source, N_TYPE_TUPLE, p->start)
                      : NULL;
    Node **tail = tuple ? &tuple->items : NULL;
    while (slot || arg) {
      if (!slot && (arg->flags & F_SPREAD)) {
        Type *spread = frontend_infer(c->frontend, c->scope, arg->a);
        if (spread->syntax && spread->syntax->kind == N_TYPE_PARAMETER &&
            spread->element) {
          spread = spread->element;
        }
        if (spread->syntax && spread->syntax->kind == N_TYPE_TUPLE) {
          slot = spread->syntax->items;
        } else if (spread->kind == ZX_ARRAY && !arg->next) {
          slot = source_node(arg->source, N_TYPE_TUPLE_ITEM, arg->start);
          slot->flags = F_REST;
          slot->type = spread->element;
        } else {
          return NULL;
        }
        arg = arg->next;
        continue;
      }
      int repeat = slot && slot->kind == N_TYPE_TUPLE_ITEM && (slot->flags & F_REST);
      if (infer_param) {
        Type *actual = slot ? slot->type : frontend_infer(c->frontend, c->scope, arg);
        value = frontend_widen(c->frontend, actual);
        if (tuple) {
          *tail = source_node(p->source, slot ? slot->kind : N_TYPE_NAME, p->start);
          if (slot && slot->kind == N_TYPE_TUPLE_ITEM) {
            (*tail)->flags = slot->flags & (F_OPTIONAL | F_REST);
          }
          (*tail)->type = value;
          tail = &(*tail)->next;
        }
      }
      if (slot) {
        if (!repeat || tuple) {
          slot = slot->next;
        }
      } else {
        arg = arg->next;
      }
      if (!tuple) {
        break;
      }
    }
    if (tuple) {
      value = frontend_type(c->frontend, c->scope, tuple);
    } else if (!value) {
      value = frontend_undefined(c->frontend);
    }
    if (p->flags & F_OPTIONAL) {
      value = check_union(c->frontend, value, frontend_undefined(c->frontend));
    }
    context->parameters[i] = value;
  }
  return context;
}

static Type *parameter_context(Check *, Type *);

/* An independently typed callback is compared as one argument. Contextual
 * expression bodies can instead report a specific return-value mismatch. */
static Type *callback_context(Check *c, Node *arg, Type *target) {
  if (arg->kind != N_FUNCTION || arg->annotation || !target ||
      target->kind != ZX_FUNCTION || target == arg->type || target->syntax == arg ||
      (target->result && target->result->kind == ZX_FUNCTION)) {
    return target;
  }
  int typed = arg->items != NULL;
  for (Node *p = arg->items; p; p = p->next) {
    if (!p->annotation) {
      typed = 0;
    }
  }
  /* Preserve literal returns as in expression-bodied callbacks. Methods on
   * returned objects also need context across an undefined branch. */
  if (arg->a->kind == N_BLOCK) {
    Type *result = strip_nullish(c->frontend, target->result);
    if (result && (result->kind == ZX_OBJECT || expects_literal(result))) {
      return target;
    }
  }
  if (typed ||
      (target->next && target->next->result && target->result &&
       !check_assignable(target->next->result, target->result, 0)) ||
      arg->a->kind == N_BLOCK) {
    return parameter_context(c, target);
  }
  if (arg->a->kind == N_NAME && arg->a->symbol && target->result &&
      target->result->kind != ZX_FUNCTION) {
    Type *returned = frontend_symbol_type(c->frontend, arg->a->symbol);
    if (returned && returned->kind == ZX_FUNCTION) {
      return parameter_context(c, target);
    }
  }
  return target;
}

/* A const initialized by Symbol() or Symbol.for() can name one property.
 * An explicit `symbol` annotation widens the key to a symbol index. */
static int unique_symbol_key(Node *key) {
  Node *decl = key->kind == N_NAME && key->symbol ? key->symbol->declaration : NULL;
  if (!decl || !(decl->flags & F_CONST)) {
    return 0;
  }
  if (decl->annotation) {
    return decl->annotation->kind == N_TYPE_NAME &&
           !strcmp(decl->annotation->text, "unique symbol");
  }
  if (!decl->b || decl->b->kind != N_CALL) {
    return 0;
  }
  int id = frontend_builtin(decl->b->a);
  return id == ZX_BUILTIN_SYMBOL || id == ZX_BUILTIN_SYMBOL_FOR;
}

static Type *call(Check *, Node *, Type *);

/* An argument of TYPE for checking a signature. It is never compiled. */
static Node *typed_argument(Node *spread, Type *type) {
  Node *cast = source_node(spread->source, N_CAST, spread->start);
  cast->text = "as";
  cast->annotation = source_node(spread->source, N_TYPE_NAME, spread->start);
  cast->annotation->type = type;
  cast->a = source_node(spread->source, N_CAST, spread->start);
  cast->a->text = "as";
  cast->a->annotation = source_node(spread->source, N_TYPE_NAME, spread->start);
  cast->a->annotation->type = type;
  cast->a->a = source_node(spread->source, N_NULL, spread->start);
  cast->a->type = type;
  return cast;
}

/* Only a literal at the call site contributes fixed positions. A variable
 * initialized with an array can change length before the call. */
static int fixed_array_argument(Node *value) {
  if (value->kind != N_ARRAY || value->b) {
    return 0;
  }
  for (Node *item = value->items; item; item = item->next) {
    if ((item->flags & F_SPREAD) || !item->type) {
      return 0;
    }
  }
  return 1;
}

/* Whether a list of any length can stand for the arguments from POSITION on: they
 * are optional or belong to a rest parameter. */
static int takes_open_spread(int id, const ZxStringMethod *text,
                             const ArrayMethod *list, size_t position) {
  if (text) {
    return position >= text->required && position < text->maximum;
  }
  if (list) {
    return position >= list->min && position < list->max;
  }
  if (!position &&
      (id == ZX_BUILTIN_STRING || id == ZX_BUILTIN_NUMBER || id == ZX_BUILTIN_BOOLEAN ||
       (ZX_ERROR_CONSTRUCTOR(id) && id != ZX_BUILTIN_AGGREGATE_ERROR &&
        id != ZX_BUILTIN_SUPPRESSED_ERROR))) {
    return 1;
  }
  return id == ZX_BUILTIN_ARRAY || id == ZX_BUILTIN_ARRAY_OF ||
         id == ZX_BUILTIN_FROM_CHAR_CODE || id == ZX_BUILTIN_FROM_CODE_POINT ||
         ((id == ZX_BUILTIN_OBJECT_ASSIGN || id == ZX_BUILTIN_STRING_RAW) && position);
}

/* Built-in signatures count and check single arguments. Gives them one for each
 * item of a spread tuple or literal and one for a list of any length. Returns
 * whether N was such a call, with its type in RESULT. */
static int call_with_spread(Check *c, Node *n, Type *context, Type **result) {
  int id = frontend_builtin(n->a), spreads = 0;
  for (Node *a = n->items; a; a = a->next) {
    spreads |= !!(a->flags & F_SPREAD);
  }
  if (!spreads || id == ZX_BUILTIN_MINIMUM || id == ZX_BUILTIN_MAXIMUM ||
      id == ZX_BUILTIN_HYPOT) {
    return 0;
  }
  Frontend *f = c->frontend;
  const ZxStringMethod *text = NULL;
  const ArrayMethod *list = NULL;
  int operation;
  if (id < 0 && !frontend_view_call(n->a, &operation)) {
    Type *owner = n->a->kind == N_GET ? frontend_infer(f, c->scope, n->a->a) : NULL;
    if (!owner || frontend_declared_method(f, c->scope, owner, n->a->text)) {
      return 0;
    }
    text =
        frontend_kind(owner) == ZX_STRING ? frontend_string_method(n->a->text) : NULL;
    list = frontend_kind(owner) == ZX_ARRAY ? frontend_array_method(n->a->text) : NULL;
    if ((!text || text->maximum == SIZE_MAX) &&
        (!list || list->arguments == ARRAY_ITEMS)) {
      return 0;
    }
  }
  Node *arguments = n->items, *first = NULL, **tail = &first;
  size_t count = argument_count(arguments), position = 0, i = 0;
  int refused = 0;
  Node **originals = source_alloc(n->source->arena, count * sizeof *originals);
  for (Node *a = arguments; a; a = a->next) {
    originals[i++] = a;
  }
  for (i = 0; i < count; i++) {
    Node *a = originals[i];
    if (!(a->flags & F_SPREAD)) {
      *tail = a;
      tail = &a->next;
      position++;
      continue;
    }
    Type *type = check_expression(c, a->a, NULL), *item = NULL;
    Node *literal = frontend_reference(a->a);
    Node *tuple =
        type->syntax && type->syntax->kind == N_TYPE_TUPLE ? type->syntax->items : NULL;
    int fixed = tuple != NULL || (type->syntax && type->syntax->kind == N_TYPE_TUPLE);
    if (!fixed && fixed_array_argument(literal)) {
      fixed = 1;
      tuple = literal->items;
    }
    for (; tuple; tuple = tuple->next) {
      if (tuple->kind == N_TYPE_TUPLE_ITEM && (tuple->flags & F_REST)) {
        fixed = 0;
        item = tuple->type;
        break;
      }
      *tail = typed_argument(a, frontend_widen(c->frontend, tuple->type));
      tail = &(*tail)->next;
      position++;
    }
    if (fixed) {
      continue;
    }
    item = item ? item : frontend_iteration_element(f, type);
    if (!item) {
      source_error(a->source, a->start, "TS2488: spread requires an iterable");
    }
    if (!takes_open_spread(id, text, list, position)) {
      source_diagnostic(a->source, a->start,
                        "TS2556: A spread argument must either have a tuple type or be "
                        "passed to a rest parameter.");
      refused = 1;
      break;
    }
    *tail = typed_argument(a, item);
    tail = &(*tail)->next;
    position++;
  }
  if (!refused) {
    *tail = NULL;
    n->items = first;
    *result = call(c, n, context);
    n->items = arguments;
  }
  for (i = 0; i < count; i++) {
    originals[i]->next = i + 1 < count ? originals[i + 1] : NULL;
  }
  if (refused) {
    *result = check_invalid_call(c, n);
  }
  return 1;
}

/* Standard method and accessor functions can be replaced by another
 * callable or left in place by returning void. Check this independently
 * of whether the decorator accepts the supplied arguments. */
static int invalid_method_replacement(Type *result) {
  if (!result || (result->syntax && result->syntax->kind == N_TYPE_PARAMETER)) {
    return 0;
  }
  if (result->kind == TYPE_UNION) {
    return invalid_method_replacement(result->element) ||
           invalid_method_replacement(result->result);
  }
  return result->kind != TYPE_ANY && result->kind != TYPE_NEVER &&
         result->kind != ZX_VOID && result->kind != ZX_FUNCTION;
}

/* The generated apply call passes two arguments to the decorator: the
 * member value and a context object. Check the captured callable before
 * Object.apply erases the signature. Overloads may accept different arities. */
static void check_member_decorator(Check *c, Node *call) {
  Type *type = frontend_infer(c->frontend, c->scope, call->items);
  if (type->kind != ZX_FUNCTION) {
    return;
  }
  const char *kind = call->text;
  int takes_value = 0, matched = 0;
  Type *selected = type;
  for (Type *sig = type; sig; sig = sig->next) {
    if (!sig->arity && !sig->rest) {
      continue;
    }
    takes_value = 1;
    if (sig->required > 2 || (sig->arity >= 2 && !sig->rest &&
                              primitive_instance_operand(sig->parameters[1]))) {
      continue;
    }
    if (!strcmp(kind, "field") && sig->arity && !sig->rest &&
        !(sig->syntax && sig->syntax->type_parameters) &&
        !check_assignable(frontend_undefined(c->frontend), sig->parameters[0], 0)) {
      continue;
    }
    selected = sig;
    matched = 1;
    break;
  }
  if (!takes_value) {
    source_diagnostic(call->source, call->name_start,
                      "TS1329: This function accepts too few arguments to be used as a "
                      "decorator. Did you mean to call it first?");
    return;
  }
  const char *code =
      !strcmp(kind, "field") || !strcmp(kind, "accessor") ? "TS1240" : "TS1241";
  if (!matched) {
    source_diagnostic(
        call->source, selected->required > 2 ? call->name_start : call->start,
        "%s: Unable to resolve signature of %s decorator when called as an expression.",
        code, kind);
  }
  if (strcmp(kind, "field") && strcmp(kind, "accessor") &&
      invalid_method_replacement(selected->result)) {
    source_diagnostic(call->source, call->start,
                      "TS1270: Decorator function return type is not assignable to the "
                      "original member or void.");
  }
}

static Node *declared_rest(Type *fn) {
  Node *decl = fn->syntax;
  if (!decl || (decl->kind != N_FUNCTION && decl->kind != N_TYPE_FUNCTION)) {
    return NULL;
  }
  Node *rest = decl->items;
  while (rest && rest->next) {
    rest = rest->next;
  }
  return rest && (rest->flags & F_REST) ? rest->annotation : NULL;
}

/* The instantiated signature no longer carries its declaration. Check
 * the original list annotation to distinguish ...T from ...T[]. */
static int forwards_rest_list(Type *target, Type *fn, Type *spread, size_t index) {
  if (!fn->rest || index + 1 != fn->arity || !spread->syntax ||
      spread->syntax->kind != N_TYPE_PARAMETER) {
    return 0;
  }
  Node *list = declared_rest(target);
  return list && list->type && list->type->syntax &&
         list->type->syntax->kind == N_TYPE_PARAMETER;
}

/* Fixed tuple spreads contribute multiple slots to the same argument list. */
static Type *call_parameter_at(Type *fn, size_t i, size_t count) {
  if (fn->rest_tail && fn->rest_tail < fn->arity && i < count) {
    size_t rest = fn->arity - fn->rest_tail - 1;
    if (i >= rest) {
      i = count - i <= fn->rest_tail ? fn->arity - (count - i) : rest;
    }
  }
  return i < fn->arity ? fn->parameters[i]
         : fn->rest    ? fn->parameters[fn->arity - 1]
                       : NULL;
}

enum { INSTANCE_ARGUMENT = 1, INSTANCE_RECEIVER = 2, INSTANCE_RESULT = 4 };

/* `value instanceof rhs` calls rhs[Symbol.hasInstance](value). Resolve
 * overloads on the already checked operands. Each union arm must accept
 * that call, but a failing operand gets only one diagnostic. */
static unsigned instance_errors(Check *c, Node *n, Type *value, Type *rhs) {
  if (rhs->kind == TYPE_UNION) {
    unsigned left = instance_errors(c, n, value, rhs->element);
    return left | instance_errors(c, n, value, rhs->result);
  }
  if (rhs->syntax && rhs->syntax->kind == N_TYPE_PARAMETER && rhs->element) {
    return instance_errors(c, n, value, rhs->element);
  }
  if (!check_declared_member(rhs, "[Symbol.hasInstance]")) {
    return 0;
  }
  Type *fn = check_property(c->frontend, rhs, "[Symbol.hasInstance]");
  if (!fn || fn->kind != ZX_FUNCTION) {
    return 0;
  }
  if (fn->next || (fn->syntax && fn->syntax->type_parameters)) {
    Node member = {.kind = N_GET,
                   .source = n->source,
                   .start = n->name_start,
                   .a = n->b,
                   .text = "[Symbol.hasInstance]",
                   .type = fn};
    Node argument = *n->a;
    argument.type = value;
    argument.next = NULL;
    Node call = {.kind = N_CALL,
                 .source = n->source,
                 .start = n->start,
                 .a = &member,
                 .items = &argument};
    fn = frontend_instantiate_call(c->frontend, c->scope, &call, fn, NULL);
    if (!fn || fn->kind != ZX_FUNCTION) {
      return 0;
    }
  }
  size_t required = fn->required;
  while (required > 1 && required <= fn->arity &&
         check_accepts_void(fn->parameters[required - 1])) {
    required--;
  }
  unsigned errors = 0;
  if (fn->receiver && !fn->implicit_receiver &&
      !check_assignable(rhs, fn->receiver, 0)) {
    errors |= INSTANCE_RECEIVER;
  } else if (!fn->arity || required > 1 ||
             !check_assignable(value, call_parameter_at(fn, 0, 1), 0)) {
    errors |= INSTANCE_ARGUMENT;
  }
  Type boolean = {.kind = ZX_BOOLEAN};
  if (fn->result && !check_assignable(fn->result, &boolean, 0)) {
    errors |= INSTANCE_RESULT;
  }
  return errors;
}

/* Whether ARG is a callback without parameter types whose result can decide a type
 * parameter of the function TARGET. The parameters of a generic callback <S>(x: S) => T
 * have types of its own, which the result of the call cannot name. */
static int infers_from_callback(const Node *call, const Type *target, const Node *arg,
                                const Type *expected) {
  if (call->a->annotation || arg->kind != N_FUNCTION || arg->annotation ||
      arg->type_parameters || target->kind != ZX_FUNCTION ||
      !(target->next || (target->syntax && target->syntax->type_parameters)) ||
      !expected || expected->kind != ZX_FUNCTION ||
      (expected->syntax && expected->syntax->type_parameters)) {
    return 0;
  }
  for (const Node *p = arg->items; p; p = p->next) {
    if (!p->annotation && !p->b) {
      return 1;
    }
  }
  return 0;
}

static Type *call(Check *c, Node *n, Type *context) {
  if (n->flags & F_MEMBER_DECORATOR) {
    check_member_decorator(c, n);
  }
  if (frontend_asset_require(c->frontend, c->scope, n)) {
    return n->type;
  }
  Type *spread_result = NULL;
  if (call_with_spread(c, n, context, &spread_result)) {
    return spread_result;
  }
  if (n->a->kind == N_NAME && (n->a->flags & F_INVALID_SUPER)) {
    return check_invalid_call(c, n);
  }
  if (n->d && n->d->kind == N_TYPE_NAME && n->items && n->items->kind == N_FUNCTION) {
    for (Node *implementation = n->d; implementation;
         implementation = implementation->next) {
      frontend_type(c->frontend, n->items->scope, implementation);
    }
  }
  int op;
  int view = frontend_view_call(n->a, &op);
  if (view) {
    return view_constructor(c, n, view, op);
  }
  if (frontend_clone_call(n)) {
    size_t count = argument_count(n->items);
    if (!count || count > 2 || (n->flags & F_CONSTRUCT)) {
      source_error(n->source, n->start,
                   "TS2554: structuredClone takes a value and options");
    }
    /* The copy has the type of its source, or the one it was asked for. */
    Type *wanted = n->a->annotation
                       ? frontend_type(c->frontend, c->scope, n->a->annotation)
                       : NULL;
    Type *source = check_expression(c, n->items, wanted ? wanted : context);
    if (wanted) {
      require_type(n->items, source, wanted);
    }
    if (n->items->next) {
      check_expression(c, n->items->next, NULL);
    }
    return wanted ? wanted : frontend_widen(c->frontend, source);
  }
  int id = frontend_builtin(n->a);
  if ((id >= ZX_BUILTIN_MAP && id <= ZX_BUILTIN_FINALIZATION_REGISTRY) ||
      id == FRONTEND_MAP_GROUP_BY || id == FRONTEND_OBJECT_GROUP_BY) {
    return collection_call(c, n, id, context);
  }
  if (id == FRONTEND_PROXY || id == FRONTEND_REVOCABLE) {
    if (!!(n->flags & F_CONSTRUCT) != (id == FRONTEND_PROXY) ||
        argument_count(n->items) != 2) {
      source_error(n->source, n->start, "TS2554: expected a proxy target and handler");
    }
    Type *target = check_expression(c, n->items, NULL);
    require_type(n->items, target, primitive(c, TYPE_NON_PRIMITIVE));
    Type *handler = frontend_proxy_handler(c->frontend, target);
    Node *arg = n->items->next;
    require_type(arg, check_expression(c, arg, handler), handler);
    n->type = NULL;
    return frontend_infer(c->frontend, c->scope, n);
  }
  if (id == FRONTEND_ITERATOR_FROM || id == ZX_BUILTIN_ITERATOR_OPEN) {
    if (!n->items || n->items->next || (n->flags & F_CONSTRUCT)) {
      source_error(n->source, n->start, "TS2554: Iterator.from requires one source");
    }
    Type *source = check_expression(c, n->items, NULL);
    Type *element = frontend_from_element(c->frontend, source);
    if (!element) {
      source_error(n->source, n->start, "TS2345: expected an iterator or iterable");
    }
    return frontend_iterator(c->frontend, frontend_widen(c->frontend, element));
  }
  if (id == ZX_BUILTIN_ARRAY_FROM || id == ZX_BUILTIN_ARRAY_OF ||
      id == ZX_BUILTIN_ARRAY || id == FRONTEND_ARRAY_FROM_ASYNC) {
    return array_factory(c, n, id);
  }
  if (id >= FRONTEND_PROMISE && id <= FRONTEND_PROMISE_WITH_RESOLVERS) {
    return promise_call(c, n, id, context);
  }
  if (id == FRONTEND_DISPOSABLE_STACK || id == FRONTEND_ASYNC_DISPOSABLE_STACK) {
    if (!(n->flags & F_CONSTRUCT)) {
      source_error(n->source, n->start, "TS2348: stack constructor requires new");
    }
    if (n->items || n->a->annotation) {
      source_error(n->source, n->start, "TS2554: expected no constructor arguments");
    }
    return frontend_disposable(c->frontend, id == FRONTEND_ASYNC_DISPOSABLE_STACK, 1);
  }
  if (id == FRONTEND_REGEXP || id == FRONTEND_REGEXP_ESCAPE) {
    int escape = id == FRONTEND_REGEXP_ESCAPE;
    size_t count = argument_count(n->items);
    if (n->a->annotation ||
        (escape ? count != 1 || (n->flags & F_CONSTRUCT) : count > 2)) {
      source_error(n->source, n->start, "TS2554: invalid RegExp arguments");
    }
    Type *text = primitive(c, ZX_STRING);
    for (Node *a = n->items; a; a = a->next) {
      Type *expected =
          escape ? text
                 : check_union(c->frontend,
                               a == n->items ? check_union(c->frontend, text,
                                                           frontend_regexp(c->frontend))
                                             : text,
                               frontend_undefined(c->frontend));
      require_type(a, check_expression(c, a, expected), expected);
    }
    return escape ? text : frontend_regexp(c->frontend);
  }
  if ((n->flags & F_CONSTRUCT) &&
      (id == ZX_BUILTIN_BIGINT || id == ZX_BUILTIN_SYMBOL)) {
    source_diagnostic(n->source, n->start,
                      "TS7009: A new expression whose target lacks a construct "
                      "signature implicitly has an 'any' type.");
    return check_invalid_call(c, n);
  }
  if (id >= ZX_BUILTIN_BIGINT && id <= ZX_BUILTIN_BIGINT_AS_UINT_N) {
    if ((n->flags & F_CONSTRUCT) || n->a->annotation ||
        argument_count(n->items) != (id == ZX_BUILTIN_BIGINT ? 1u : 2u)) {
      source_error(n->source, n->start, "TS2554: invalid BigInt invocation");
    }
    Type *first = check_expression(c, n->items, NULL);
    if (id == ZX_BUILTIN_BIGINT) {
      int kind = frontend_kind(first);
      if (kind != ZX_NUMBER && kind != ZX_STRING && kind != ZX_BOOLEAN &&
          kind != TYPE_BIGINT && first->kind != TYPE_BIGINT &&
          first->kind != TYPE_ANY) {
        source_error(n->source, n->start, "TS2345: invalid BigInt conversion");
      }
    } else {
      require_type(n->items, first, primitive(c, ZX_NUMBER));
      require_type(n->items->next, check_expression(c, n->items->next, NULL),
                   frontend_bigint(c->frontend));
    }
    return frontend_bigint(c->frontend);
  }
  if (id >= FRONTEND_DATE && id <= FRONTEND_DATE_UTC) {
    size_t count = argument_count(n->items);
    if (n->a->annotation) {
      for (Node *arg = n->a->annotation; arg; arg = arg->next) {
        frontend_type(c->frontend, c->scope, arg);
      }
      source_diagnostic(n->source, n->a->annotation->start,
                        "TS2558: Expected 0 type arguments, but got %zu.",
                        argument_count(n->a->annotation));
    }
    if (count > 7 || (id != FRONTEND_DATE && (n->flags & F_CONSTRUCT)) ||
        (id == FRONTEND_DATE_PARSE && count != 1) ||
        (id == FRONTEND_DATE_UTC && !count) ||
        (id == FRONTEND_DATE && !(n->flags & F_CONSTRUCT) && count)) {
      source_error(n->source, n->start, "TS2554: invalid Date invocation");
    }
    for (Node *arg = n->items; arg; arg = arg->next) {
      Type *value = check_expression(c, arg, NULL);
      if (id == FRONTEND_DATE && count == 1 &&
          (frontend_kind(value) == ZX_STRING ||
           (value->name && !strcmp(value->name, "Date")))) {
        continue;
      }
      require_type(arg, value,
                   primitive(c, id == FRONTEND_DATE_PARSE ? ZX_STRING : ZX_NUMBER));
    }
    return frontend_infer(c->frontend, c->scope, n);
  }
  if (id >= FRONTEND_PROMISE_ALL && id <= FRONTEND_PROMISE_TRY) {
    Node *arg = n->items;
    if (!arg || (n->flags & F_CONSTRUCT) || (id != FRONTEND_PROMISE_TRY && arg->next)) {
      source_error(n->source, n->start, "TS2554: invalid Promise invocation");
    }
    Type *input = NULL;
    if (id == FRONTEND_PROMISE_ALL && context && arg->kind == N_CALL) {
      Type *result = context->kind == TYPE_PROMISE ? context->element : context;
      if (result && result->kind == ZX_ARRAY && result->element &&
          result->element->syntax && result->element->syntax->kind == N_TYPE_TUPLE) {
        input = result;
      }
    }
    Type *prior = c->context_only;
    if (input) {
      c->context_only = input;
    }
    Type *source = check_expression(c, arg, input);
    c->context_only = prior;
    if (id == FRONTEND_PROMISE_TRY) {
      size_t count = argument_count(arg->next);
      if (source->kind != ZX_FUNCTION || count < source->required ||
          (!source->rest && count > source->arity)) {
        source_error(n->source, n->start, "TS2554: invalid Promise.try arguments");
      }
      size_t i = 0;
      for (Node *p = arg->next; p; p = p->next, i++) {
        Type *parameter = source->parameters[i < source->arity ? i : source->arity - 1];
        require_type(p, check_expression(c, p, parameter), parameter);
      }
    } else if (!frontend_from_element(c->frontend, source)) {
      source_error(n->source, n->start, "TS2345: expected an iterable");
    }
    n->type = NULL;
    return frontend_infer(c->frontend, c->scope, n);
  }
  if (ZX_ERROR_CONSTRUCTOR(id)) {
    size_t required = id == ZX_BUILTIN_AGGREGATE_ERROR    ? 1
                      : id == ZX_BUILTIN_SUPPRESSED_ERROR ? 2
                                                          : 0;
    size_t count = argument_count(n->items);
    if (n->a->annotation || count < required ||
        count > required + (id == ZX_BUILTIN_SUPPRESSED_ERROR ? 1 : 2)) {
      source_error(n->source, n->start, "TS2554: invalid error constructor arguments");
    }
    size_t index = 0;
    for (Node *arg = n->items; arg; arg = arg->next, index++) {
      if (index < required) {
        Type *value = check_expression(c, arg, NULL);
        if (id == ZX_BUILTIN_AGGREGATE_ERROR && value->kind != TYPE_ANY &&
            !frontend_from_element(c->frontend, value)) {
          source_error(arg->source, arg->start,
                       "TS2345: expected an iterable of errors");
        }
      } else {
        Type *target = index == required ? primitive(c, ZX_STRING)
                                         : frontend_error_options(c->frontend);
        Type *actual = check_expression(c, arg, target);
        require_type(
            arg, actual,
            frontend_union(c->frontend, target, frontend_undefined(c->frontend)));
      }
    }
    return frontend_infer(c->frontend, c->scope, n);
  }
  if (id == ZX_BUILTIN_WELL_KNOWN_SYMBOL) {
    source_error(n->source, n->start, "TS2349: symbol is not callable");
  }
  if (id == ZX_BUILTIN_DOM_PARSER) {
    if (!(n->flags & F_CONSTRUCT) || n->items || n->a->annotation) {
      source_error(n->source, n->start, "DOMParser requires new and no arguments");
    }
    return frontend_infer(c->frontend, c->scope, n);
  }
  size_t target_diagnostics = n->source->arena->diagnostic_count;
  Type *target = NULL;
  if ((n->flags & F_CONSTRUCT) && id != ZX_BUILTIN_OBJECT && id != ZX_BUILTIN_NUMBER &&
      id != ZX_BUILTIN_BOOLEAN && id != ZX_BUILTIN_STRING) {
    target = check_expression(c, n->a, NULL);
    if (target->kind == TYPE_UNION) {
      target = frontend_call_signatures(c->frontend, n, target);
    }
    Type *callee = target;
    if (callee->kind == TYPE_UNKNOWN && !callee->syntax && !n->declaring_class) {
      present_operand(c, n->a, n->a->start, callee);
      return check_invalid_call(c, n);
    }
    if (n->declaring_class && callee->kind == TYPE_ANY && n->a->symbol) {
      Node *binding = n->a->symbol->declaration;
      if (binding && binding->kind == N_BIND && binding->b) {
        callee = declared_read(c, binding->b, callee);
      }
    }
    Type *bound = signature_bound(callee);
    if (bound && bound != callee && bound->constructor) {
      callee = bound;
    }
    if (!callee->constructor && callee->kind != TYPE_ANY) {
      if (n->declaring_class) {
        source_diagnostic(n->source, n->a->start,
                          "TS2507: Type is not a constructor function type.");
      } else if (callee->kind == ZX_FUNCTION) {
        check_nongeneric_arguments(n, callee);
        source_diagnostic(n->source, n->start,
                          "TS7009: A new expression whose target lacks a construct "
                          "signature implicitly has an 'any' type.");
      } else {
        source_diagnostic(n->source, n->name_start ? n->name_start : n->a->start,
                          "TS2351: This expression is not constructable.");
      }
      return check_invalid_call(c, n);
    }
    if (n->declaring_class && callee->result && callee->result->syntax &&
        (callee->result->syntax->flags & F_CLASS) &&
        (callee->result->syntax->flags & F_PRIVATE) &&
        !constructor_accessible(c, callee->result->syntax)) {
      source_diagnostic(n->source, n->a->start,
                        "TS2675: Cannot extend a class with a private constructor.");
    }
    if (n->declaring_class && n->declaring_class->c &&
        (n->declaring_class->c->flags & F_FORWARD_CONSTRUCTOR) && callee->constructor &&
        callee->result) {
      /* The caller has already supplied the original constructor arguments. */
      check_expression(c, n->items->a, NULL);
      return callee->result;
    }
  }
  Frontend *f = c->frontend;
  if (id >= 0) {
    size_t count = argument_count(n->items), min = 0, max = SIZE_MAX;
    switch (id) {
    case ZX_BUILTIN_STRING_RAW:
      min = 1;
      break;
    case ZX_BUILTIN_ENCODE_URI:
    case ZX_BUILTIN_ENCODE_COMPONENT:
    case ZX_BUILTIN_DECODE_URI:
    case ZX_BUILTIN_DECODE_COMPONENT:
      min = max = 1;
      break;
    case ZX_BUILTIN_SIGNAL:
    case ZX_BUILTIN_STRING:
    case ZX_BUILTIN_BOOLEAN:
    case ZX_BUILTIN_NUMBER:
    case ZX_BUILTIN_IS_FINITE:
    case ZX_BUILTIN_IS_INTEGER:
    case ZX_BUILTIN_IS_NAN:
    case ZX_BUILTIN_IS_SAFE_INTEGER:
    case ZX_BUILTIN_PARSE_FLOAT:
    case ZX_BUILTIN_IS_ARRAY:
    case ZX_BUILTIN_OBJECT_KEYS:
    case ZX_BUILTIN_BOUNDS:
    case ZX_BUILTIN_SYMBOL:
      max = 1;
      break;
    case ZX_BUILTIN_SYMBOL_FOR:
    case FRONTEND_SYMBOL_KEY_FOR:
    case ZX_BUILTIN_OBJECT:
      max = 1;
      break;
    case ZX_BUILTIN_OBJECT_CREATE:
      min = 1;
      max = 2;
      break;
    case ZX_BUILTIN_OBJECT_DEFINE:
    case ZX_BUILTIN_CALL_THIS:
    case ZX_BUILTIN_CONSTRUCT:
      min = max = 3;
      break;
    case ZX_BUILTIN_OBJECT_DESCRIPTOR:
    case FRONTEND_OBJECT_DEFINE_MANY:
    case ZX_BUILTIN_OBJECT_SET_PROTOTYPE:
      min = max = 2;
      break;
    case FRONTEND_OBJECT_DESCRIPTORS:
    case ZX_BUILTIN_OBJECT_FREEZE:
    case FRONTEND_OBJECT_SEAL:
    case ZX_BUILTIN_OBJECT_PREVENT:
    case ZX_BUILTIN_OBJECT_EXTENSIBLE:
    case FRONTEND_OBJECT_FROZEN:
    case FRONTEND_OBJECT_SEALED:
      min = max = 1;
      break;
    case ZX_BUILTIN_OBJECT_ASSIGN:
      min = 1;
      break;
    case FRONTEND_IS:
    case FRONTEND_HAS_OWN:
      min = max = 2;
      break;
    case ZX_BUILTIN_OBJECT_VALUES:
    case FRONTEND_OBJECT_NAMES:
    case ZX_BUILTIN_OBJECT_ENTRIES:
    case FRONTEND_FROM_ENTRIES:
    case FRONTEND_OBJECT_SYMBOLS:
    case ZX_BUILTIN_IS_ERROR:
    case ZX_BUILTIN_GET_PROTOTYPE_OF:
    case ZX_BUILTIN_PARSE_HTML_UNSAFE:
    case ZX_BUILTIN_QUERY_SELECTOR:
    case ZX_BUILTIN_ELEMENT_BY_ID:
    case ZX_BUILTIN_COUNT:
    case ZX_BUILTIN_NATIVE_BINDING:
      min = max = 1;
      break;
    case ZX_BUILTIN_RANDOM:
    case ZX_BUILTIN_TODAY:
    case ZX_BUILTIN_NOW:
    case ZX_BUILTIN_RANDOM_ID:
    case ZX_BUILTIN_VIEWPORT:
    case ZX_BUILTIN_DROPPED:
    case ZX_BUILTIN_MONITOR_BOUNDS:
    case ZX_BUILTIN_REQUEST_CLOSE:
    case ZX_BUILTIN_CLOSE:
      min = max = 0;
      break;
    case ZX_BUILTIN_READ_DATA:
    case ZX_BUILTIN_WRITE_DATA:
      min = max = 3;
      break;
    case ZX_BUILTIN_PARSE_INT:
      min = 1;
      max = 2;
      break;
    case ZX_BUILTIN_WINDOW_BOUNDS:
      min = max = 4;
      break;
    case ZX_BUILTIN_LOCAL_TIME:
      min = max = 1;
      break;
    }
    unsigned inputs = zx_fixed_numeric_arity(id);
    if (inputs) {
      min = max = inputs;
    }
    if (id == ZX_BUILTIN_FOCUS) {
      min = 1;
      max = 2;
    }
    if (count < min || count > max) {
      source_error(n->source, n->start, "TS2554: invalid argument count");
    }
    size_t index = 0;
    for (Node *a = n->items; a; a = a->next, index++) {
      Type *expected = NULL;
      if (inputs || id == ZX_BUILTIN_MINIMUM || id == ZX_BUILTIN_MAXIMUM ||
          id == ZX_BUILTIN_HYPOT || id == ZX_BUILTIN_FROM_CHAR_CODE ||
          id == ZX_BUILTIN_FROM_CODE_POINT || id == ZX_BUILTIN_LOCAL_TIME ||
          id == ZX_BUILTIN_WINDOW_BOUNDS) {
        expected = primitive(c, ZX_NUMBER);
      }
      if (id == ZX_BUILTIN_ENCODE_URI || id == ZX_BUILTIN_DECODE_COMPONENT ||
          id == ZX_BUILTIN_DECODE_URI) {
        expected = primitive(c, ZX_STRING);
      }
      if (id == ZX_BUILTIN_ENCODE_COMPONENT) {
        expected = check_union(
            f, primitive(c, ZX_STRING),
            check_union(f, primitive(c, ZX_NUMBER), primitive(c, ZX_BOOLEAN)));
      }
      if (id == ZX_BUILTIN_SYMBOL) {
        expected = check_union(
            f, check_union(f, primitive(c, ZX_STRING), primitive(c, ZX_NUMBER)),
            frontend_undefined(f));
      }
      if (id == FRONTEND_SYMBOL_KEY_FOR) {
        expected = primitive(c, TYPE_SYMBOL);
      }
      if (id == ZX_BUILTIN_SYMBOL_FOR || id == ZX_BUILTIN_BOUNDS ||
          id == ZX_BUILTIN_FOCUS || id == ZX_BUILTIN_PARSE_HTML_UNSAFE ||
          id == ZX_BUILTIN_QUERY_SELECTOR || id == ZX_BUILTIN_ELEMENT_BY_ID ||
          id == ZX_BUILTIN_COUNT || id == ZX_BUILTIN_NATIVE_BINDING ||
          (id == ZX_BUILTIN_READ_DATA && index < 2) ||
          (id == ZX_BUILTIN_WRITE_DATA && index < 2)) {
        expected = primitive(c, ZX_STRING);
      }
      if (id == ZX_BUILTIN_PARSE_INT || id == ZX_BUILTIN_PARSE_FLOAT) {
        expected = index
                       ? check_union(f, primitive(c, ZX_NUMBER), frontend_undefined(f))
                       : primitive(c, ZX_STRING);
      }
      if (id == ZX_BUILTIN_FOCUS && index == 1) {
        expected = primitive(c, ZX_NUMBER);
      }
      if ((a->flags & F_SPREAD) &&
          (id == ZX_BUILTIN_MINIMUM || id == ZX_BUILTIN_MAXIMUM ||
           id == ZX_BUILTIN_HYPOT)) {
        Type *sequence = check_expression(c, a->a, NULL);
        Type *item = frontend_iteration_element(f, sequence);
        if (!item) {
          source_error(a->source, a->start, "TS2488: spread requires an iterable");
        }
        require_type(a, item, expected);
        continue;
      }
      Type *hint = expected;
      if (id == FRONTEND_FROM_ENTRIES) {
        Type *item = context && context->kind == ZX_OBJECT ? context->element : NULL;
        hint = a->kind == N_CALL ? entry_context(c, a, 1, NULL, item) : NULL;
      }
      Type *value =
          index == 1 && (n->flags & F_LITERAL_DESCRIPTOR) && (n->flags & F_METHOD_NAME)
              ? check_member_name(c, a, hint)
              : check_expression(c, a, hint);
      if (index == 1 && (n->flags & F_LITERAL_DESCRIPTOR) &&
          !frontend_property_key(value)) {
        source_diagnostic(n->source, n->name_start,
                          "TS2464: invalid computed property key");
      }
      if (id == ZX_BUILTIN_OBJECT_ASSIGN && !index) {
        /* The one-to-three-source overloads accept any non-nullish target.
         * The variadic signature requires a non-primitive object. */
        int generic = count >= 2 && count <= 4;
        Node empty = {.kind = N_TYPE_OBJECT};
        Type bound = {.kind = generic ? ZX_OBJECT : TYPE_NON_PRIMITIVE,
                      .syntax = generic ? &empty : NULL};
        if (!check_assignable(value, &bound, 0)) {
          source_diagnostic(a->source, a->start,
                            generic ? "TS2769: No overload matches this call."
                                    : "TS2345: expected an object target");
        }
      }
      if (id == ZX_BUILTIN_STRING_RAW && !index && value->kind != TYPE_ANY) {
        Type *raw = check_property(f, value, "raw");
        if (!raw || !check_property(f, raw, "length")) {
          source_error(a->source, a->start, "TS2345: expected array-like raw strings");
        }
      }
      if (id == ZX_BUILTIN_CONSTRUCT && index < 2 && value->kind != TYPE_ANY &&
          (index ? value->kind != ZX_ARRAY : !value->constructor)) {
        source_error(a->source, a->start,
                     "TS2345: expected a constructor and argument list");
      }
      require_type(a, value, expected);
    }
    n->type = NULL;
    Type *value = frontend_infer(f, c->scope, n);
    /* Object literal accessors are lowered to defineProperty calls. Preserve
     * the inferred field on the result without mutating the receiver type. */
    if (id == ZX_BUILTIN_OBJECT_DEFINE && (n->flags & F_LITERAL_DESCRIPTOR) &&
        value->kind == ZX_OBJECT) {
      Node *key = n->items->next;
      const char *name = frontend_symbol_key(f, key);
      if (name || (key->type && key->type->kind == TYPE_SYMBOL)) {
        Type *descriptor = key->next->type;
        Type *field = check_property(f, descriptor, "value");
        Type *getter = check_property(f, descriptor, "get");
        Type *setter = check_property(f, descriptor, "set");
        if (getter && getter->kind == ZX_FUNCTION) {
          field = getter->result;
        } else if (setter && setter->kind == ZX_FUNCTION && setter->arity) {
          field = setter->parameters[0];
        }
        if (field) {
          Type *result = primitive(c, ZX_OBJECT);
          *result = *value;
          if (name || unique_symbol_key(key)) {
            Symbol *member = source_alloc(&f->arena, sizeof *member);
            if (!name) {
              size_t length = strlen(key->text) + sizeof "[]";
              char *display = source_alloc(&f->arena, length);
              snprintf(display, length, "[%s]", key->text);
              name = display;
              member->declaration = source_node(key->source, N_PROPERTY, n->name_start);
              member->declaration->d = key;
            }
            member->name = name;
            member->type = field;
            member->accessor = getter || setter;
            member->next = result->properties;
            result->properties = member;
          } else {
            result->symbol_index = check_union(f, result->symbol_index, field);
          }
          value = result;
        }
      }
    }
    if (id == ZX_BUILTIN_SIGNAL && !n->a->annotation) {
      for (Symbol *p = value->properties; p; p = p->next) {
        p->type = frontend_widen(c->frontend, p->type);
      }
    }
    if (id == ZX_BUILTIN_SIGNAL && n->a->annotation) {
      Type *arg = frontend_type(f, c->scope, n->a->annotation);
      require_type(n->items, n->items->type, arg);
      for (Symbol *p = value->properties; p; p = p->next) {
        if (!strcmp(p->name, "value")) {
          p->type = arg;
        }
      }
    }
    return value;
  }
  /* A literal bracket call uses the library signature, but unlike a
   * named push/unshift it is a read of the array's current element type. */
  if (n->a->kind == N_INDEX && n->a->b->kind == N_STRING &&
      (frontend_string_method(n->a->b->text) || frontend_array_method(n->a->b->text))) {
    Type *receiver = check_part(c, n->a->a, NULL);
    const ArrayMethod *method = frontend_array_method(n->a->b->text);
    if (method && frontend_kind(receiver) == ZX_ARRAY && !receiver->numeric_view &&
        !frontend_declared_method(f, c->scope, receiver, method->name)) {
      narrow_optional_chain(c, n->a);
      Type *result =
          array_call(c, n, receiver, method, argument_count(n->items), context);
      n->a->kind = N_GET;
      n->a->text = method->name;
      n->a->name_start = n->a->b->start;
      n->a->b = NULL;
      n->a->type = primitive(c, ZX_FUNCTION);
      n->a->type->result = result;
      return result;
    }
    if (frontend_kind(receiver) == ZX_STRING && frontend_string_method(n->a->b->text)) {
      narrow_optional_chain(c, n->a);
      Type *result = string_call(c, n, n->a->b->text, argument_count(n->items));
      n->a->type = primitive(c, ZX_FUNCTION);
      n->a->type->result = result;
      return result;
    }
  }
  Type *checked = NULL;
  if (n->a->kind == N_GET) {
    Node *member = n->a;
    Node *saved = c->array_target;
    int grows = !strcmp(member->text, "push") || !strcmp(member->text, "unshift");
    if (grows) {
      c->array_target = member->a;
    }
    Type *receiver = check_part(c, member->a, NULL);
    c->array_target = saved;
    checked = grows ? NULL : receiver;
    if (member->flags & F_OPTIONAL) {
      receiver = strip_nullish(f, receiver);
    } else if (nullish_parts(receiver)) {
      receiver = present_operand(c, member->a, member->start, receiver);
    }
    if (!receiver) {
      return check_invalid_call(c, n);
    }
    Type *bound = signature_bound(receiver);
    int kind = frontend_kind(receiver);
    if (frontend_kind(bound) == ZX_STRING || frontend_kind(bound) == ZX_NUMBER) {
      kind = frontend_kind(bound);
    }
    const char *method = member->text;
    if (receiver->kind == TYPE_PROMISE && !member->annotation &&
        (!strcmp(method, "then") ||
         (!receiver->name &&
          (!strcmp(method, "catch") || !strcmp(method, "finally")))) &&
        argument_count(n->items) <= (!strcmp(method, "then") ? 2u : 1u)) {
      return promise_reaction(c, n, receiver, context);
    }
    if (frontend_stack_type(receiver) >= 0 &&
        (!strcmp(method, "use") || !strcmp(method, "adopt"))) {
      int adopt = !strcmp(method, "adopt");
      if (argument_count(n->items) != (size_t)(adopt + 1)) {
        source_error(n->source, n->start, "TS2554: incorrect resource argument count");
      }
      Type *signature = check_property(f, receiver, method);
      int registration =
          (n->flags & F_USING_INITIALIZER) && !frontend_javascript_source(n->source);
      Type *item = check_expression(c, n->items, registration ? context : NULL);
      if (adopt) {
        Type *fn = primitive(c, ZX_FUNCTION);
        fn->arity = fn->required = 1;
        fn->parameters = source_alloc(&f->arena, sizeof *fn->parameters);
        fn->parameters[0] = frontend_widen(c->frontend, item);
        fn->result = signature->parameters[1]->result;
        Node *cleanup = n->items->next;
        require_type(cleanup, check_expression(c, cleanup, fn), fn);
      } else if (registration && !check_assignable(item, signature->parameters[0], 0)) {
        const char *message =
            frontend_stack_type(receiver)
                ? "TS2851: 'await using' requires an async or synchronous disposable, "
                  "null or undefined."
            : item->kind == ZX_OBJECT && !item->disposal[0]
                ? "TS2741: Property '[Symbol.dispose]' is missing in the initializer."
                : "TS2850: 'using' requires a disposable, null or undefined.";
        source_diagnostic(n->source, n->items->start, "%s", message);
      } else {
        require_type(n->items, item, signature->parameters[0]);
      }
      member->type = signature;
      return item;
    }
    if (receiver->name && !strcmp(receiver->name, "ArrayIterator") &&
        !strcmp(method, "reduce") && n->items && n->items->next &&
        !n->items->next->next) {
      Type *accumulator =
          frontend_widen(c->frontend, check_expression(c, n->items->next, NULL));
      Type *callback = primitive(c, ZX_FUNCTION);
      callback->arity = callback->required = 3;
      callback->parameters = source_alloc(&f->arena, 3 * sizeof *callback->parameters);
      callback->result = callback->parameters[0] = accumulator;
      callback->parameters[1] = receiver->result;
      callback->parameters[2] = primitive(c, ZX_NUMBER);
      require_type(n->items, check_expression(c, n->items, callback), callback);
      return accumulator;
    }
    if (receiver->name && !strcmp(receiver->name, "ArrayIterator") &&
        (!strcmp(method, "map") || !strcmp(method, "flatMap"))) {
      if (!n->items || n->items->next) {
        source_error(n->source, n->start, "TS2554: expected one iterator callback");
      }
      Type *callback = check_property(f, receiver, method)->parameters[0];
      Type *actual = check_expression(c, n->items, callback);
      require_type(n->items, actual, callback);
      Type *item = actual->kind == TYPE_ANY ? actual : actual->result;
      if (!strcmp(method, "flatMap")) {
        Type *element = frontend_from_element(f, item);
        if (!element || frontend_kind(item) == ZX_STRING) {
          source_error(n->source, n->start,
                       "TS2345: expected an iterator or iterable object");
        }
        item = element;
      }
      return frontend_iterator(f, frontend_widen(c->frontend, item));
    }
    if ((kind == ZX_ARRAY || (kind == ZX_STRING && frontend_string_method(method)) ||
         (kind == ZX_NUMBER && !strcmp(method, "toLocaleString"))) &&
        !frontend_declared_method(f, c->scope, receiver, method)) {
      narrow_optional_chain(c, member);
      size_t count = argument_count(n->items);
      Type *value = NULL;
      const ArrayMethod *signature =
          kind == ZX_ARRAY ? frontend_array_method(method) : NULL;
      if (receiver->numeric_view) {
        value = view_method(c, n, receiver, method, count);
      }
      if (value) {
        member->type = primitive(c, ZX_FUNCTION);
        member->type->result = value;
        return value;
      }
      if ((kind == ZX_ARRAY || kind == ZX_NUMBER) &&
          !strcmp(method, "toLocaleString")) {
        if (count > 2) {
          source_error(n->source, n->start,
                       "TS2554: toLocaleString accepts a locale and options");
        }
        if (count) {
          Type *locales = frontend_locales_argument(f);
          require_type(n->items, check_expression(c, n->items, locales), locales);
        }
        if (count == 2) {
          Node usage = {.text = "Intl.NumberFormatOptions",
                        .source = n->source,
                        .start = n->start};
          Type *format = frontend_library_type(f, c->scope, &usage);
          Type *options = check_union(f, format, frontend_undefined(f));
          require_type(n->items->next, check_expression(c, n->items->next, options),
                       options);
        }
        value = primitive(c, ZX_STRING);
      } else if (signature) {
        value = array_call(c, n, receiver, signature, count, context);
      } else if (kind == ZX_ARRAY && !strcmp(method, "join")) {
        if (count > 1) {
          source_error(n->source, n->start, "join accepts one optional separator");
        }
        if (count) {
          Type *separator = primitive(c, TYPE_UNION);
          separator->element = primitive(c, ZX_STRING);
          separator->result = primitive(c, ZX_VOID);
          require_type(n->items, check_expression(c, n->items, separator), separator);
        }
        value = primitive(c, ZX_STRING);
      } else if (!strcmp(method, "toString")) {
        if (count) {
          source_error(n->source, n->start, "unsupported arguments for toString");
        }
        value = primitive(c, ZX_STRING);
      } else if (kind == ZX_STRING) {
        value = string_call(c, n, method, count);
      } else {
        source_error(n->source, n->start, "unsupported method %s", method);
      }
      member->type = primitive(c, ZX_FUNCTION);
      member->type->result = value;
      return value;
    }
  }
  Node *last_checked = NULL;
  if (!target) {
    Type *callee = NULL;
    if (context && n->a->kind == N_FUNCTION && (n->a->flags & F_GENERATOR)) {
      /* The result of an immediately invoked generator provides the type
       * of its yielded values, without inventing parameter types. */
      callee = primitive(c, ZX_FUNCTION);
      callee->result = context;
    } else if (n->a->kind == N_FUNCTION && !(n->flags & F_CONSTRUCT)) {
      callee = invocation_context(c, n->a, n->items);
    }
    Invocation *outer = c->invocation;
    Invocation invocation = {
        .function = (n->flags & F_CONSTRUCT) ? NULL : check_invoked_function(n->a),
        .exits = {.collect = 1, .entry = c->flow}};
    if (invocation.function) {
      /* Named expressions have a synthetic wrapper. Context belongs to the
       * inner declaration, which receives the arguments of the outer call. */
      if (invocation.function != n->a) {
        invocation.context = invocation_context(c, invocation.function, n->items);
      }
      /* Arguments execute before the body. Check through the last assignment
       * whose prefix needs no parameter context, preserving source order. */
      for (Node *arg = n->items; arg; arg = arg->next) {
        if ((arg->flags & F_SPREAD) || arg->kind == N_FUNCTION ||
            arg->kind == N_ARRAY || arg->kind == N_OBJECT ||
            arg->kind == N_CONDITIONAL) {
          break;
        }
        if (arg->kind == N_BINARY && !strcmp(arg->text, "=")) {
          last_checked = arg;
        }
      }
      for (Node *arg = n->items; last_checked && arg != last_checked->next;
           arg = arg->next) {
        check_expression(c, arg, NULL);
      }
      invocation.exits.entry = c->flow;
      c->invocation = &invocation;
    }
    /* A chain of calls would otherwise check its first receiver twice for each call. */
    c->receiver = checked ? n->a->a : NULL;
    c->receiver_type = checked;
    target = check_part(c, n->a, callee);
    c->receiver = NULL;
    c->invocation = outer;
    if (invocation.exits.reached) {
      c->flow = invocation.exits.flow;
    }
  }
  /* Retain the type parameters for inference even after an unassigned
   * callee was diagnosed. The inferred result may be unknown. */
  if ((n->a->flags & F_UNASSIGNED_READ) && !(n->flags & F_CONSTRUCT)) {
    Type *signature = declared_read(c, n->a, target);
    if (signature->kind == ZX_FUNCTION && !signature->next && signature->syntax &&
        signature->syntax->type_parameters) {
      target = signature;
    }
  }
  /* Instantiate only the callable branch. The chain boundary contributes
   * undefined to the result after inference, never to the signature. */
  if (n->flags & F_OPTIONAL) {
    target = strip_nullish(f, target);
    if (!target) {
      target = primitive(c, TYPE_NEVER);
    }
    narrow_optional_chain(c, n);
  }
  unsigned parts = n->flags & F_CONSTRUCT ? 0 : nullish_parts(target);
  if (parts) {
    source_diagnostic(
        n->source, n->start,
        parts == 1   ? "TS2721: Cannot invoke an object which is possibly 'null'."
        : parts == 2 ? "TS2722: Cannot invoke an object which is possibly 'undefined'."
                     : "TS2723: Cannot invoke an object which is possibly 'null' or "
                       "'undefined'.");
    target = strip_nullish(f, target);
    if (!target) {
      for (Node *arg = n->a->annotation; arg; arg = arg->next) {
        frontend_type(f, c->scope, arg);
      }
      return check_invalid_call(c, n);
    }
  }
  /* Instantiation errors recover with any. Only a genuinely untyped target
   * rejects explicit type arguments here. */
  if (n->a->annotation &&
      (n->a->kind == N_NAME || n->a->kind == N_GET || n->a->kind == N_INDEX)) {
    Type *declared = declared_read(c, n->a, target);
    if (n->declaring_class && declared->kind == TYPE_ANY) {
      /* The heritage query checked these arguments at class definition. */
      return check_invalid_call(c, n);
    }
    if (declared->kind == TYPE_ANY ||
        (declared->kind == ZX_FUNCTION && declared->name &&
         !strcmp(declared->name, "Function"))) {
      if (n->source->arena->diagnostic_count == target_diagnostics) {
        source_diagnostic(
            n->source, n->start,
            "TS2347: Untyped function calls may not accept type arguments.");
      }
      for (Node *arg = n->a->annotation; arg; arg = arg->next) {
        frontend_type(f, c->scope, arg);
      }
    } else if (check_nongeneric_arguments(n, target)) {
      return check_invalid_call(c, n);
    }
  }
  /* Resolve fixed tuple spreads before selecting an overload. A spread
   * expression remains a single evaluation in the lowered call. */
  target = frontend_call_signatures(f, n, target);
  int checked_spreads = target->kind == ZX_FUNCTION && target->next;
  if (checked_spreads) {
    for (Node *arg = n->items; arg; arg = arg->next) {
      if (arg->flags & F_SPREAD) {
        check_expression(c, arg->a, NULL);
      }
    }
  }
  if (context && check_optional_descent(n)) {
    context = check_without(f, context, ZX_VOID);
  }
  /* Generic inference runs before the argument walk. An uninitialized
   * variable without a declared type reads as undefined in its own execution.
   * Only consult bare names here, leaving expressions and writes in order. */
  if (!n->a->annotation && target->kind == ZX_FUNCTION &&
      (target->next || (target->syntax && target->syntax->type_parameters))) {
    for (Node *arg = n->items; arg; arg = arg->next) {
      Symbol *symbol = arg->kind == N_NAME ? arg->symbol : NULL;
      Node *decl = symbol ? symbol->declaration : NULL;
      if (!decl || decl->kind != N_BIND || decl->b || decl->annotation ||
          !check_tracks_assignment(decl) || check_assigned(c, arg)) {
        continue;
      }
      for (Scope *scope = c->scope; scope; scope = scope->parent) {
        if (scope == symbol->scope) {
          check_expression(c, arg, NULL);
          break;
        }
        if (scope == c->execution) {
          break;
        }
      }
    }
  }
  if (target->kind == ZX_FUNCTION &&
      (target->next || (target->syntax && target->syntax->type_parameters))) {
    settle_arguments(c, n->items);
  }
  /* A conditional passed directly to a type variable can depend on a
   * predicate in its test. Check it once, in order, before inference. */
  if (!last_checked && !n->a->annotation && target->kind == ZX_FUNCTION &&
      !target->next && target->syntax && target->syntax->type_parameters && n->items &&
      n->items->kind == N_CONDITIONAL && n->items->a->kind == N_CALL && target->arity &&
      target->parameters[0] && target->parameters[0]->syntax &&
      target->parameters[0]->syntax->kind == N_TYPE_PARAMETER) {
    last_checked = n->items;
    check_expression(c, last_checked, NULL);
  }
  Type *fn = frontend_instantiate_call(f, c->scope, n, target, context);
  if (n->a->kind == N_GET && n->a->a->type) {
    Type *overload = frontend_atomic_overload(f, c->scope, n, n->a->a->type);
    if (overload) {
      fn = overload;
    }
  }
  if ((n->flags & F_CONSTRUCT) && fn->syntax && fn->syntax->kind == N_TYPE_PARAMETER) {
    Type *bound = signature_bound(fn);
    if (bound && bound->constructor) {
      fn = bound;
    }
  }
  if ((n->flags & F_CONSTRUCT) && n->name_start && fn->constructor && fn->result) {
    check_constructor_access(c, n, fn->result->syntax);
  }
  if ((n->flags & F_CONSTRUCT) && n->name_start && fn->abstract_constructor) {
    source_diagnostic(n->source, n->start,
                      "TS2511: Cannot create an instance of an abstract class.");
    return check_invalid_call(c, n);
  }
  if (fn->constructor && !fn->callable_constructor && !(n->flags & F_CONSTRUCT)) {
    source_diagnostic(n->source, n->start,
                      (n->flags & F_DECORATOR)
                          ? "TS1238: A class decorator must be callable without 'new'."
                      : n->items && n->items->kind == N_ARRAY && n->items->b
                          ? "TS2349: Template tag is not callable."
                          : "TS2348: class constructor requires new");
    return check_invalid_call(c, n);
  }
  if (fn->kind == TYPE_ANY) {
    for (Node *a = n->items; a; a = a->next) {
      check_expression(c, a->flags & F_SPREAD ? a->a : a,
                       a->kind == N_FUNCTION || a->kind == N_OBJECT ? fn : NULL);
    }
    if (n->flags & F_CLASS) {
      Type *constructor = primitive(c, ZX_FUNCTION);
      constructor->constructor = 1;
      constructor->result = fn;
      if (n->items->next) {
        constructor->properties = n->items->next->type->properties;
      }
      return constructor;
    }
    return fn;
  }
  if (fn->kind != ZX_FUNCTION) {
    Node *member = NULL;
    if (n->a->kind == N_GET && n->a->a->type) {
      for (Symbol *p = n->a->a->type->properties; p; p = p->next) {
        if (!strcmp(p->name, n->a->text)) {
          member = p->declaration;
          break;
        }
      }
    }
    if (member && member->c && member->b) {
      source_diagnostic(n->source, n->a->name_start,
                        "TS6234: This expression is not callable because it is a "
                        "'get' accessor. Did you mean to use it without '()'?");
    } else if (fn->kind == TYPE_UNKNOWN && !fn->syntax && !(n->flags & F_OPTIONAL) &&
               frontend_builtin(n->a) < 0) {
      present_operand(c, n->a, n->a->start, fn);
    } else {
      size_t at =
          fn->kind == TYPE_UNION && n->a->kind == N_GET ? n->a->name_start : n->start;
      source_diagnostic(n->source, at, "TS2349: expression is not callable");
    }
    return check_invalid_call(c, n);
  }
  if (n->flags & F_DECORATOR) {
    Type *original = check_expression(c, n->items, NULL);
    Type *replacement = check_without(f, fn->result, ZX_VOID);
    if (replacement && !check_assignable(replacement, original, 0)) {
      source_error(
          n->source, n->start,
          "TS1270: class decorator must return a compatible constructor or void");
    }
  }
  size_t count = argument_count(n->items);
  size_t overload_candidates = 0;
  Type *candidate = NULL;
  size_t minimum_required = count + 1, maximum_arity = 0;
  if (target->kind == ZX_FUNCTION && target->next) {
    Type *signature = target;
    if (signature->syntax && signature->syntax->kind == N_FUNCTION &&
        signature->syntax->c) {
      signature = signature->next;
    }
    for (; signature; signature = signature->next) {
      if (signature->required < minimum_required) {
        minimum_required = signature->required;
      }
      if (signature->arity > maximum_arity) {
        maximum_arity = signature->arity;
      }
      if (count >= signature->required &&
          (signature->rest || count <= signature->arity) &&
          (!n->a->annotation ||
           frontend_explicit_candidate(f, c->scope, n, signature))) {
        candidate = signature;
        overload_candidates++;
      }
    }
  }
  /* A tuple contributes its individual positions. An open-ended spread
   * cannot fill a required slot or start past the last fixed parameter. */
  size_t expanded = 0;
  /* Match the fixed suffix from the right. Each open spread occupies one
   * position for type checking but supplies no required arguments. */
  size_t open_count = 0, trailing = 0;
  int missing_prefix = 0;
  Node *open_spread = NULL, *excess = NULL;
  for (Node *a = n->items; a; a = a->next) {
    if (open_spread && !fn->rest_tail && !(a->flags & F_SPREAD)) {
      continue;
    }
    size_t width = 1;
    if (a->flags & F_SPREAD) {
      Type *spread = checked_spreads ? a->a->type : check_expression(c, a->a, NULL);
      if (open_spread && !fn->rest_tail) {
        continue;
      }
      if (spread->syntax && spread->syntax->kind == N_TYPE_TUPLE) {
        width = spread->arity;
        if (spread->rest) {
          width--;
          open_spread = a;
        }
      } else if (fixed_array_argument(a->a)) {
        width = argument_count(a->a->items);
      } else {
        width = 0;
        open_spread = a;
      }
    }
    if (fn->rest_tail && open_spread) {
      if (a == open_spread) {
        Type *spread = a->a->type;
        trailing = spread->rest_tail;
        if (!open_count &&
            expanded + width < fn->arity - fn->rest_tail - 1 + trailing) {
          missing_prefix = 1;
        }
        open_count++;
      } else {
        trailing += width;
      }
    }
    expanded += width;
    if (expanded > fn->arity && !excess) {
      excess = a;
    }
  }
  size_t required = fn->required;
  /* In an immediately invoked expression omitted, unannotated parameters
   * are inferred from the absent argument (undefined). */
  if (n->a->kind == N_FUNCTION && !(n->flags & F_CONSTRUCT) &&
      (n->a->flags & (F_ARROW | F_ORDINARY_FUNCTION)) && count < required) {
    size_t index = 0;
    required = 0;
    for (Node *p = n->a->items; p; p = p->next) {
      if (p == n->a->items && fn->receiver) {
        continue;
      }
      index++;
      if (p->annotation && !(p->flags & (F_OPTIONAL | F_REST))) {
        required = index;
      }
    }
  }
  while (required && required <= fn->arity &&
         check_accepts_void(fn->parameters[required - 1])) {
    required--;
  }
  /* A decorator may ignore either of the arguments supplied by the
   * language. All parameters it does declare still receive normal checks. */
  int invalid_arguments =
      expanded < required || missing_prefix ||
      (open_count && trailing < fn->rest_tail) ||
      (!(n->flags & F_DECORATOR) && !fn->rest && !fn->takes_arguments &&
       (expanded > fn->arity || (open_spread && expanded == fn->arity)));
  if (invalid_arguments && open_count) {
    source_diagnostic(open_spread->source, open_spread->start,
                      "TS2345: Arguments do not satisfy the rest tuple.");
  } else if (invalid_arguments && open_spread) {
    source_diagnostic(open_spread->source, open_spread->start,
                      "TS2556: a spread argument must have a tuple type or be passed "
                      "to a rest parameter");
  } else if (invalid_arguments) {
    int overload_gap = !overload_candidates && expanded >= minimum_required &&
                       expanded <= maximum_arity;
    Node *at = !overload_gap && excess ? excess : n;
    size_t position = at == n && !(n->flags & F_CONSTRUCT) &&
                              (n->a->kind == N_GET || check_private_access(n->a)) &&
                              n->a->name_start
                          ? n->a->name_start
                          : at->start;
    /* An excess argument diagnostic spans the expression. A diagnostic
     * on the leading identifier sorts before the whole argument. */
    size_t end = at != n && at->kind == N_BINARY ? at->name_start : position;
    /* An empty inferred prefix can erase the variadic slot from the
     * expanded signature. Missing suffix arguments still fail as a list. */
    Node *list = declared_rest(target);
    int suffix = fn->rest_tail != 0;
    if (list && list->kind == N_TYPE_TUPLE && list->type && list->type->rest_tail &&
        expanded + list->type->required >= target->required) {
      suffix = 1;
    }
    source_range_diagnostic(at->source, position, end,
                            suffix && expanded < required
                                ? "TS2345: Arguments do not satisfy the rest tuple."
                            : overload_gap
                                ? "TS2575: No overload expects this number of "
                                  "arguments."
                            : fn->rest ? "TS2555: Expected more arguments."
                                       : "TS2554: invalid argument count");
  }
  /* An unbound call supplies void. A method call must satisfy the receiver
   * contract of every alternative that might be selected at runtime. */
  if (!invalid_arguments && !fn->implicit_receiver && fn->receiver &&
      fn->receiver->kind != ZX_VOID && !(n->flags & F_CONSTRUCT) &&
      !(fn->syntax && fn->syntax->kind == N_FUNCTION &&
        (fn->syntax->flags & (F_NEW_TARGET | F_CLASS)))) {
    Type *receiver = frontend_call_receiver(f, c->scope, n);
    if (!receiver) {
      receiver = primitive(c, ZX_VOID);
    }
    if (!check_assignable(receiver, fn->receiver, 0)) {
      if (fn->intersection_receiver ||
          !check_missing_properties(n, receiver, fn->receiver)) {
        source_diagnostic(
            n->source, n->start,
            "TS2684: The 'this' context is not assignable to the method receiver.");
      }
      invalid_arguments = 1;
    }
  }
  Type *implementation = NULL;
  Node *inferred = NULL;
  size_t i = 0;
  for (Node *a = n->items; a; a = a->next) {
    Type *expected = call_parameter_at(fn, i, expanded + open_count);
    if (a->flags & F_SPREAD) {
      Type *spread = a->a->type;
      Type *item = implicit_iteration(c, spread, a->a, 2764);
      if (!item) {
        source_diagnostic(a->source, a->start, "TS2488: spread requires an iterable");
        invalid_arguments = 1;
      }
      int tuple = spread->syntax && spread->syntax->kind == N_TYPE_TUPLE;
      int literal = !tuple && fixed_array_argument(a->a);
      Node *element = tuple ? spread->syntax->items : literal ? a->a->items : NULL;
      if ((tuple || literal) && !element) {
        continue;
      }
      do {
        Type *parameter = call_parameter_at(fn, i, expanded + open_count);
        if (!invalid_arguments && parameter &&
            !(spread == parameter && forwards_rest_list(target, fn, spread, i)) &&
            !check_assignable(element ? element->type : item, parameter, 0)) {
          source_diagnostic(
              a->source, a->start,
              "TS2345: spread argument is not assignable to the parameter");
          invalid_arguments = 1;
        }
        i++;
        element = element ? element->next : NULL;
      } while (element);
      continue;
    }
    i++;
    size_t before = f->arena.diagnostic_count;
    /* The body of (x) => x.size was first read without the type of x. Only the place of
     * the call, and no such guess, says what the callback is expected to return. */
    Type *guess = infers_from_callback(n, target, a, expected) && a->type
                      ? a->type->result
                      : NULL;
    if (guess && !invalid_arguments && !target->next) {
      a->type->result = primitive(c, TYPE_UNKNOWN);
      Type *open = frontend_instantiate_call(f, c->scope, n, target, context);
      a->type->result = guess;
      if (open->kind == ZX_FUNCTION && open->arity == fn->arity) {
        expected = call_parameter_at(open, i - 1, expanded + open_count);
      }
    }
    /* Later arguments still need context for callback parameters and
     * independent expression errors. Only the first incompatible argument
     * is compared against the signature. */
    Type *prior = c->context_only;
    /* A signature with too few parameters cannot contextually type a
     * callback. Its implicit parameters and its arity fail independently. */
    int excess_callback = a->kind == N_FUNCTION && expected &&
                          expected->kind == ZX_FUNCTION && !expected->next &&
                          !expected->rest &&
                          frontend_infer(f, a->scope, a)->required > expected->arity;
    Type *hint = excess_callback ? NULL : callback_context(c, a, expected);
    if (invalid_arguments && a->kind == N_FUNCTION && !a->annotation) {
      /* Inference has already typed inline callback parameters. A closed
       * alias can skip inference and first receive context during recovery. */
      Node *param = inferred;
      for (size_t slot = 1; param && slot < i; slot++) {
        param = param->next;
      }
      if (implementation && implementation->arity &&
          (i <= implementation->arity || implementation->rest) &&
          !(param && param->annotation && param->annotation->kind == N_TYPE_FUNCTION)) {
        size_t slot = i <= implementation->arity ? i - 1 : implementation->arity - 1;
        hint = implementation->parameters[slot];
      }
      hint = parameter_context(c, hint);
    }
    if (invalid_arguments && a->kind == N_OBJECT) {
      c->context_only = hint;
    }
    Type *value = last_checked ? a->type : check_expression(c, a, hint);
    if (a == last_checked) {
      last_checked = NULL;
    }
    c->context_only = prior;
    /* What it returns is known now, and decides type parameters for the result and for
     * later arguments. */
    if (guess && !invalid_arguments && value->kind == ZX_FUNCTION &&
        value->result != guess) {
      Type *again = frontend_instantiate_call(f, c->scope, n, target, context);
      if (again->kind == ZX_FUNCTION && again->arity == fn->arity) {
        fn = again;
        expected = call_parameter_at(fn, i - 1, expanded + open_count);
      }
    }
    /* Report one incompatibility per call. A more specific error inside a
     * contextual object or array already identifies the offending value. */
    if (!invalid_arguments && expected && !check_assignable(value, expected, 0)) {
      /* After a single overload fails, TypeScript also checks whether its
       * implementation accepts the call. That can contextually type later
       * arguments, but the private signature is never selected. */
      if (overload_candidates == 1 && target->syntax &&
          target->syntax->kind == N_FUNCTION && target->syntax->c &&
          expanded >= target->required && (expanded <= target->arity || target->rest)) {
        implementation = n->a->annotation
                             ? frontend_explicit_candidate(f, c->scope, n, target)
                             : target;
        if (!n->a->annotation && candidate->syntax &&
            candidate->syntax->type_parameters &&
            (a->kind == N_FUNCTION || a->kind == N_CONDITIONAL)) {
          inferred = candidate->syntax->items;
          if (inferred && candidate->receiver) {
            inferred = inferred->next;
          }
        }
      }
      if (excess_callback || before == f->arena.diagnostic_count ||
          (a->kind != N_OBJECT && a->kind != N_ARRAY && a->kind != N_FUNCTION)) {
        if (n->flags & F_DECORATOR) {
          source_diagnostic(n->source, n->start,
                            "TS1238: Unable to resolve signature of class decorator "
                            "when called as an expression.");
          invalid_arguments = 1;
          continue;
        }
        if (overload_candidates <= 1 && check_missing_properties(a, value, expected)) {
          invalid_arguments = 1;
          continue;
        }
        /* bind(thisArg) matches both the receiver-only and partial
         * application overloads, unlike a call with bound arguments. */
        int bind_receiver = count == 1 && n->a->kind == N_GET &&
                            !strcmp(n->a->text, "bind") && n->a->a->type &&
                            n->a->a->type->kind == ZX_FUNCTION;
        source_diagnostic(
            a->source,
            open_count && a->start > open_spread->start ? open_spread->start
            : bind_receiver && (n->a->a->type->rest ||
                                (n->a->a->type->receiver &&
                                 n->a->a->type->receiver->kind == TYPE_LITERAL))
                ? n->start
            : a->name_start && (a->kind == N_FUNCTION || a->kind == N_CONDITIONAL ||
                                (a->kind == N_CALL && a->a->kind == N_FUNCTION &&
                                 !(a->flags & F_CONSTRUCT)))
                ? a->name_start
                : a->start,
            overload_candidates > 1 || bind_receiver
                ? "TS2769: No overload matches this call."
                : "TS2345: argument is not assignable to the parameter");
      }
      invalid_arguments = 1;
    }
  }
  Type *result = fn->result;
  if (fn->receiver && fn->receiver->name && !strcmp(fn->receiver->name, "Date") &&
      n->a->kind == N_INDEX && count == 1 && n->items->kind == N_STRING) {
    const char *key = frontend_symbol_key(f, n->a->b);
    if (key && !strcmp(key, "[Symbol.toPrimitive]")) {
      if (!strcmp(n->items->text, "number")) {
        result = primitive(c, ZX_NUMBER);
      } else if (!strcmp(n->items->text, "default") ||
                 !strcmp(n->items->text, "string")) {
        result = primitive(c, ZX_STRING);
      }
    }
  }
  if (n->a->kind == N_GET && n->a->a->type && n->a->a->type->kind == ZX_FUNCTION) {
    Type *target = n->a->a->type;
    if (!strcmp(n->a->text, "bind") && count) {
      result = frontend_bound_function(f, target, count - 1);
    } else if (!invalid_arguments && !strcmp(n->a->text, "apply") && count == 2 &&
               n->items->next->kind == N_ARRAY) {
      Node *list = n->items->next;
      size_t index = 0;
      for (Node *item = list->items; item; item = item->next, index++) {
        if (item->flags & F_SPREAD) {
          break;
        }
        if (index >= target->arity && !target->rest) {
          source_diagnostic(list->source, list->start,
                            "TS2345: Too many elements in the applied argument tuple.");
          break;
        }
        require_type(
            item, item->type,
            target->parameters[index < target->arity ? index : target->arity - 1]);
      }
      if (index < target->required && index == argument_count(list->items)) {
        source_diagnostic(list->source, list->start,
                          "TS2345: Too few elements in the applied argument tuple.");
      }
    }
  }
  return result;
}

/* A select of several choices gives its handlers the list of their values. */
static Type *select_value(Check *c, const Node *select) {
  Type *one = primitive(c, ZX_STRING);
  for (const Node *a = select->items; a; a = a->next) {
    if ((a->flags & F_SPREAD) || strcmp(a->text, "multiple") ||
        (a->a->kind == N_BOOL && !a->a->number)) {
      continue;
    }
    Type *several = primitive(c, ZX_ARRAY);
    several->element = one;
    return a->a->kind == N_BOOL ? several : check_union(c->frontend, one, several);
  }
  return one;
}

/* An array of render functions declares a lazy child boundary. The property can also
 * accept other values, such as the single child that TypeScript passes by itself. */
static int lazy_children(const Type *t) {
  if (t && t->kind == TYPE_UNION) {
    return lazy_children(t->element) || lazy_children(t->result);
  }
  return t && t->kind == ZX_ARRAY && t->element && t->element->kind == ZX_FUNCTION &&
         !t->element->arity;
}

static Type *jsx_spread_type(Frontend *f, Type *t) {
  while (t && t->syntax && t->syntax->kind == N_TYPE_PARAMETER && t->element) {
    t = frontend_expand_application(f, t->element);
  }
  return t;
}

static int jsx_has_attribute(Frontend *f, Node *n, const char *name) {
  for (Node *p = n->items; p; p = p->next) {
    if (p->flags & F_SPREAD) {
      Type *t = jsx_spread_type(f, p->a->type);
      if (t && (t->kind == TYPE_ANY || check_declared_member(t, name))) {
        return 1;
      }
    } else if (!strcmp(p->text, name)) {
      return 1;
    }
  }
  return 0;
}

/* Apply the renderer's props transformation before adding intrinsic fields. */
static Type *jsx_managed_props(Check *c, Node *n, Symbol *managed, Type *component,
                               Type *props) {
  if (!managed || !props) {
    return props;
  }
  Node *use = source_node(n->source, N_TYPE_NAME, n->start);
  use->text = managed->name;
  use->items = source_node(n->source, N_TYPE_NAME, n->start);
  use->items->type = component;
  use->items->next = source_node(n->source, N_TYPE_NAME, n->start);
  use->items->next->type = props;
  return frontend_instantiate_alias(c->frontend, n->scope, managed, use);
}

/* An empty ElementAttributesProperty selects the entire instance. A single
 * member names the instance property to use instead of the constructor input. */
static Type *jsx_class_props(Check *c, Node *n, Type *fn, int *primitive_props,
                             int *intersection) {
  Frontend *f = c->frontend;
  Symbol *marker = frontend_jsx_interface(f, n, "JSX.ElementAttributesProperty");
  Type *props = fn->arity ? fn->parameters[0] : NULL;
  if (marker) {
    Symbol *field = frontend_symbol_type(f, marker)->properties;
    if (field && field->next) {
      Node *where = marker->declaration ? marker->declaration : n;
      source_diagnostic(
          where->source, where->start,
          "TS2608: JSX.ElementAttributesProperty may not have more than one property.");
      return NULL;
    }
    props = field ? check_property(f, fn->result, field->name) : fn->result;
    if (!props && field) {
      if (n->items) {
        source_diagnostic(n->source, n->start,
                          "TS2607: JSX element class does not support attributes "
                          "because it lacks a '%s' property.",
                          field->name);
      }
      return NULL;
    }
  }
  Symbol *managed = frontend_jsx_interface(f, n, "JSX.LibraryManagedAttributes");
  props = jsx_managed_props(c, n, managed, fn, props);
  if (props && props->kind == TYPE_ANY) {
    return props;
  }
  /* IntrinsicClassAttributes<T> receives the constructed instance, not the
   * type of the constructor's first parameter. */
  Symbol *classes = frontend_jsx_interface(f, n, "JSX.IntrinsicClassAttributes");
  Symbol *common = frontend_jsx_interface(f, n, "JSX.IntrinsicAttributes");
  Type *extra = common ? frontend_symbol_type(f, common) : NULL;
  if (classes) {
    Type *specific;
    if (classes->declaration && classes->declaration->type_parameters) {
      Node *use = source_node(n->source, N_TYPE_NAME, n->start);
      use->text = classes->name;
      use->items = source_node(n->source, N_TYPE_NAME, n->start);
      use->items->type = fn->result;
      specific = frontend_instantiate_alias(f, n->scope, classes, use);
    } else {
      specific = frontend_symbol_type(f, classes);
    }
    extra = extra ? frontend_intersection(f, extra, specific) : specific;
  }
  if (props &&
      (frontend_kind(props) == ZX_STRING || frontend_kind(props) == ZX_NUMBER ||
       frontend_kind(props) == ZX_BOOLEAN)) {
    /* An attributes object cannot satisfy a primitive constructor input.
     * Check the required intrinsic fields before reporting that mismatch. */
    *primitive_props = 1;
    return extra;
  }
  if (extra) {
    *intersection = props != NULL;
    props = props ? frontend_intersection(f, props, extra) : extra;
  }
  return props;
}

static Type *jsx(Check *c, Node *n) {
  size_t diagnostics = n->source->arena->diagnostic_count;
  Type *class_instance = NULL;
  Symbol *managed = NULL;
  int primitive_props = 0, intersection = 0;
  int excess = 0;
  Type *props = NULL;
  Symbol *renderer = frontend_jsx_runtime(c->frontend);
  Symbol *form_event = renderer ? NULL : frontend_jsx_form_event(c->frontend);
  int intrinsic = !n->b && (!n->text[0] || strchr(n->text, ':') ||
                            (n->text[0] >= 'a' && n->text[0] <= 'z'));
  int named_intrinsic = intrinsic && *n->text;
  const char *tag = named_intrinsic ? n->text : NULL;
  if (!intrinsic) {
    Type *fn;
    if (n->b) {
      fn = check_expression(c, n->b, NULL);
    } else {
      Symbol *symbol = frontend_find(n->scope, n->text, 0);
      if (!symbol) {
        source_error(n->source, n->start, "TS2304: unknown component %s", n->text);
      }
      fn = frontend_symbol_type(c->frontend, symbol);
    }
    // A renderer receives the tag as a value. A local binding such as
    // const Row = linked ? "a" : "div" is an intrinsic at render time.
    if (frontend_kind(fn) == ZX_STRING) {
      intrinsic = 1;
      n->flags |= F_JSX_ELEMENT;
      tag = fn->kind == TYPE_LITERAL ? fn->name : NULL;
      /* As in TypeScript, a tag with a dynamic type is a component whose
         props cannot be checked: `const Row: any = component(render)`. */
    } else if (fn->kind != ZX_FUNCTION && fn->kind != TYPE_ANY &&
               fn->kind != TYPE_NEVER) {
      source_error(n->source, n->start,
                   "TS2604: JSX element type '%s' does not have any "
                   "construct or call signatures",
                   n->text);
    } else if (fn->arity || (fn->constructor && fn->result)) {
      /* Infer generic components from the same props object a direct call
       * would receive, before checking callbacks against its concrete fields. */
      if (fn->arity && fn->syntax && fn->syntax->type_parameters) {
        Node *object = source_alloc(&c->frontend->arena, sizeof *object);
        *object = (Node){.kind = N_OBJECT,
                         .source = n->source,
                         .start = n->start,
                         .scope = n->scope};
        Node **tail = &object->items;
        for (Node *field = n->items; field; field = field->next) {
          if ((field->flags & F_SPREAD) || !field->a || field->a->kind == N_FUNCTION) {
            continue;
          }
          *tail = source_alloc(&c->frontend->arena, sizeof **tail);
          **tail = *field;
          tail = &(*tail)->next;
          *tail = NULL;
        }
        Node target = {
            .kind = N_NAME, .source = n->source, .start = n->start, .text = n->text};
        Node call = {.kind = N_CALL,
                     .source = n->source,
                     .start = n->start,
                     .a = n->b ? n->b : &target,
                     .items = object};
        Type *instance =
            frontend_instantiate_call(c->frontend, n->scope, &call, fn, NULL);
        if (instance && instance->kind == ZX_FUNCTION && instance->arity) {
          fn = instance;
        }
      }
      if (fn->constructor && fn->result) {
        class_instance = fn->result;
        props = jsx_class_props(c, n, fn, &primitive_props, &intersection);
      } else {
        managed =
            frontend_jsx_interface(c->frontend, n, "JSX.LibraryManagedAttributes");
        props = jsx_managed_props(c, n, managed, fn, fn->parameters[0]);
      }
      if (props && !frontend_jsx_components(c->frontend) &&
          lazy_children(check_property(c->frontend, props, "children"))) {
        n->flags |= F_THUNK;
      }
    }
  }
  Symbol *elements =
      tag ? frontend_jsx_interface(c->frontend, n, "JSX.IntrinsicElements") : NULL;
  int preserve = !renderer && c->frontend->arena.jsx_preserve;
  if (tag && preserve) {
    n->flags |= F_JSX_ELEMENT;
  }
  if (named_intrinsic && !elements && c->frontend->arena.no_implicit_any &&
      (preserve || frontend_jsx_interface(c->frontend, n, "JSX.Element"))) {
    source_diagnostic(n->source, n->start,
                      "TS7026: JSX element implicitly has type 'any' because no "
                      "interface JSX.IntrinsicElements exists.");
  }
  if (elements) {
    Type *tags = frontend_symbol_type(c->frontend, elements);
    props = check_property(c->frontend, tags, tag);
    if (!props) {
      source_diagnostic(
          n->source, n->start,
          "TS2339: Property '%s' does not exist on JSX.IntrinsicElements.", tag);
    }
    n->flags |= F_JSX_ELEMENT;
  }
  int declared = elements || class_instance || managed;
  const char *component = intrinsic ? tag : n->text;
  for (Node *p = n->items; p; p = p->next) {
    if (p->flags & F_SPREAD) {
      /* Contextualize callbacks without requiring a complete props object. */
      Check source = *c;
      source.context_only = props;
      Type *spread = check_expression(&source, p->a, props);
      spread = jsx_spread_type(c->frontend, spread);
      c->flow = source.flow;
      if (spread->kind != TYPE_ANY && frontend_kind(spread) != ZX_OBJECT) {
        source_error(p->source, p->start, "TS2698: JSX spread requires an object type");
      }
      for (Symbol *field = spread->properties; props && field; field = field->next) {
        /* Later attributes overwrite spread values before the component runs. */
        int overridden = 0;
        for (Node *after = p->next; after; after = after->next) {
          if (!strcmp(field->name, after->text)) {
            overridden = 1;
            break;
          }
        }
        if (!overridden) {
          require_type(p, field->type, check_property(c->frontend, props, field->name));
        }
      }
      continue;
    }
    Type *expected = props ? check_property(c->frontend, props, p->text) : NULL;
    if (declared && !primitive_props && props && props->kind != TYPE_ANY && !expected &&
        !strchr(p->text, '-')) {
      excess = 1;
      source_diagnostic(p->source, p->start,
                        "TS2322: Property '%s' does not exist on attributes for '%s'.",
                        p->text, component);
    }
    if (!intrinsic) {
      frontend_jsx_ignored(c->frontend, n, p);
    }
    int event = intrinsic && !preserve && !elements && frontend_jsx_event(p);
    if (event) {
      Type *handler = primitive(c, ZX_FUNCTION);
      handler->arity = handler->required =
          (!strcmp(p->text, "onCancel") || !strcmp(p->text, "onDismiss") ||
           !strcmp(p->text, "onBlur") || !strcmp(p->text, "onCloseRequest"))
              ? 0
              : 1;
      handler->parameters =
          source_alloc(&c->frontend->arena, sizeof *handler->parameters);
      handler->result =
          primitive(c, !strcmp(p->text, "onCloseRequest") ? ZX_BOOLEAN : ZX_VOID);
      if (renderer) {
        Symbol *event = frontend_find(renderer->scope, "JSXEvent", 1);
        handler->arity = handler->required = 1;
        handler->parameters[0] =
            event ? frontend_symbol_type(c->frontend, event) : primitive(c, TYPE_ANY);
      } else if (form_event &&
                 (!strcmp(p->text, "onSubmit") ||
                  (!strcmp(p->text, "onChange") && frontend_jsx_text_control(n)))) {
        handler->parameters[0] = frontend_symbol_type(c->frontend, form_event);
      } else if (!strcmp(p->text, "onFrame")) {
        handler->parameters[0] = primitive(c, ZX_NUMBER);
      } else if (!strcmp(p->text, "onInput") || !strcmp(p->text, "onChange")) {
        handler->parameters[0] = primitive(c, ZX_STRING);
        if (!strcmp(n->text, "input")) {
          for (Node *attribute = n->items; attribute; attribute = attribute->next) {
            if (!strcmp(attribute->text, "type") && attribute->a->kind == N_STRING &&
                (!strcmp(attribute->a->text, "checkbox") ||
                 !strcmp(attribute->a->text, "radio"))) {
              handler->parameters[0] = primitive(c, ZX_BOOLEAN);
            }
          }
        } else if (!strcmp(n->text, "select")) {
          handler->parameters[0] = select_value(c, n);
        }
      } else {
        Node type = {.kind = N_TYPE_NAME,
                     .text = !strcmp(p->text, "onKeyDown") ||
                                     !strcmp(p->text, "onDocumentKeyDown")
                                 ? "KeyEvent"
                             : !strcmp(p->text, "onPinch")       ? "PinchEvent"
                             : !strcmp(p->text, "onWheel")       ? "WheelEvent"
                             : !strcmp(p->text, "onScroll")      ? "ScrollEvent"
                             : !strcmp(p->text, "onScrollPhase") ? "ScrollPhaseEvent"
                             : !strcmp(p->text, "onSelectionChange") ? "SelectionEvent"
                             : !strcmp(p->text, "onSubmit")          ? "FormEvent"
                             : !strcmp(p->text, "onToggle")          ? "ToggleEvent"
                             : !strncmp(p->text, "onPointer", 9) ||
                                     !strcmp(p->text, "onContextMenu")
                                 ? "PointerEvent"
                                 : "ClickEvent",
                     .source = p->source,
                     .start = p->start};
        handler->parameters[0] = frontend_type(c->frontend, n->scope, &type);
      }
      expected = handler;
    }
    Type *value = check_expression(c, p->a, expected);
    if (event) {
      expected = check_union(c->frontend, expected, primitive(c, ZX_VOID));
    }
    require_type(p, value, expected);
  }
  if (declared && !excess && props && props->kind == ZX_OBJECT) {
    for (Symbol *field = props->properties; field; field = field->next) {
      if (!field->optional && !jsx_has_attribute(c->frontend, n, field->name)) {
        if (intersection ||
            (props->syntax && props->syntax->kind == N_TYPE_INTERSECTION)) {
          source_diagnostic(n->source, n->start,
                            "TS2322: Attributes for '%s' are not assignable to the "
                            "combined props type. Property '%s' is missing.",
                            component, field->name);
        } else {
          source_diagnostic(n->source, n->start,
                            "TS2741: Property '%s' is missing in attributes for '%s'.",
                            field->name, component);
        }
        break;
      }
    }
  }
  if (primitive_props && diagnostics == n->source->arena->diagnostic_count) {
    source_diagnostic(
        n->source, n->start,
        "TS2322: JSX attributes are not assignable to the primitive parameter of '%s'.",
        component);
  }
  if (class_instance && diagnostics == n->source->arena->diagnostic_count) {
    Symbol *base = frontend_jsx_interface(c->frontend, n, "JSX.ElementClass");
    if (base &&
        !check_assignable(class_instance, frontend_symbol_type(c->frontend, base), 0)) {
      source_diagnostic(n->source, n->start,
                        "TS2786: '%s' cannot be used as a JSX component. Its instance "
                        "is not assignable to JSX.ElementClass.",
                        n->text);
    }
  }
  for (Node *child = n->a; child; child = child->next) {
    size_t before = n->source->arena->diagnostic_count;
    Type *value =
        check_expression(c, child->kind == N_JSX_EXPR ? child->a : child, NULL);
    if (child->kind == N_JSX_EXPR && (child->flags & F_SPREAD)) {
      Type *spread = jsx_spread_type(c->frontend, value);
      /* An unresolved expression recovers as any. Unlike an explicit any,
       * that error type cannot establish an array-valued spread child. */
      int dynamic =
          spread->kind == TYPE_ANY && before == n->source->arena->diagnostic_count;
      if (!dynamic && frontend_kind(spread) != ZX_ARRAY) {
        source_diagnostic(child->source, child->start,
                          "TS2609: JSX spread child must be an array type.");
      }
    }
  }
  return frontend_jsx_element_type(c->frontend, n);
}

/* The same well-known symbol can be read with either member syntax. */
static int well_known_symbol_access(Node *access) {
  if (access->kind == N_INDEX && access->b->kind == N_STRING) {
    Node member = {.kind = N_GET, .a = access->a, .text = access->b->text};
    return frontend_builtin(&member) == ZX_BUILTIN_WELL_KNOWN_SYMBOL;
  }
  return access->kind == N_GET &&
         frontend_builtin(access) == ZX_BUILTIN_WELL_KNOWN_SYMBOL;
}

/* A qualified unique symbol has the same identity through dot access or
 * a string literal index on the same receiver. */
static const char *qualified_member(Node *access) {
  if (access->kind == N_GET) {
    return access->text;
  }
  if (access->kind != N_INDEX) {
    return NULL;
  }
  if (access->b->kind == N_STRING) {
    return access->b->text;
  }
  Type *key = access->b->type;
  return key && key->kind == TYPE_LITERAL && key->element->kind == ZX_STRING ? key->name
                                                                             : NULL;
}

int check_readonly_field(Frontend *f, Node *access, Type *object, int writing) {
  const char *key = access->kind == N_GET         ? access->text
                    : access->b->kind == N_STRING ? access->b->text
                                                  : NULL;
  char number[48];
  if (access->kind == N_INDEX && access->b->kind == N_NUMBER) {
    zx_format_number(access->b->number, number, sizeof number);
    key = number;
  }
  if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element) {
    return check_readonly_field(f, access, object->element, writing);
  }
  if (well_known_symbol_access(access)) {
    return 1;
  }
  if (object->kind == ZX_ARRAY && object->readonly_array && object->syntax &&
      object->syntax->kind == N_TYPE_TUPLE && access->kind == N_INDEX &&
      access->b->kind == N_NUMBER && access->b->number >= 0 &&
      access->b->number < object->arity &&
      floor(access->b->number) == access->b->number) {
    return 1;
  }
  if (key && !strcmp(key, "disposed") && frontend_stack_type(object) >= 0) {
    return 1;
  }
  if (key && !strcmp(key, "globalThis") && object->library_name &&
      !strcmp(object->library_name, "globalThis")) {
    return 1;
  }
  if (object->kind == TYPE_UNION) {
    /* Only a property present on the entire union has a write constraint.
     * Nullish receivers are diagnosed separately at the point of access. */
    if (!key || !check_property(f, strip_nullish(f, object), key)) {
      return 0;
    }
    /* A named member provided by an index on another alternative is
     * readonly when that index prohibits writes. */
    if (check_declared_member(object, key) && frontend_readonly_index(object, access)) {
      return 1;
    }
    return check_readonly_field(f, access, object->element, writing) ||
           check_readonly_field(f, access, object->result, writing);
  }
  for (Symbol *member = object->properties; key && member; member = member->next) {
    if (strcmp(member->name, key)) {
      continue;
    }
    Node *decl = member->declaration;
    if (!decl || !(decl->flags & F_READONLY)) {
      return 0;
    }
    if (!writing) {
      return 1;
    }
    /* The generated this.field initializer defines an own property. It
     * has no source member token, unlike an assignment in user code. */
    if (access->kind == N_GET && !access->name_start && access->a->kind == N_NAME &&
        !strcmp(access->a->text, "this")) {
      return 0;
    }
    /* Private fields on shared prototypes are stored in a typed box.
     * Check the original receiver and its declaring constructor. */
    Node *read = check_private_access(access);
    if (read && read->kind == N_CALL && read->items && read->items->kind == N_NAME &&
        !strcmp(read->items->text, "this")) {
      Scope *scope = access->scope;
      while (scope && scope->owner && scope->owner->kind != N_FUNCTION) {
        scope = scope->parent;
      }
      if ((read->flags & F_READONLY) && scope &&
          check_same_class(enclosing_class(scope), read->declaring_class)) {
        return 0;
      }
    }
    /* Only the declaring constructor can initialize its own instance
     * fields. Inherited members retain their original declarations. */
    Node *shape = object->syntax;
    if (shape && shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS) && !decl->c &&
        access->a->kind == N_NAME && !strcmp(access->a->text, "this")) {
      Scope *scope = access->scope;
      while (scope && scope->owner && scope->owner->kind != N_FUNCTION) {
        scope = scope->parent;
      }
      if (scope && check_same_class(enclosing_class(scope), shape)) {
        for (Node *field = shape->items; field; field = field->next) {
          if (field == decl) {
            return 0;
          }
        }
      }
    }
    return 1;
  }
  return 0;
}

static int check_field_write(Frontend *f, Node *access, Type *object) {
  if (check_readonly_field(f, access, object, 1)) {
    size_t at = access->kind == N_INDEX ? access->b->start : access->name_start;
    source_diagnostic(access->source, at ? at : access->start,
                      "TS2540: Cannot assign to a read-only property.");
    return 0;
  }
  if (!(access->kind == N_INDEX && class_key_reference(access->b)) &&
      frontend_readonly_index(object, access)) {
    size_t end = access->kind == N_GET ? access->name_start : access->b->start;
    source_range_diagnostic(access->source, access->start, end,
                            "TS2542: Index signature only permits reading.");
    /* The assigned value is still checked against the index's value type. */
  }
  return 1;
}

/* A function can run after its outer scope has initialized a captured var.
 * Diagnose direct reads in the declaring function only. Known assignments
 * and narrowing have already been handled by check_known. */
static int invalid_typeof_test(Node *operand, Node *literal) {
  if (operand->kind != N_UNARY || strcmp(operand->text, "typeof") ||
      literal->kind != N_STRING) {
    return 0;
  }
  const char *s = literal->text;
  return strcmp(s, "string") && strcmp(s, "number") && strcmp(s, "boolean") &&
         strcmp(s, "undefined") && strcmp(s, "function") && strcmp(s, "object") &&
         strcmp(s, "symbol") && strcmp(s, "bigint");
}

/* Inference can omit a self-read in a condition or an initializer's
 * discarded operand. Retain its cycle when the binding is finalized. */
static Type *circular_initializer(Check *c, Symbol *symbol) {
  Node *decl = symbol->declaration;
  source_diagnostic(decl->source, decl->a->start,
                    "TS7022: %s is referenced in its own initializer and needs a type",
                    symbol->name);
  symbol->type = primitive(c, TYPE_ANY);
  symbol->type->syntax = decl;
  return symbol->type;
}

/* A lexical binding is unavailable until its initializer finishes, even
 * for a plain write. A var binding is visible but may still lack a value.
 * Crossing a function boundary defers the access. */
static int early_binding_access(Check *c, Node *n, Type *read) {
  Symbol *symbol = n->symbol;
  Node *decl = symbol ? symbol->declaration : NULL;
  if (!decl || decl->kind != N_BIND || !decl->end || (decl->flags & F_AMBIENT) ||
      decl->a->kind != N_NAME || decl->source != n->source || n->start >= decl->end ||
      n->start == decl->a->start || frontend_javascript_source(n->source)) {
    return 0;
  }
  int self = n->start > decl->start && decl->b;
  if ((decl->flags & F_VAR) && (!self || !read || check_assigned(c, n))) {
    return 0;
  }
  for (Scope *s = c->scope; s != symbol->scope; s = s->parent) {
    if (!s || s == c->execution) {
      return 0;
    }
  }
  if (!(decl->flags & F_VAR)) {
    source_diagnostic(n->source, n->start,
                      "TS2448: Block-scoped variable '%s' used before its declaration.",
                      n->text);
  }
  if (self && !decl->annotation && decl->b->kind != N_CAST) {
    circular_initializer(c, symbol);
  } else if (read && !check_assignable(frontend_undefined(c->frontend), read, 0)) {
    source_diagnostic(n->source, n->start,
                      "TS2454: variable %s is used before being assigned", n->text);
    n->flags |= F_UNASSIGNED_READ;
  }
  return 1;
}

/* A variable of type void may be read without an initializer. In a union
 * only an explicit undefined constituent makes that value available. */
static int permits_unassigned(Type *type, Type *undefined) {
  if (type->kind == TYPE_UNION) {
    return permits_unassigned(type->element, undefined) ||
           permits_unassigned(type->result, undefined);
  }
  return type->kind == ZX_VOID ? type->name && !strcmp(type->name, "undefined")
                               : check_assignable(undefined, type, 0);
}

static Type *check_var_read(Check *c, Node *n, Type *type) {
  Symbol *symbol = n->symbol;
  Node *decl = symbol ? symbol->declaration : NULL;
  if (early_binding_access(c, n, type)) {
    return primitive(c, TYPE_ANY);
  }
  /* Class declarations acquire their value at the declaration. A later
   * function execution may safely refer to a class below its definition. */
  if (decl && decl->kind == N_BIND && decl->b && (decl->b->flags & F_CLASS) &&
      decl->source == n->source && n->start < decl->start &&
      !(decl->flags & F_AMBIENT) && !(n->flags & F_NAMESPACE)) {
    Scope *scope = c->scope;
    while (scope && scope != symbol->scope &&
           (!scope->owner || scope->owner->kind != N_FUNCTION)) {
      scope = scope->parent;
    }
    if (scope == symbol->scope) {
      source_diagnostic(n->source, n->start,
                        "TS2449: Class '%s' used before its declaration.", n->text);
    }
  }
  /* Namespace lowering materializes an export at its declaration token. */
  if (c->unreachable || c->in_member_name || !check_tracks_assignment(decl) ||
      check_assigned(c, n)) {
    return type;
  }
  if (decl->a && decl->a->source == n->source && decl->a->start == n->start) {
    if (!decl->annotation && !decl->b && decl->kind == N_BIND) {
      source_diagnostic(n->source, n->start,
                        "TS7005: Variable '%s' implicitly has an 'any' type.", n->text);
    }
    return type;
  }
  Node *owner = decl->scope ? decl->scope->owner : NULL;
  int iteration = owner && (owner->kind == N_FOR_OF || owner->kind == N_FOR_IN) &&
                  owner->a->items == decl;
  for (Scope *scope = c->scope; scope != symbol->scope; scope = scope->parent) {
    if (!scope || scope == c->execution) {
      if (scope && decl->kind == N_BIND && decl->end && !decl->b && decl->annotation &&
          check_unwritten_local(c, symbol)) {
        break;
      }
      if (!iteration && decl->kind == N_BIND && !decl->annotation && !decl->b &&
          decl->a->kind == N_NAME && !frontend_javascript_source(n->source)) {
        source_diagnostic(
            decl->source, decl->start,
            "TS7034: Variable '%s' implicitly has type 'any' in some locations.",
            n->text);
        source_diagnostic(n->source, n->start,
                          "TS7005: Variable '%s' implicitly has an 'any' type.",
                          n->text);
      }
      return type;
    }
  }
  if (!iteration && decl->kind == N_BIND && !decl->b && !decl->annotation &&
      decl->a->kind == N_NAME && !frontend_javascript_source(n->source)) {
    return frontend_undefined(c->frontend);
  }
  /* A hoisted var may be read after its declaration on a path that
   * bypassed the initializer, including an exception entering catch. */
  int early =
      decl->kind == N_BIND && decl->a->kind == N_NAME && (decl->b || decl->annotation);
  if ((iteration && type->kind != TYPE_ANY && type->kind != ZX_VOID) ||
      (early && type->kind != ZX_VOID &&
       !permits_unassigned(type, frontend_undefined(c->frontend)))) {
    source_diagnostic(n->source, n->start,
                      "TS2454: variable %s is used before being assigned", n->text);
    n->flags |= F_UNASSIGNED_READ;
    /* An unassigned callable recovers at the use site. A library object
     * still provides its named properties for a subsequent member access. */
    if (frontend_kind(type) == ZX_FUNCTION && !type->library_name) {
      return primitive(c, TYPE_ANY);
    }
  }
  return type;
}

/* TypeScript diagnoses syntactically constant operands independently of flow
 * types. Boolean literals and the idiomatic 0 and 1 are exempt. */
static void check_truthiness(Node *n, size_t at) {
  if (n->kind == N_NULL || n->kind == N_UNDEFINED ||
      (n->kind == N_STRING && !*n->text) ||
      (n->kind == N_UNARY && !strcmp(n->text, "void"))) {
    source_diagnostic(n->source, at, "TS2873: this expression is always falsy");
    return;
  }
  if (n->kind == N_REGEXP || n->kind == N_OBJECT || n->kind == N_ARRAY ||
      n->kind == N_FUNCTION || n->kind == N_STRING ||
      (n->kind == N_NUMBER && n->number != 0 && n->number != 1)) {
    source_diagnostic(n->source, at, "TS2872: this expression is always truthy");
  }
}

/* Coalescing checks depend on the expression form, even when control flow
 * knows a variable currently contains a literal. */
enum { MAYBE_NULLISH, ALWAYS_NULLISH, NEVER_NULLISH };

static int syntactic_nullishness(Node *value) {
  while (value->kind == N_CAST || value->kind == N_NON_NULL) {
    value = value->a;
  }
  switch (value->kind) {
  case N_NULL:
  case N_UNDEFINED:
    return ALWAYS_NULLISH;
  case N_CONDITIONAL: {
    int yes = syntactic_nullishness(value->b);
    return yes == syntactic_nullishness(value->c) ? yes : MAYBE_NULLISH;
  }
  case N_BINARY:
    if (!strcmp(value->text, "??") || !strcmp(value->text, "=") ||
        !strcmp(value->text, ",")) {
      return syntactic_nullishness(value->b);
    }
    if (!strncmp(value->text, "&&", 2) || !strncmp(value->text, "||", 2) ||
        !strncmp(value->text, "??", 2)) {
      return MAYBE_NULLISH;
    }
    return NEVER_NULLISH;
  case N_BOOL:
  case N_NUMBER:
  case N_BIGINT:
  case N_STRING:
  case N_ARRAY:
  case N_OBJECT:
  case N_REGEXP:
  case N_FUNCTION:
  case N_UNARY:
  case N_POSTFIX:
    return NEVER_NULLISH;
  default:
    return MAYBE_NULLISH;
  }
}

static void check_coalescing_operand(Node *left) {
  int result = syntactic_nullishness(left);
  if (result == ALWAYS_NULLISH) {
    source_diagnostic(left->source, left->start,
                      "TS2871: This expression is always nullish.");
  } else if (result == NEVER_NULLISH) {
    source_diagnostic(left->source, left->start,
                      "TS2869: Right operand of ?? is unreachable because the left "
                      "operand is never nullish.");
  }
}

/* Retain contextual parameter types while leaving the inferred return
 * type for the enclosing assertion or conditional to compare. */
static Type *parameter_context(Check *c, Type *expected) {
  if (!expected || expected->kind != ZX_FUNCTION) {
    return expected;
  }
  Type *signature = primitive(c, ZX_FUNCTION);
  *signature = *expected;
  signature->result = primitive(c, TYPE_ANY);
  return signature;
}

static void check_void_condition(Node *n, size_t at, Type *type) {
  if (type->kind == ZX_VOID && !nullish_parts(type)) {
    source_diagnostic(
        n->source, at,
        "TS1345: An expression of type void cannot be tested for truthiness.");
  }
}

void check_statement_condition(Check *c, Node *statement, Node *condition) {
  Type *value = check_expression(c, condition, NULL);
  size_t start = statement->name_start;
  /* Only parsed conditions have a source span. Exclude generated guards. */
  if (start) {
    check_truthiness(condition, start);
    check_void_condition(condition, start, value);
    if (statement->kind == N_IF) {
      check_callable_condition(statement, value);
    }
  }
}

/* The right operand observes the left on its short-circuit failure path. */
static Type *short_circuit_type(Frontend *f, Type *t, int nullish_only) {
  if (t->kind == TYPE_UNION) {
    return check_union(f, short_circuit_type(f, t->element, nullish_only),
                       short_circuit_type(f, t->result, nullish_only));
  }
  if (nullish_only) {
    return nullish_parts(t) ? t : NULL;
  }
  if (t->kind == TYPE_LITERAL) {
    int kind = frontend_kind(t);
    return (kind == ZX_STRING && !*t->name) ||
                   (kind == ZX_NUMBER && !strcmp(t->name, "0")) ||
                   (kind == ZX_BOOLEAN && !strcmp(t->name, "false"))
               ? t
               : NULL;
  }
  return t->kind == ZX_FUNCTION || t->kind == ZX_ARRAY || t->kind == ZX_OBJECT ? NULL
                                                                               : t;
}

/* The result of a conditional is discarded only when both alternatives
 * produce unused values, regardless of effects in the condition itself. */
static int unused_operand(Node *n) {
  switch (n->kind) {
  case N_FUNCTION:
    return 1;
  case N_CONDITIONAL:
    return unused_operand(n->b) && unused_operand(n->c);
  case N_BINARY:
    return !strcmp(n->text, ",") && unused_operand(n->b);
  case N_UNARY:
    return !strcmp(n->text, "-") || !strcmp(n->text, "+") || !strcmp(n->text, "!") ||
           !strcmp(n->text, "~") || !strcmp(n->text, "typeof");
  default:
    return n->kind == N_NUMBER || n->kind == N_BIGINT || n->kind == N_STRING ||
           n->kind == N_BOOL || n->kind == N_GET || n->kind == N_INDEX ||
           n->kind == N_NULL || n->kind == N_NAME || n->kind == N_UNDEFINED;
  }
}

static int boolean_condition(Node *n) {
  if (n->kind == N_BOOL) {
    return n->number ? 1 : -1;
  }
  if (n->kind == N_UNARY && !strcmp(n->text, "!")) {
    return -boolean_condition(n->a);
  }
  if (n->kind == N_BINARY && (!strcmp(n->text, "||") || !strcmp(n->text, "&&"))) {
    int first = boolean_condition(n->a);
    if (first == (!strcmp(n->text, "||") ? -1 : 1)) {
      return boolean_condition(n->b);
    }
    return first;
  }
  return 0;
}

static int const_assertion(Node *n) {
  return n->kind == N_CAST && n->annotation && n->annotation->text &&
         !strcmp(n->annotation->text, "const");
}

/* Const assertions depend on expression syntax, even when the operand
 * already has a literal type. Accessor literals lower to a descriptor. */
static int const_operand(Node *n) {
  switch (n->kind) {
  case N_OBJECT:
  case N_ARRAY:
  case N_STRING:
  case N_BOOL:
  case N_NUMBER:
  case N_BIGINT:
    return 1;
  case N_CAST:
    return n->a->kind == N_CALL && (n->a->flags & F_LITERAL_DESCRIPTOR);
  case N_BINARY:
    return n->flags & F_TEMPLATE;
  case N_UNARY:
    return (!strcmp(n->text, "-") &&
            (n->a->kind == N_NUMBER || n->a->kind == N_BIGINT)) ||
           (!strcmp(n->text, "+") && n->a->kind == N_NUMBER);
  case N_GET:
  case N_INDEX: {
    Type *receiver = n->a->type;
    return receiver && receiver->syntax && receiver->syntax->kind == N_TYPE_OBJECT &&
           (receiver->syntax->flags & F_ENUM);
  }
  default:
    return 0;
  }
}

static void add_computed_property(Check *c, Type *t, Type *key, Type *value,
                                  int protocol) {
  if (t->kind == TYPE_UNION) {
    add_computed_property(c, t->element, key, value, protocol);
    add_computed_property(c, t->result, key, value, protocol);
    return;
  }
  if (protocol >= 0) {
    t->disposal[protocol] = value;
  }
  if (key) {
    Type **slot = key->kind == TYPE_SYMBOL          ? &t->symbol_index
                  : frontend_kind(key) == ZX_NUMBER ? &t->number_index
                                                    : &t->element;
    *slot = check_union(c->frontend, *slot, value);
  }
}

/* A short circuit skips the rest of the chain. Add its undefined result
 * only at the boundary, leaving genuine nullable properties in intermediate
 * types so that a?.required.value and a?.optional.value stay distinct. */
Type *check_expression(Check *c, Node *n, Type *expected) {
  OptionalChain chain = {0}, *outer = c->chain;
  c->chain = &chain;
  Type *t = check_part(c, n, expected);
  c->chain = outer;
  leave_optional_chain(c, &chain);
  /* Reading an index signature normally exposes its concrete constraint.
   * When checking against a dependent slot, preserve the identity of a
   * matching receiver and key, including after a prior rejected write. */
  if (expected && expected->kind == TYPE_INDEXED && n && n->kind == N_INDEX &&
      n->a->type == expected->element && n->b->type == expected->result &&
      t->kind != TYPE_NEVER && t->kind != TYPE_ANY) {
    t = expected;
  }
  if (n && (n->kind == N_GET || n->kind == N_INDEX || n->kind == N_CALL) &&
      t->kind != TYPE_ANY && check_optional_descent(n)) {
    t = check_union(c->frontend, t, frontend_undefined(c->frontend));
    n->type = t;
  }
  return t;
}

/* Only arrows capture the script receiver. An ordinary function without
 * an explicit this parameter still needs the implicit-any diagnostic. */
static void script_receiver(Check *c, Node *n) {
  int arrow = 0;
  for (Scope *scope = c->scope; scope; scope = scope->parent) {
    if (scope->owner && scope->owner->kind == N_FUNCTION) {
      if (!(scope->owner->flags & F_ARROW)) {
        return;
      }
      arrow = 1;
    }
  }
  if (arrow) {
    source_diagnostic(
        n->source, n->start,
        "TS7041: The containing arrow function captures the global value of 'this'.");
  }
  n->symbol = frontend_find(c->frontend->builtins, "globalThis", 0);
}

static int global_this_operand(Node *n) {
  return n->kind == N_NAME && !strcmp(n->text, "this") && n->symbol &&
         n->symbol->builtin == FRONTEND_WINDOW_MEMBER;
}

static int unknown_global(Check *c, Node *receiver, const char *key) {
  Type *object = receiver->type;
  if (!object || !object->library_name || strcmp(object->library_name, "globalThis") ||
      !object->scope || frontend_javascript_source(receiver->source)) {
    return 0;
  }
  Symbol *s = frontend_find(object->scope, key, 0);
  if (!s) {
    return check_property(c->frontend, object, key) == NULL;
  }
  return s->scope != c->frontend->builtins && s->declaration &&
                 s->declaration->kind != N_FUNCTION && !(s->declaration->flags & F_VAR)
             ? 2
             : 0;
}

/* Only an instance inherits its base's private slots. Static private
 * declarations belong to the constructor that introduced them. */
static Node *private_shape(Type *receiver) {
  Node *shape = receiver->syntax;
  if (receiver->constructor && shape && shape->kind == N_FUNCTION) {
    shape = shape->annotation;
  }
  while (shape && (shape->kind == N_TYPE || shape->kind == N_INTERFACE)) {
    shape = shape->annotation;
  }
  return shape;
}

/* An interface can inherit a private slot through any of its bases. Those
 * slots are not ordinary object keys and must retain their declaring class. */
static Node *private_base_owner(Node *base, const char *name, unsigned depth) {
  if (!base || depth >= 128) {
    return NULL;
  }
  if (base->kind == N_TYPE_INTERSECTION) {
    Node *owner = private_base_owner(base->a, name, depth + 1);
    return owner ? owner : private_base_owner(base->b, name, depth + 1);
  }
  Node *shape = base->type ? base->type->syntax : NULL;
  if (shape && shape->kind == N_INTERFACE) {
    return private_base_owner(shape->a, name, depth + 1);
  }
  if (shape && shape->kind == N_TYPE_OBJECT && (shape->flags & F_CLASS)) {
    for (Node *key = shape->b; key; key = key->next) {
      if (!(key->flags & F_CONSTRUCT) && !strcmp(key->text, name)) {
        return shape;
      }
    }
    return private_base_owner(shape->c, name, depth + 1);
  }
  return NULL;
}

static Node *private_owner(Type *receiver, const char *name) {
  Node *shape = receiver->syntax;
  if (shape && shape->kind == N_INTERFACE) {
    return private_base_owner(shape->a, name, 0);
  }
  shape = private_shape(receiver);
  if (!shape || shape->kind != N_TYPE_OBJECT || !(shape->flags & F_CLASS)) {
    return NULL;
  }
  int constructor =
      receiver->constructor && receiver->syntax && receiver->syntax->kind == N_FUNCTION;
  for (Node *key = shape->b; key; key = key->next) {
    if (!!(key->flags & F_CONSTRUCT) == constructor && !strcmp(key->text, name)) {
      return shape;
    }
  }
  return constructor ? NULL : private_base_owner(shape->c, name, 0);
}

static void check_private_receiver(Check *c, Node *n, Type *receiver) {
  if (!n->declaring_class || receiver->kind == TYPE_ANY) {
    return;
  }
  if (receiver->kind == TYPE_UNION) {
    check_private_receiver(c, n, receiver->element);
    check_private_receiver(c, n, receiver->result);
    return;
  }
  if (receiver->syntax && receiver->syntax->kind == N_TYPE_PARAMETER &&
      receiver->element) {
    check_private_receiver(c, n, receiver->element);
    return;
  }
  Node *shape = private_shape(receiver);
  Node *owner = private_owner(receiver, n->text);
  /* Direct this accesses were already validated in their static or instance
   * context before lowering. A derived instance retains its base slots even
   * if it introduces another private member with the same spelling. */
  if ((n->items->kind == N_NAME && !strcmp(n->items->text, "this") &&
       check_same_class(shape, n->declaring_class)) ||
      check_same_class(owner, n->declaring_class) ||
      (!(receiver->constructor && receiver->syntax &&
         receiver->syntax->kind == N_FUNCTION) &&
       owner && check_derives_from(owner, n->declaring_class))) {
    return;
  }
  if (!owner) {
    source_diagnostic(n->source, n->name_start,
                      "TS2339: Property '%s' does not exist on this type.", n->text);
    return;
  }
  for (Scope *scope = c->scope; scope; scope = scope->parent) {
    if (check_same_class(enclosing_class(scope), owner)) {
      source_diagnostic(
          n->source, n->name_start,
          "TS18014: The property '%s' cannot be accessed here because it is shadowed "
          "by another private identifier with the same spelling.",
          n->text);
      return;
    }
  }
  source_diagnostic(
      n->source, n->name_start,
      "TS18013: Property '%s' is not accessible outside its declaring class.", n->text);
}

/* A direct assignment extends a local function. Its public property type
 * includes all writes, while flow records the last write on this path. */
static Symbol *function_member(Check *c, Type *object, const char *name) {
  if (object->kind != ZX_FUNCTION || object->constructor) {
    return NULL;
  }
  Symbol *field = object->properties;
  while (field && strcmp(field->name, name)) {
    field = field->next;
  }
  if (field && field->declaration && field->declaration->kind == N_GET) {
    return field;
  }
  Type *type = NULL;
  Node *declaration = NULL;
  for (FunctionMember *m = c->function_members; m; m = m->next) {
    if (m->function->type != object || strcmp(m->target->text, name)) {
      continue;
    }
    if (m->target->kind == N_NAME) {
      type = frontend_symbol_type(c->frontend, m->target->symbol);
      declaration = m->value;
      break;
    }
    if (!field) {
      Symbol *owner = frontend_resolve(m->target->a->symbol);
      Node *decl = owner->declaration;
      Type *value;
      if (decl->kind == N_BIND && decl->annotation &&
          (m->value->kind == N_STRING || m->value->kind == N_NUMBER ||
           m->value->kind == N_BOOL)) {
        value = frontend_literal(c->frontend, m->value,
                                 m->value->kind == N_STRING   ? ZX_STRING
                                 : m->value->kind == N_NUMBER ? ZX_NUMBER
                                                              : ZX_BOOLEAN);
      } else {
        value = frontend_widen(c->frontend,
                               frontend_infer(c->frontend, m->target->scope, m->value));
      }
      type = check_union(c->frontend, type, value);
      declaration = m->target;
    }
  }
  if (!declaration) {
    return NULL;
  }
  if (!field) {
    if (check_property(c->frontend, object, name)) {
      return NULL;
    }
    field = source_alloc(&c->frontend->arena, sizeof *field);
    field->name = name;
    field->next = object->properties;
    object->properties = field;
  }
  field->type = type;
  field->declaration = declaration;
  return field;
}

static void check_constructor_read(Check *c, Node *access, Type *type) {
  Node *fn = c->execution ? c->execution->owner : NULL;
  if (!fn || fn->kind != N_FUNCTION || !(fn->flags & F_CLASS) || !fn->annotation ||
      !access->name_start || c->unreachable || access == c->write_target ||
      c->execution == c->skip_constructor_reads || check_assigned(c, access) ||
      permits_unassigned(type, frontend_undefined(c->frontend))) {
    return;
  }
  Node *slot = check_private_access(access);
  if (slot && (slot->kind == N_CALL || slot->kind == N_NAME)) {
    if (slot->kind == N_CALL &&
        (slot->items->kind != N_NAME || strcmp(slot->items->text, "this"))) {
      return;
    }
    for (Node *key = fn->annotation->b; key; key = key->next) {
      if (key->annotation && !strcmp(key->text, slot->text)) {
        source_diagnostic(slot->source, slot->name_start,
                          "TS2565: Property '%s' is used before being assigned.",
                          slot->text);
        break;
      }
    }
    return;
  }
  if (!access->a || access->a->kind != N_NAME || strcmp(access->a->text, "this")) {
    return;
  }
  for (Node *field = fn->annotation->items; field; field = field->next) {
    if (field->text && !strcmp(field->text, access->text) && field->annotation &&
        !field->b && !field->c &&
        !(field->flags & (F_DEFINITE | F_OPTIONAL | F_AMBIENT | F_ABSTRACT |
                          F_PARAMETER_PROPERTY | F_TYPE_ONLY | F_METHOD_NAME))) {
      source_diagnostic(access->source, access->name_start,
                        "TS2565: Property '%s' is used before being assigned.",
                        access->text);
      return;
    }
  }
}

static void check_function_member_read(Check *c, Node *access, Type *object) {
  Symbol *field = function_member(c, object, access->text);
  if (!field || field->declaration->kind != N_GET || access->a->kind != N_NAME ||
      !access->a->symbol || access->a->symbol != field->declaration->a->symbol ||
      c->unreachable || check_assigned(c, access) ||
      permits_unassigned(field->type, frontend_undefined(c->frontend))) {
    return;
  }
  for (Scope *scope = c->scope; scope; scope = scope->parent) {
    if (scope == access->a->symbol->scope) {
      source_diagnostic(access->source, access->name_start,
                        "TS2565: Property '%s' is used before being assigned.",
                        access->text);
      break;
    }
    if (scope == c->execution) {
      break;
    }
  }
}

/* Two open tuples can have identical element bounds but independent lengths
 * and contents. Compare their variadic binders before erasing those bounds. */
static int same_variadic_spreads(Node *source, Node *target) {
  if (!target || target->kind != N_TYPE_TUPLE || !source->items) {
    return 0;
  }
  Node *a = source->items, *b = target->items;
  for (; a && b; a = a->next, b = b->next) {
    if (a->kind != N_TYPE_TUPLE_ITEM || b->kind != N_TYPE_TUPLE_ITEM ||
        !(a->flags & F_REST) || !(b->flags & F_REST) || !a->a || !b->a || !a->a->type ||
        !b->a->type) {
      return 0;
    }
    Node *parameter = a->a->type->syntax;
    if (!parameter || parameter->kind != N_TYPE_PARAMETER ||
        parameter != b->a->type->syntax) {
      return 0;
    }
  }
  return !a && !b;
}

/* Spread elements can contribute zero or many positions. Compare the
 * resulting tuple first, then locate incompatible positions on the source
 * expressions. A length mismatch belongs to the enclosing assignment. */
static Type *spread_result(Check *c, Node *array, Node *tuple, Type *expected) {
  Type *source = frontend_type(c->frontend, c->scope, tuple);
  if (source->rest && !source->required) {
    if (same_variadic_spreads(tuple, expected->syntax)) {
      return expected;
    }
    /* An open spread alone supplies no fixed slot to diagnose. */
    Type *result = primitive(c, ZX_ARRAY);
    result->element = source->element;
    result->readonly_array = source->readonly_array;
    return result;
  }
  if (check_assignable(source, expected, 0)) {
    return source;
  }
  int diagnosed = 0;
  size_t index = 0;
  Node *slot = tuple->items;
  Type *open = NULL;
  for (Node *item = array->items; item; item = item->next, index++) {
    if (slot && slot->kind == N_TYPE_TUPLE_ITEM && (slot->flags & F_REST)) {
      /* Every later position may be supplied by the spread or its suffix. */
      for (; slot; slot = slot->next) {
        open = check_union(c->frontend, open, slot->type);
      }
    }
    Type *actual = open ? open : slot ? slot->type : frontend_undefined(c->frontend);
    slot = slot ? slot->next : NULL;
    Type *target = expected->element;
    if (expected->kind == ZX_OBJECT ||
        (expected->syntax && expected->syntax->kind == N_TYPE_TUPLE)) {
      char key[32];
      snprintf(key, sizeof key, "%zu", index);
      target = check_declared_member(expected, key)
                   ? check_property(c->frontend, expected, key)
                   : NULL;
      if (expected->rest && index + 1 >= expected->arity) {
        target = NULL;
      }
    }
    if (target && !check_assignable(actual, target, 0)) {
      require_type(item, actual, target);
      diagnosed = 1;
    }
  }
  return diagnosed ? expected : source;
}

/* A function installed on a prototype receives the instance for both
 * direct writes and short-circuiting assignments. */
static Type *assignment_context(Check *c, Node *n, Type *target) {
  if (!target || n->b->kind != N_FUNCTION || !(n->b->flags & F_ORDINARY_FUNCTION) ||
      (n->a->kind != N_GET && n->a->kind != N_INDEX)) {
    return target;
  }
  Node *base = n->a->a;
  if (target->kind == TYPE_ANY && base->type && base->type->kind == TYPE_ANY) {
    Type *context = primitive(c, ZX_FUNCTION);
    *context = *frontend_infer(c->frontend, c->scope, n->b);
    context->receiver = base->type;
    context->implicit_receiver = 0;
    return context;
  }
  if (target->kind == ZX_FUNCTION && (!target->receiver || target->implicit_receiver) &&
      base->kind == N_GET && !strcmp(base->text, "prototype") && base->type &&
      base->type->syntax && (base->type->syntax->flags & F_CLASS)) {
    Type *context = primitive(c, ZX_FUNCTION);
    *context = *target;
    context->receiver = base->type;
    context->implicit_receiver = 0;
    return context;
  }
  return target;
}

static Type *check_part(Check *c, Node *n, Type *expected) {
  if (!n) {
    return primitive(c, ZX_VOID);
  }
  Scope *previous = c->scope;
  if (n->scope) {
    c->scope = n->scope;
  }
  if (n->kind == N_NAME && (n->flags & F_GENERATOR) && !strcmp(n->text, "#sent")) {
    Type *input = iterator_input(c->frontend, c->yield_context);
    if (!input) {
      source_diagnostic(n->source, n->start,
                        "TS7057: 'yield' implicitly results in an 'any' type because "
                        "its containing generator lacks a return-type annotation.");
    }
    c->scope = previous;
    return n->type = input ? input : primitive(c, TYPE_ANY);
  }
  /* `value!` is the same location as `value`, but its type is narrower. */
  Narrow *fact = n->kind == N_NON_NULL ? NULL : check_fact(c, n);
  Type *t = fact ? fact->type : NULL;
  n->loose = 0;
  n->narrowed = 0;
  if (t) {
    if (n->kind == N_NAME && n->symbol) {
      Type *declared =
          check_var_read(c, n, frontend_symbol_type(c->frontend, n->symbol));
      t = array_read(c, n, t, declared);
    } else if (n->kind == N_GET || n->kind == N_INDEX) {
      /* A known member type does not bypass the read of its receiver. */
      Type *receiver = check_part(c, n->a, NULL);
      if (!(n->flags & F_OPTIONAL) && nullish_parts(receiver)) {
        present_operand(c, n->a, n->start, receiver);
      }
      /* A previous failed lookup supplies any for recovery, but it does
       * not declare a property on later reads of the same receiver. */
      if (n->kind == N_GET &&
          (receiver->kind == TYPE_NEVER ||
           (t->kind == TYPE_ANY &&
            (receiver->kind == ZX_OBJECT || receiver->kind == TYPE_UNION) &&
            !check_property(c->frontend, receiver, n->text)))) {
        t = property(c, n, receiver, n->text);
      }
      if (n->kind == N_INDEX) {
        check_expression(c, n->b, NULL);
      }
    }
    check_doubt(c, n, fact->since, NULL, NULL);
    n->type = t;
    c->scope = previous;
    return t;
  }
  switch (n->kind) {
  case N_STRING:
    t = literal(c, n, ZX_STRING);
    break;
  case N_REGEXP:
    t = frontend_regexp(c->frontend);
    break;
  case N_BIGINT:
    t = frontend_javascript_source(n->source) ? frontend_bigint(c->frontend)
                                              : literal(c, n, TYPE_BIGINT);
    break;
  case N_NUMBER:
    t = literal(c, n, ZX_NUMBER);
    break;
  case N_BOOL:
    t = literal(c, n, ZX_BOOLEAN);
    break;
  case N_NULL:
    t = primitive(c, ZX_NULL);
    break;
  case N_YIELD:
    /* Valid generator bodies have already been lowered. An erroneous yield
     * has no usable result type for a contextual assignability check. */
    t = primitive(c, TYPE_ANY);
    break;
  case N_UNDEFINED:
    t = frontend_undefined(c->frontend);
    break;
  case N_NAME:
    n->type = NULL;
    /* Inference diagnoses unbound this, including through an arrow. A
     * lowered class receiver or private field can already have a symbol,
     * and a namespace receiver is diagnosed only by the checker. */
    if ((c->implicit_this && check_private_access(n)) ||
        (((c->implicit_this && n->symbol) || (n->flags & F_NAMESPACE)) &&
         !strcmp(n->text, "this"))) {
      source_diagnostic(
          n->source, n->start,
          "TS2683: 'this' implicitly has type 'any' without an annotation.");
      t = primitive(c, TYPE_ANY);
      break;
    }
    if (!n->symbol && !c->external_module && !strcmp(n->text, "this") &&
        !frontend_javascript_source(n->source)) {
      script_receiver(c, n);
    }
    declared_function(c, n);
    t = frontend_infer(c->frontend, c->scope, n);
    if (c->external_module && !n->symbol && t->kind == ZX_VOID &&
        !strcmp(n->text, "this")) {
      /* Module receivers have no runtime binding. */
      n->kind = N_UNDEFINED;
      break;
    }
    t = check_var_read(c, n, t);
    if (check_private_access(n)) {
      check_constructor_read(c, n, t);
    }
    t = array_read(c, n, NULL, t);
    break;
  case N_FUNCTION: {
    Frontend *f = c->frontend;
    FlowChange *change = f->flow_change;
    uint32_t turn = f->flow_turn;
    int runs_now = c->invocation && c->invocation->function == n;
    if (!runs_now) {
      check_changes(c, NULL, 0); /* Anything can run before the function does. */
    }
    t = function(c, n, expected);
    if (!runs_now) {
      f->flow_change = change;
      f->flow_turn = turn;
    }
    break;
  }
  case N_ARRAY: {
    if (n->b) {
      t = frontend_template_strings(c->frontend);
      break;
    }
    int hint_only = expected && expected == c->context_only;
    int union_context = expected && expected->kind == TYPE_UNION;
    expected = strip_nullish(c->frontend, expected);
    /* A union of tuples supplies a union of contextual types at each
     * position. Check correlations on the complete source tuple. */
    int tuple_union =
        expected && expected->kind == TYPE_UNION && check_tuple_alternatives(expected);
    if (expected && expected->kind == TYPE_UNION && !tuple_union) {
      Type *only = NULL;
      if (array_members(expected, &only) == 1) {
        expected = only;
      }
    }
    Type *element = expected && expected->kind == ZX_ARRAY ? expected->element
                    : expected && expected->kind == ZX_OBJECT
                        ? frontend_iteration_element(c->frontend, expected)
                        : NULL,
         *inferred = NULL;
    if (!element && expected && expected->kind == ZX_OBJECT) {
      element = expected->number_index;
    }
    int contextual_tuple =
        element && expected->syntax && expected->syntax->kind == N_TYPE_TUPLE;
    Node *position = contextual_tuple ? expected->syntax->items : NULL;
    size_t remaining =
        contextual_tuple && expected->rest_tail ? argument_count(n->items) : 0;
    int invalid_position = 0;
    /* A structural target declaring position zero also provides a tuple
     * context. Sparse later properties supply only their own element type. */
    int positional = 0;
    if (expected && expected->kind == ZX_OBJECT) {
      for (Symbol *p = expected->properties; p; p = p->next) {
        if (!strcmp(p->name, "0")) {
          positional = 1;
          break;
        }
      }
    }
    int spread_context = 0;
    if (!union_context && expected && (expected->kind == ZX_ARRAY || positional)) {
      for (Node *item = n->items; item; item = item->next) {
        spread_context |= !!(item->flags & F_SPREAD);
      }
    }
    size_t offset = 0;
    Node *tuple = contextual_tuple || tuple_union || positional || c->const_context ||
                          spread_context
                      ? source_node(n->source, N_TYPE_TUPLE, n->start)
                      : NULL;
    if (tuple && c->const_context &&
        (!expected || expected->kind != ZX_ARRAY ||
         frontend_readonly_array(expected))) {
      tuple->flags |= F_READONLY;
    }
    Node **tail = tuple ? &tuple->items : NULL;
    for (Node *item = n->items; item; item = item->next) {
      if (item->flags & F_SPREAD) {
        Type *spread = check_expression(c, item->a, tuple ? NULL : expected);
        Type *item_element = implicit_iteration(c, spread, item->a, 2764);
        if (!item_element) {
          source_error(item->source, item->a->start,
                       "TS2488: spread requires an iterable");
        }
        if (spread_context) {
          if (spread->kind == ZX_ARRAY && spread->syntax &&
              spread->syntax->kind == N_TYPE_TUPLE) {
            for (Node *slot = spread->syntax->items; slot; slot = slot->next) {
              *tail = source_node(item->source, slot->kind, item->start);
              (*tail)->flags = slot->flags;
              (*tail)->type = slot->type;
              if (slot->kind == N_TYPE_TUPLE_ITEM && (slot->flags & F_REST)) {
                (*tail)->a = slot->a;
              }
              tail = &(*tail)->next;
              position = position ? position->next : NULL;
              offset++;
            }
          } else {
            *tail = source_node(item->source, N_TYPE_TUPLE_ITEM, item->start);
            (*tail)->flags = F_REST;
            (*tail)->type = item_element;
            tail = &(*tail)->next;
            position = NULL;
          }
          continue;
        }
        require_type(item, item_element, element);
        inferred = check_union(c->frontend, inferred,
                               frontend_widen(c->frontend, item_element));
        position = tuple = NULL;
        continue;
      }
      /* A middle rest consumes only the slots before the fixed suffix. */
      if (remaining && !spread_context && position) {
        if (remaining == expected->rest_tail && position->kind == N_TYPE_TUPLE_ITEM &&
            (position->flags & F_REST)) {
          position = position->next;
        }
        remaining--;
      }
      Type *target = position                    ? position->type
                     : tuple && contextual_tuple ? expected->result
                                                 : element;
      if (tuple && tuple_union) {
        target = frontend_index_type(c->frontend, expected, offset++);
      } else if (tuple && positional) {
        char key[32];
        snprintf(key, sizeof key, "%zu", offset++);
        target = check_context_property(c->frontend, expected, key);
      }
      /* Indexing a union containing a fixed tuple gives undefined beyond
       * its end. Diagnose incompatible extras at the element itself. */
      int excess = union_context && tuple && contextual_tuple && !target;
      if (excess) {
        target = frontend_undefined(c->frontend);
      }
      Type *value = check_expression(c, item, target);
      /* A non-union rest is checked against the entire tuple. It has no
       * separate fixed property for an element diagnostic. */
      int rest = !union_context && tuple && contextual_tuple && expected->rest &&
                 (!position ||
                  (position->kind == N_TYPE_TUPLE_ITEM && (position->flags & F_REST)));
      if (!rest && !spread_context && !hint_only) {
        /* Async delegation awaits the elements of a synchronous array. */
        Type *actual = (n->flags & F_GENERATOR) && (n->flags & F_ASYNC)
                           ? frontend_awaited(c->frontend, value)
                           : value;
        require_type(n->flags & F_GENERATOR ? n : item, actual, target);
      }
      int invalid = !spread_context && tuple && target && !hint_only &&
                    !check_assignable(value, target, 0);
      if (excess && invalid) {
        continue;
      }
      if (tuple) {
        *tail = source_node(n->source, N_TYPE_NAME, item->start);
        /* An invalid member already has its own diagnostic. Preserve the
         * position for length checking without cascading to the whole tuple. */
        invalid_position |= invalid && !rest;
        (*tail)->type = invalid && invalid_position ? target
                        : !c->const_context && target && target->kind == TYPE_UNKNOWN
                            ? frontend_widen(c->frontend, value)
                            : value;
        tail = &(*tail)->next;
        if (position && !(remaining && position->kind == N_TYPE_TUPLE_ITEM &&
                          (position->flags & F_REST))) {
          position = position->next;
        }
      }
      inferred = check_union(c->frontend, inferred,
                             c->const_context || const_assertion(item)
                                 ? value
                                 : frontend_widen(c->frontend, value));
    }
    if (tuple) {
      t = spread_context ? spread_result(c, n, tuple, expected)
                         : frontend_type(c->frontend, c->scope, tuple);
      break;
    }
    t = primitive(c, ZX_ARRAY);
    if (!element && !c->const_context) {
      element = frontend_literal_candidates(c->frontend, c->scope, n->items);
    }
    t->element = element ? element : inferred ? inferred : primitive(c, TYPE_ANY);
    break;
  }
  case N_OBJECT: {
    int context_only = expected && expected == c->context_only;
    Node *excess = NULL;
    const char *excess_name = NULL;
    int conflict = 0;
    int has_spread = 0, dynamic = 0;
    for (Node *entry = n->items; entry; entry = entry->next) {
      has_spread |= !!(entry->flags & F_SPREAD);
      if (c->const_context && !(entry->flags & F_SPREAD)) {
        entry->flags |= F_READONLY;
        /* Literal methods share a synthetic receiver containing even the
         * properties declared after the method. Explicit this types stand. */
        Node *fn = entry->a;
        Node *self = fn && fn->kind == N_FUNCTION ? fn->items : NULL;
        if (self && self->start == fn->start && self->a->kind == N_NAME &&
            !strcmp(self->a->text, "this") && self->annotation &&
            self->annotation->kind == N_TYPE_OBJECT) {
          for (Node *field = self->annotation->items; field; field = field->next) {
            field->flags |= F_READONLY;
          }
        }
      }
    }
    Type *context = literal_context(c, n, expected);
    t = primitive(c, ZX_OBJECT);
    if (!n->items) {
      t->syntax = n;
    }
    for (Node *p = n->items; p; p = p->next) {
      if (p->flags & F_SPREAD) {
        // Object literals in a spread still receive contextual field types.
        // Extra keys are allowed and the final object determines which fields
        // are required, since later properties may override the spread.
        Check source = *c;
        source.context_only = context;
        Type *spread = check_expression(&source, p->a, context);
        if (spread->kind == TYPE_ANY && p->a->kind == N_NAME && p->a->symbol &&
            p->a->symbol->declaration && p->a->symbol->declaration->annotation &&
            check_tracks_assignment(p->a->symbol->declaration)) {
          spread = frontend_symbol_type(c->frontend, p->a->symbol);
        }
        c->flow = source.flow;
        if (frontend_kind(spread) != ZX_OBJECT) {
          p->flags |= F_OPTIONAL;
        }
        dynamic |= spread->kind == TYPE_ANY;
        t = check_object_spread(c, n, p, t, spread);
        continue;
      }
      if (p->b) {
        Type *key = p->flags & F_METHOD_NAME ? check_member_name(c, p->b, NULL)
                                             : check_expression(c, p->b, NULL);
        if (p->b->kind == N_BINARY && !strcmp(p->b->text, ",") &&
            !(p->b->flags & F_ARROW)) {
          source_range_diagnostic(
              p->source, p->b->start, p->end,
              "TS1171: A comma expression is not allowed in a computed property name.");
        }
        if (!frontend_property_key(key)) {
          source_diagnostic(p->source, p->start,
                            "TS2464: invalid computed property key");
        }
        if (p->b->kind != N_STRING) {
          const char *name = frontend_symbol_key(c->frontend, p->b);
          /* A key of one literal type names its property. */
          int literal = !name && object_key(p) != NULL;
          if (literal) {
            name = object_key(p);
            for (Node *prior = n->items; prior != p; prior = prior->next) {
              const char *spelled = prior->flags & F_SPREAD ? NULL : object_key(prior);
              if (!(n->flags & F_ENUM) && spelled &&
                  !((prior->flags | p->flags) & F_METHOD_NAME) &&
                  !strcmp(spelled, name)) {
                source_diagnostic(p->source, p->start,
                                  "TS1117: Duplicate property '%s' in object literal.",
                                  name);
                break;
              }
            }
          } else if (name) {
            for (Node *prior = n->items; prior != p; prior = prior->next) {
              if (prior->b &&
                  frontend_builtin(prior->b) == ZX_BUILTIN_WELL_KNOWN_SYMBOL &&
                  !strcmp(prior->b->text, p->b->text)) {
                source_diagnostic(p->source, p->start,
                                  "TS1117: Duplicate property '%s' in object literal.",
                                  name);
                break;
              }
            }
          }
          if (key->kind == TYPE_SYMBOL && context &&
              (name || (p->b->kind == N_GET && p->b->a->kind == N_NAME))) {
            int matched = 0;
            for (Symbol *member = context->properties; member; member = member->next) {
              Node *expr = member->declaration ? member->declaration->d : NULL;
              if ((name && !strcmp(member->name, name)) ||
                  (p->b->kind == N_GET && expr && expr->kind == N_GET &&
                   expr->a->kind == N_NAME && expr->a->symbol == p->b->a->symbol &&
                   !strcmp(expr->text, p->b->text))) {
                size_t before = c->frontend->arena.diagnostic_count;
                Type *value = check_expression(c, p->a, member->type);
                if (!check_assignable(value, member->type, 0)) {
                  if (before == c->frontend->arena.diagnostic_count) {
                    require_initializer(c, p, p->a, value, member->type);
                  }
                  value = member->type;
                  conflict = 1;
                }
                Symbol *prop = source_alloc(&c->frontend->arena, sizeof *prop);
                *prop = *member;
                prop->type = value;
                check_object_property(c, t, prop);
                add_computed_property(c, t, NULL, value, frontend_disposal_key(p->b));
                matched = 1;
                break;
              }
            }
            if (matched) {
              continue;
            }
          }
          Type *target = context ? check_index(c->frontend, context, key) : NULL;
          Type *value = frontend_widen(c->frontend, check_expression(c, p->a, target));
          if (name) {
            if (literal) {
              if (!context_only && !excess && excess_field(context, target)) {
                excess = p;
                excess_name = name;
              }
            } else if (context && context->kind == ZX_OBJECT && context->properties &&
                       !target && !context->library_name && !context_only) {
              source_diagnostic(p->source, p->start,
                                "TS2353: Unknown property %s in object literal.", name);
            }
            Symbol *prop = source_alloc(&c->frontend->arena, sizeof *prop);
            prop->name = name;
            prop->declaration = p;
            prop->type = value;
            check_object_property(c, t, prop);
          }
          add_computed_property(c, t, name ? NULL : key, value,
                                frontend_disposal_key(p->b));
          continue;
        }
      }
      /* The parser supplies explicit fields on the shared implicit receiver.
       * Complete it with the enumerable fields contributed by spreads. */
      Node *self = has_spread && p->a->kind == N_FUNCTION ? p->a->items : NULL;
      if (self && self->start == p->a->start && self->a->kind == N_NAME &&
          !strcmp(self->a->text, "this") && self->annotation &&
          self->annotation->kind == N_TYPE_OBJECT && t->kind == ZX_OBJECT) {
        Type *receiver = frontend_type(c->frontend, c->scope, self->annotation);
        for (Symbol *field = t->properties; field; field = field->next) {
          if (!check_declared_member(receiver, field->name)) {
            Symbol *copy = source_alloc(&c->frontend->arena, sizeof *copy);
            *copy = *field;
            copy->next = receiver->properties;
            receiver->properties = copy;
          }
        }
      }
      Type *target = check_context_property(c->frontend, context, p->text);
      if (!context_only && !excess && excess_field(context, target)) {
        excess = p;
        excess_name = p->text;
      }
      /* A WebIDL dictionary can contain callbacks, just like an interface. */
      if (!target && context && context->kind == TYPE_ANY && context->name &&
          !strcmp(context->name, "WebIDL")) {
        target = context;
      }
      /* ThisType reaches nested descriptors. Select the contextual branch
       * by literal kind, but still validate against the entire property. */
      Type *declared = target;
      if (context && context->kind == ZX_OBJECT && target &&
          ((context->receiver && p->a->kind == N_OBJECT) ||
           (p->a->kind == N_FUNCTION && !(p->a->flags & F_ARROW)))) {
        Type *part =
            target->kind == TYPE_UNION ? strip_nullish(c->frontend, target) : target;
        if (context->receiver && part && part->kind == TYPE_UNION) {
          Type *a = part->element, *b = part->result;
          if ((a->kind == ZX_FUNCTION && b->kind == ZX_OBJECT) ||
              (b->kind == ZX_FUNCTION && a->kind == ZX_OBJECT)) {
            part = (p->a->kind == N_FUNCTION) == (a->kind == ZX_FUNCTION) ? a : b;
          }
        }
        if (part && p->a->kind == N_OBJECT && context->receiver &&
            part->kind == ZX_OBJECT && !part->receiver) {
          target = primitive(c, ZX_OBJECT);
          *target = *part;
          target->receiver = context->receiver;
        } else if (part && p->a->kind == N_FUNCTION && part->kind == ZX_FUNCTION &&
                   (!part->receiver || part->implicit_receiver)) {
          target = primitive(c, ZX_FUNCTION);
          *target = *part;
          target->receiver = context->receiver ? context->receiver : context;
          target->implicit_receiver = 0;
        }
      }
      if (context_only && p->a->kind == N_FUNCTION) {
        target = parameter_context(c, strip_nullish(c->frontend, target));
      }
      Type *value = check_expression(c, p->a, target);
      target = declared;
      if (!context_only && !has_spread && target &&
          !check_assignable(value, target, 0)) {
        conflict = 1;
        if (value->constructor && context && context->element && !context->properties &&
            target->kind == ZX_OBJECT && target->properties) {
          Type statics = *value;
          statics.kind = ZX_OBJECT;
          if (!check_missing_properties(p->a, &statics, target)) {
            require_type(p, value, target);
          }
        } else {
          require_initializer(c, p, p->a, value, target);
        }
      }
      Symbol *prop = source_alloc(&c->frontend->arena, sizeof *prop);
      prop->name = p->text;
      if (c->const_context || !strncmp(p->text, "[Symbol.", 8)) {
        prop->declaration = p;
      }
      prop->type = target || c->const_context || const_assertion(p->a)
                       ? value
                       : frontend_widen(c->frontend, value);
      check_object_property(c, t, prop);
    }
    /* A later spread can replace an explicit field. Validate only the
     * surviving initializer after all spread shapes have been checked. */
    if (!context_only && has_spread) {
      for (Node *entry = n->items; entry; entry = entry->next) {
        if (!(entry->flags & F_SPREAD) && (!entry->b || entry->b->kind == N_STRING) &&
            !check_object_overwritten(c->frontend, entry)) {
          Type *field = check_context_property(c->frontend, context, entry->text);
          if (field && !check_assignable(entry->a->type, field, 0)) {
            conflict = 1;
            require_initializer(c, entry, entry->a, entry->a->type, field);
          }
        }
      }
    }
    /* Incompatible known fields take precedence over excess keys. Finish
     * checking the literal so later reads see its actual properties. */
    if (excess && !conflict) {
      source_diagnostic(excess->source, excess->start,
                        "TS2353: unknown property %s in object literal", excess_name);
    }
    if (dynamic && !context) {
      t = primitive(c, TYPE_ANY); /* The spread may have added any member. */
    }
    break;
  }
  case N_GET: {
    /* A namespace's exported variables are available inside its body
     * before the synthesized export object has been constructed. */
    Node *owner =
        n->a->kind == N_NAME && n->a->symbol ? n->a->symbol->declaration : NULL;
    if (owner && (owner->flags & F_NAMESPACE) && owner->kind == N_BIND && owner->b &&
        owner->b->kind == N_CALL) {
      Node *factory = owner->b->a;
      Symbol *local = frontend_find(c->scope, n->text, 0);
      Node *decl = local ? local->declaration : NULL;
      if (decl && decl->kind == N_BIND && (decl->flags & F_EXPORT) &&
          (local->scope->owner == factory || local->scope->owner == factory->a)) {
        Scope *scope = c->scope;
        while (scope && scope != local->scope && scope != c->execution) {
          scope = scope->parent;
        }
        t = scope == local->scope && !decl->annotation && decl->b &&
                    n->start >= decl->b->start && n->start < decl->end
                ? circular_initializer(c, local)
                : frontend_symbol_type(c->frontend, local);
        break;
      }
    }
    if (n->flags & F_PRIVATE) {
      Type *receiver = check_part(c, n->a, NULL);
      if (receiver->kind == TYPE_UNKNOWN) {
        present_operand(c, n->a, n->a->start, receiver);
      }
      if (private_owner(receiver, n->text)) {
        source_diagnostic(
            n->source, n->name_start,
            "TS18013: Property '%s' is not accessible outside its declaring class.",
            n->text);
      } else if ((receiver->kind == TYPE_ANY || receiver->kind == TYPE_UNKNOWN) &&
                 !(n->flags & F_CLASS)) {
        source_diagnostic(
            n->source, n->name_start,
            "TS18016: Private identifiers are not allowed outside class bodies.");
      } else {
        source_diagnostic(n->source, n->name_start,
                          "TS2339: Property '%s' does not exist on this type.",
                          n->text);
      }
      t = primitive(c, TYPE_ANY);
      break;
    }
    double constant;
    if (frontend_math_constant(n, &constant)) {
      t = primitive(c, ZX_NUMBER);
      break;
    }
    t = frontend_builtin_function(c->frontend, n);
    if (t) {
      Type *known_receiver = check_known(c, n->a);
      if (!known_receiver || known_receiver->kind != TYPE_NEVER) {
        break;
      }
    }
    Node *saved = c->array_target;
    if (!strcmp(n->text, "length")) {
      c->array_target = n->a;
    }
    Type *object = c->receiver == n->a ? c->receiver_type : check_part(c, n->a, NULL);
    c->array_target = saved;
    narrow_optional_chain(c, n);
    /* Synthetic lookups added while lowering a class have no source member. */
    int missing_global = n->name_start ? unknown_global(c, n->a, n->text) : 0;
    if (missing_global) {
      if (missing_global == 2) {
        source_diagnostic(n->source, n->name_start,
                          "TS2339: Property '%s' does not exist on typeof globalThis.",
                          n->text);
      } else {
        source_diagnostic(n->source, n->name_start,
                          "TS7017: Element implicitly has an 'any' type because type "
                          "'typeof globalThis' has no index signature.");
      }
      t = primitive(c, TYPE_ANY);
      break;
    }
    if (object->kind == TYPE_ANY) {
      Type *declared = declared_read(c, n->a, object);
      if (declared->kind == TYPE_UNION && n->a->kind == N_NAME &&
          (n->a->flags & F_UNASSIGNED_READ)) {
        object = declared;
      }
      Type *field = check_property(c->frontend, declared, n->text);
      if (field && field->kind == ZX_ARRAY) {
        t = field;
        break;
      }
    }
    int optional = (n->flags & F_OPTIONAL) != 0;
    if (optional) {
      object = strip_nullish(c->frontend, object);
      object = object ? object : primitive(c, TYPE_NEVER);
    }
    check_function_member_read(c, n, object);
    t = property(c, n, object, n->text);
    check_constructor_read(c, n, t);
    if (!c->const_context) {
      t = frontend_member_value(c->frontend, object, t);
    }
    break;
  }
  case N_INDEX: {
    Type *object = check_part(c, n->a, NULL);
    narrow_optional_chain(c, n);
    Node *map = object->syntax;
    Type *key_context =
        map && map->kind == N_PROPERTY && (map->flags & F_MAPPED) && map->d
            ? map->d->type
            : NULL;
    Type *key = check_expression(c, n->b, key_context);
    object = declared_read(c, n->a, object);
    if (well_known_symbol_access(n)) {
      t = primitive(c, TYPE_SYMBOL);
      break;
    }
    const char *intrinsic_key = frontend_symbol_key(c->frontend, n->b);
    if (intrinsic_key && !strcmp(intrinsic_key, "[Symbol.hasInstance]") &&
        frontend_builtin(n->a) >= 0) {
      t = frontend_symbol_member(c->frontend, frontend_untyped_function(c->frontend),
                                 intrinsic_key);
      break;
    }
    if (intrinsic_key && !strcmp(intrinsic_key, "[Symbol.species]")) {
      int id = frontend_builtin(n->a), op;
      int view = frontend_view_call(n->a, &op);
      if (id == ZX_BUILTIN_ARRAY || id == ZX_BUILTIN_MAP || id == ZX_BUILTIN_SET ||
          id == FRONTEND_REGEXP || id == FRONTEND_PROMISE ||
          (view && zx_buffer_kind(view))) {
        t = object->kind == TYPE_UNKNOWN ? frontend_untyped_function(c->frontend)
                                         : object;
        break;
      }
    }
    if (object->kind == TYPE_UNKNOWN && !object->syntax && !(n->flags & F_OPTIONAL) &&
        frontend_builtin(n->a) < 0) {
      source_diagnostic(n->source, n->start,
                        n->a->kind == N_NAME || n->a->kind == N_GET
                            ? "TS18046: The value is of type 'unknown'."
                            : "TS2571: Object is of type 'unknown'.");
      t = primitive(c, TYPE_ANY);
      break;
    }
    if (n->b->kind == N_STRING && unknown_global(c, n->a, n->b->text)) {
      source_diagnostic(n->source, n->start,
                        "TS7053: Element implicitly has an 'any' type because this key "
                        "cannot index 'typeof globalThis'.");
      t = primitive(c, TYPE_ANY);
      break;
    }
    int optional = (n->flags & F_OPTIONAL) != 0;
    /* A nullable generic receiver must be checked against its constraint.
     * Keep non-null generic pairs symbolic so the read still has type T[K]. */
    if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element &&
        nullish_parts(object->element)) {
      Type *bound = object->element;
      if (!optional) {
        present_operand(c, n->a, n->start, bound);
      }
      Type *present = strip_nullish(c->frontend, bound);
      if (!present) {
        t = primitive(c, TYPE_ANY);
        break;
      }
      Type *refined = primitive(c, object->kind);
      *refined = *object;
      refined->element = present;
      object = refined;
    } else if (!optional && nullish_parts(object)) {
      object = present_operand(c, n->a, n->start, object);
      if (!object) {
        t = primitive(c, TYPE_ANY);
        break;
      }
    }
    if (optional) {
      object = strip_nullish(c->frontend, object);
      if (!object) {
        t = primitive(c, TYPE_NEVER);
        break;
      }
    }
    int kind = frontend_kind(object);
    if (kind == ZX_STRING || kind == ZX_ARRAY) {
      const char *symbol = frontend_symbol_key(c->frontend, n->b);
      t = frontend_symbol_member(c->frontend, object, symbol);
      if (t) {
        break;
      }
      /* Numeric literal keys and their canonical string forms address the
       * same tuple slot. Keep the original index for source locations. */
      Node number = {.kind = N_NUMBER};
      Node *index = n->b;
      if (key->kind == TYPE_LITERAL &&
          (key->element->kind == ZX_NUMBER || key->element->kind == ZX_STRING)) {
        char *end;
        number.number = strtod(key->name, &end);
        char spelling[48];
        zx_format_number(number.number, spelling, sizeof spelling);
        if (key->element->kind == ZX_NUMBER ||
            (*key->name && !*end && !strcmp(key->name, spelling))) {
          index = &number;
        } else if ((t = check_property(c->frontend, object, key->name)) ||
                   (t = frontend_primitive_member(c->frontend, c->scope, object,
                                                  key->name))) {
          break;
        }
      }
      if (index->kind != N_NUMBER && !numeric_loop_key(index) &&
          !check_numeric_index(key) &&
          !check_assignable(frontend_widen(c->frontend, key), primitive(c, ZX_NUMBER),
                            0)) {
        if (!frontend_property_key(key)) {
          source_diagnostic(n->source, n->b->start,
                            "TS2538: This type cannot be used as an index type.");
        } else {
          source_diagnostic(n->source, n->b->start,
                            "TS7015: index expression is not of type number");
        }
        t = primitive(c, TYPE_ANY);
        break;
      }
      if (kind == ZX_ARRAY && index->kind == N_NUMBER &&
          index->number == floor(index->number)) {
        if (index->number < 0 && object->syntax &&
            object->syntax->kind == N_TYPE_TUPLE) {
          source_diagnostic(
              n->source, n->b->start,
              "TS2514: A tuple type cannot be indexed with a negative value.");
          t = frontend_undefined(c->frontend);
          break;
        }
        if (missing_tuple_index(object, index->number)) {
          source_diagnostic(
              n->source, n->b->start,
              object->kind == TYPE_UNION
                  ? "TS2339: Property '%.0f' does not exist on this union."
                  : "TS2493: Tuple has no element at index %.0f.",
              index->number);
          t = frontend_undefined(c->frontend);
          break;
        }
      }
      t = kind == ZX_STRING ? primitive(c, ZX_STRING)
                            : frontend_tuple_member(c->frontend, object, index);
    } else if (n->b->kind == N_STRING) {
      if (check_index_signature(object, ZX_NUMBER) &&
          !check_index_signature(object, ZX_STRING) &&
          !check_property(c->frontend, object, n->b->text)) {
        source_diagnostic(n->source, n->b->start,
                          "TS7015: index expression is not of type number");
        t = primitive(c, TYPE_ANY);
      } else {
        t = property(c, n, object, n->b->text);
      }
    } else {
      /* An index signature cannot make an invalid key into a property key. */
      int dependent = key->syntax && (key->syntax->kind == N_TYPE_PARAMETER ||
                                      key->syntax->kind == N_TYPE_KEYOF);
      if (!dependent && !class_key_reference(n->b) && !frontend_property_key(key)) {
        source_diagnostic(n->source, n->b->start,
                          "TS2538: This type cannot be used as an index type.");
        t = primitive(c, TYPE_ANY);
        break;
      }
      int protocol = frontend_disposal_key(n->b);
      const char *name = frontend_symbol_key(c->frontend, n->b);
      t = frontend_symbol_member(c->frontend, object, name);
      if (!t && !class_key_reference(n->b)) {
        t = protocol >= 0 && object->disposal[protocol]
                ? object->disposal[protocol]
                : check_index(c->frontend, object, key);
      }
      if (!t && (key->kind == TYPE_SYMBOL || key->kind == TYPE_ANY ||
                 class_key_reference(n->b))) {
        Node *index = n->b;
        if (class_key_reference(index) && index->symbol && index->symbol->declaration &&
            index->symbol->declaration->b) {
          index = index->symbol->declaration->b;
        }
        for (Symbol *p = object->properties; p; p = p->next) {
          Node *expr = p->declaration ? p->declaration->d : NULL;
          if (!expr) {
            continue;
          }
          const char *member = qualified_member(expr),
                     *lookup = qualified_member(index);
          if (expr == index ||
              (expr->kind == N_NAME && index->kind == N_NAME &&
               expr->symbol == index->symbol) ||
              (member && lookup && expr->a->kind == N_NAME &&
               index->a->kind == N_NAME && expr->a->symbol == index->a->symbol &&
               !strcmp(member, lookup))) {
            t = p->type;
            break;
          }
        }
      }
      if (!t && class_key_reference(n->b)) {
        /* A generated assignment installs the declaration itself. Its key
         * was already validated against the class shape. */
        t = primitive(c, TYPE_ANY);
      }
      if (!t && key->kind == TYPE_SYMBOL && check_index_signature(object, ZX_STRING)) {
        source_diagnostic(n->source, n->b->start,
                          "TS2538: This type cannot be used as an index type.");
      } else if (!t && check_index_signature(object, ZX_NUMBER) &&
                 !check_index_signature(object, ZX_STRING)) {
        source_diagnostic(n->source, n->b->start,
                          "TS7015: index expression is not of type number");
      } else if (!t && key->syntax &&
                 (key->syntax->kind == N_TYPE_KEYOF ||
                  (key->syntax->kind == N_TYPE_PARAMETER &&
                   (key_context || (key->syntax->annotation &&
                                    key->syntax->annotation->kind == N_TYPE_KEYOF))))) {
        source_diagnostic(n->source, n->start,
                          "TS2536: Type cannot be used to index this object.");
      } else if (!t && object->syntax && object->syntax->kind == N_OBJECT &&
                 key->kind == TYPE_LITERAL && key->element->kind == ZX_NUMBER) {
        source_diagnostic(n->source, n->start,
                          "TS2339: Property '%s' does not exist on this object.",
                          key->name);
      } else if (!t) {
        source_diagnostic(n->source, n->start,
                          "TS7053: value cannot be indexed by this expression");
      }
      if (!t) {
        t = primitive(c, TYPE_ANY);
      }
    }
    break;
  }
  case N_CALL:
    t = call(c, n, expected);
    /* A computed import is checked as an ordinary call first, so the
     * specifier has its flow-narrowed type and is evaluated only once. */
    if (n->a->kind == N_NAME && !strcmp(n->a->text, "import") && n->items &&
        n->items->type && !frontend_javascript_source(n->source) &&
        !check_assignable(n->items->type, primitive(c, ZX_STRING), 0)) {
      source_diagnostic(n->source, n->items->start,
                        "TS7036: Dynamic import's specifier must be of type 'string'.");
    }
    if ((n->flags & F_PRIVATE_RECEIVER) && n->items && n->items->type) {
      Type *receiver = n->items->type;
      if (receiver->kind == TYPE_UNKNOWN) {
        present_operand(c, n->items, n->items->start, receiver);
      } else if (receiver->kind == TYPE_NEVER) {
        source_diagnostic(n->source, n->name_start,
                          "TS2339: Property '%s' does not exist on type 'never'.",
                          n->text);
      } else {
        check_private_receiver(c, n, receiver);
      }
    }
    break;
  case N_NON_NULL:
    /* A postfix assertion permits an unassigned read at this site only.
     * If flow has reduced the binding to nullish, use its declared alternatives. */
    if (!n->items && n->a->kind == N_NAME && n->a->symbol) {
      Check asserted = *c;
      Type *declared = frontend_symbol_type(c->frontend, n->a->symbol);
      Type *known = check_known(c, n->a);
      check_remember(&asserted, n->a,
                     known && strip_nullish(c->frontend, known) ? known : declared);
      asserted.flow->assigned = 1;
      t = check_expression(&asserted, n->a, expected);
    } else {
      t = check_expression(c, n->a, expected);
    }
    if (n->items) {
      t = frontend_infer(c->frontend, c->scope, n);
      break;
    }
    t = strip_nullish(c->frontend, t);
    if (!t) {
      t = primitive(c, TYPE_NEVER);
    }
    break;
  case N_CAST: {
    Type *target = frontend_type(c->frontend, c->scope, n->annotation);
    /* A type query in an assertion observes guards at the assertion site.
     * Keep the declaration type cached independently of this flow path. */
    if (c->flow && n->annotation && n->annotation->kind == N_TYPE_QUERY &&
        !n->annotation->items && !(n->annotation->flags & F_CONSTRUCT)) {
      Node *path = NULL, **next = &path;
      for (Node *part = n->annotation; part; part = part->a) {
        *next = source_node(part->source, part->a ? N_GET : N_NAME, part->start);
        (*next)->text = part->text;
        if (!part->a) {
          (*next)->symbol = frontend_find(c->scope, part->text, 0);
        }
        next = &(*next)->a;
      }
      Type *known = check_known(c, path);
      if (known) {
        target = known;
      }
    }
    /* A lowered accessor literal still has contextual data fields. Keep
     * their literal types when the parameter requires a discriminant. */
    if (expected && n->a->kind == N_CALL && (n->a->flags & F_LITERAL_DESCRIPTOR) &&
        n->annotation->kind == N_TYPE_OBJECT) {
      for (Symbol *p = target->properties; p; p = p->next) {
        Node *init = p->declaration ? p->declaration->b : NULL;
        if (!init || (init->kind != N_STRING && init->kind != N_BOOL &&
                      init->kind != N_NUMBER)) {
          continue;
        }
        Type *want = check_context_property(c->frontend, expected, p->name);
        if (want && !check_assignable(p->type, want, 0)) {
          p->type = frontend_literal(c->frontend, init, frontend_kind(p->type));
        }
      }
    }
    int assertion = target->kind == TYPE_UNKNOWN && const_assertion(n);
    int previous_const = c->const_context;
    c->const_context = assertion;
    int async_value = (n->flags & F_ASYNC) && !strcmp(n->text, "satisfies");
    Type *context = target;
    if (async_value && n->a->kind == N_CALL &&
        frontend_builtin(n->a->a) == FRONTEND_PROMISE_RESOLVE) {
      context = frontend_promise(c->frontend, target);
    }
    if (n->flags & F_GENERATOR) {
      context = target->kind == TYPE_ANY ? c->yield_context : target;
      if (c->generator && n->a->kind == N_ARRAY) {
        context = NULL;
      }
    } else if (assertion && expected &&
               ((n->a->kind == N_ARRAY && expected->kind == ZX_ARRAY) ||
                n->a->kind == N_OBJECT)) {
      context = expected;
    } else if (strcmp(n->text, "satisfies")) {
      context = (n->flags & F_ASSERTS) && n->a->kind == N_FUNCTION
                    ? parameter_context(c, target)
                    : NULL;
    }
    Type *value = check_expression(c, n->a, context);
    c->const_context = previous_const;
    if (assertion && !const_operand(n->a)) {
      source_diagnostic(
          n->source, n->name_start ? n->start : n->a->start,
          "TS1355: A const assertion requires an enum member or a literal expression.");
    }
    /* The helper's slot annotation describes a statically known receiver.
     * Lookup on any stays dynamic. Unknown and never already report the
     * receiver error at the access itself. */
    if (n->a->kind == N_CALL && (n->a->flags & F_PRIVATE_RECEIVER) && n->a->items &&
        n->a->items->type &&
        (n->a->items->type->kind == TYPE_ANY ||
         n->a->items->type->kind == TYPE_UNKNOWN ||
         n->a->items->type->kind == TYPE_NEVER)) {
      t = primitive(c, TYPE_ANY);
      break;
    }
    if ((n->flags & F_GENERATOR) && !frontend_javascript_source(n->source)) {
      /* Validate the source of yield* before erasing its type for the
       * iterator protocol operations in the generated resume function. */
      Type *item = n->flags & F_ASYNC
                       ? frontend_async_iteration_element(c->frontend, value)
                       : frontend_iteration_element_at(c->frontend, value, n->a);
      if (item && c->yield_context) {
        Type *input = iterator_input(c->frontend, c->yield_context);
        if (input) {
          check_iteration_input(c, value, n->a, input, 2766);
        }
      }
      if (!item) {
        source_diagnostic(n->source, n->a->start,
                          n->flags & F_ASYNC
                              ? "TS2504: yield* requires an async iterable."
                              : "TS2488: yield* requires an iterable.");
      } else if (c->generator) {
        c->generator->item = check_union(c->frontend, c->generator->item, item);
      } else if (context && context->kind != ZX_ARRAY && context->result) {
        require_type(n->a, item, context->result);
      }
    }
    if (n->flags & F_GENERATOR) {
      /* The resume slot holds the operand and then its iterator. */
      t = primitive(c, TYPE_ANY);
    } else if (!strcmp(n->text, "satisfies")) {
      require_initializer(c, n, n->a,
                          async_value ? frontend_awaited(c->frontend, value) : value,
                          target);
      t = value;
    } else {
      if (!assertion && (n->flags & F_ASSERTS) && target->kind != TYPE_NEVER &&
          !operands_overlap(literal_base(c->frontend, value), target, 1, NULL)) {
        source_diagnostic(n->source, n->start,
                          "TS2352: Conversion may be a mistake because the types do "
                          "not sufficiently overlap.");
      }
      t = assertion ? value : target;
    }
    break;
  }
  case N_BINARY: {
    const char *op = n->text;
    if (!strcmp(op, ",")) {
      check_expression(c, n->a, NULL);
      if (unused_operand(n->a)) {
        source_range_diagnostic(
            n->source, n->start, n->name_start,
            "TS2695: left side of comma operator is unused and has no side effects");
      }
      t = check_expression(c, n->b, expected);
      break;
    }
    size_t len = strlen(op);
    int assign =
        !strcmp(op, "=") ||
        (len > 1 && op[len - 1] == '=' && strcmp(op, "===") && strcmp(op, "!==") &&
         strcmp(op, "<=") && strcmp(op, ">=") && strcmp(op, "==") && strcmp(op, "!="));
    if (assign && optional_target(n->a)) {
      check_expression(c, n->a, NULL);
      source_diagnostic(n->source, n->a->start,
                        n->flags & F_FOR_IN_WRITE
                            ? "TS2780: The left-hand side of a for-in statement may "
                              "not be an optional property access."
                        : n->flags & F_FOR_OF_WRITE
                            ? "TS2781: The left-hand side of a for-of statement may "
                              "not be an optional property access."
                            : "TS2779: The left-hand side of an assignment may not be "
                              "an optional property access.");
      t = check_expression(c, n->b, NULL);
      break;
    }
    if (assign && n->a->kind == N_NAME) {
      check_strict_write(c, n->a);
    }
    /* Direct writes can introduce properties on JavaScript empty objects and
     * locally declared functions. Annotated bindings keep their declared shape. */
    int indexed_name = n->a->kind == N_INDEX && n->a->b->kind == N_STRING;
    if (!strcmp(op, "=") && (n->a->kind == N_GET || indexed_name) &&
        n->a->a->kind == N_NAME) {
      Symbol *receiver = frontend_resolve(n->a->a->symbol);
      Node *decl = receiver ? receiver->declaration : NULL;
      int empty_object = decl && decl->kind == N_BIND && !decl->annotation && decl->b &&
                         decl->b->kind == N_OBJECT && !decl->b->items &&
                         frontend_javascript_source(decl->source);
      Node *function = decl && decl->kind == N_FUNCTION ? decl
                       : decl && decl->kind == N_BIND && !decl->annotation && decl->b &&
                               decl->b->kind == N_FUNCTION
                           ? decl->b
                           : NULL;
      int local_function = function && !(function->flags & (F_CLASS | F_AMBIENT)) &&
                           decl->source == n->source;
      if ((empty_object && !indexed_name) || local_function) {
        Type *object = check_expression(c, n->a->a, NULL);
        const char *name = indexed_name ? n->a->b->text : n->a->text;
        Symbol *member = local_function ? function_member(c, object, name) : NULL;
        if (member && member->declaration->kind == N_BIND &&
            (member->declaration->flags & F_CONST)) {
          source_diagnostic(n->source, n->a->name_start,
                            "TS2540: Cannot assign to a read-only property.");
          n->a->type = member->type;
          t = check_expression(c, n->b, member->type);
          break;
        }
        if (member && member->declaration->kind == N_GET) {
          Type *value = check_expression(c, n->b, NULL);
          n->a->type = member->type;
          check_assign(c, n->a, frontend_widen(c->frontend, value));
          t = value;
          break;
        }
        if (!indexed_name && object->kind == ZX_OBJECT &&
            !check_property(c->frontend, object, n->a->text)) {
          Type *value = check_expression(c, n->b, NULL);
          Symbol *field = source_alloc(&c->frontend->arena, sizeof *field);
          field->name = n->a->text;
          field->type = frontend_widen(c->frontend, value);
          field->next = object->properties;
          object->properties = field;
          n->a->type = field->type;
          t = value;
          break;
        }
      }
    }
    if (!strcmp(op, "=") && (n->a->kind == N_ARRAY || n->a->kind == N_OBJECT)) {
      t = check_expression(c, n->b, NULL);
      assign_pattern(c, n->a, t, n->b);
      break;
    }
    // A simple assignment writes its left side without reading the old value.
    int write_var = !strcmp(op, "=") && n->a->kind == N_NAME && n->a->symbol &&
                    n->a->symbol->declaration &&
                    n->a->symbol->declaration->kind == N_BIND;
    if (!strcmp(op, "&&") || !strcmp(op, "||")) {
      check_truthiness(n->a, n->start);
    }
    Type *context = !strcmp(op, "||") || !strcmp(op, "??") ? expected : NULL;
    int write_index = !strcmp(op, "=") && n->a->kind == N_INDEX &&
                      n->a->b->kind != N_STRING && check_evolving_literal(n->a->a);
    Node *saved_target = c->array_target;
    if (write_index || (assign && (n->a->kind == N_GET || n->a->kind == N_INDEX) &&
                        n->a->a->kind == N_BINARY)) {
      c->array_target = n->a->a;
    }
    Node *outer_write = c->write_target;
    c->write_target = !strcmp(op, "=") ? n->a : NULL;
    Type *a = write_var ? frontend_symbol_type(c->frontend, n->a->symbol)
                        : check_expression(c, n->a, context);
    c->write_target = outer_write;
    c->array_target = saved_target;
    if (write_index && n->a->b->type && frontend_kind(n->a->b->type) != ZX_NUMBER) {
      /* A nonnumeric key does not contribute an element to the array. */
      Node *name = n->a->a;
      array_read(c, name, check_known(c, name), name->type);
    }
    if (write_var) {
      early_binding_access(c, n->a, NULL);
      n->a->type = a;
    }
    if (assign) {
      Type *read = a;
      if (n->a->kind == N_UNDEFINED) {
        t = check_expression(c, n->b, NULL);
        break;
      }
      if (n->a->kind == N_NAME) {
        Symbol *s = frontend_resolve(n->a->symbol);
        if (!s) {
          /* The left side has already reported an unresolved name. Do not
           * record an assignment for a binding that does not exist. */
          t = check_expression(c, n->b, NULL);
          if (strcmp(op, "=") && strncmp(op, "??", 2) && strncmp(op, "&&", 2) &&
              strncmp(op, "||", 2)) {
            t = arithmetic(c, n, read, t);
          }
          break;
        }
        if (immutable_binding(n->a, s)) {
          t = check_expression(c, n->b, NULL);
          break;
        }
        a = frontend_symbol_type(c->frontend, s);
      }
      if (n->a->kind == N_GET || n->a->kind == N_INDEX) {
        a = writable_member(c, n->a, a);
        if (!a) {
          t = check_expression(c, n->b, NULL);
          /* The readonly diagnostic concerns the write itself. The value
           * still narrows a compatible optional member on subsequent reads. */
          if (!strcmp(op, "=") && read->kind == TYPE_UNION &&
              check_assignable(t, read, 0)) {
            check_assign(c, n->a, assigned_union(c->frontend, read, t));
          }
          break;
        }
      }
      if ((n->flags & F_GENERATOR_RETURN) && c->generator) {
        t = check_expression(c, n->b, NULL);
        c->generator->end = check_union(c->frontend, c->generator->end, t);
        check_assign(c, n->a, t);
        break;
      }
      if ((n->flags & F_GENERATOR) && c->yield_context && c->yield_context->result) {
        /* A direct annotation can already diagnose the operand. For aliases,
         * report a mismatch at the yield operand, not the generated frame slot. */
        size_t before = c->frontend->arena.diagnostic_count;
        t = check_expression(c, n->b, c->yield_context->result);
        if (c->generator) {
          c->generator->item = check_union(c->frontend, c->generator->item, t);
        } else if (before == c->frontend->arena.diagnostic_count) {
          Node *operand = n->b->kind == N_AWAIT ? n->b->a : n->b;
          require_type(operand, t, c->yield_context->result);
        }
        check_assign(c, n->a, t);
        break;
      }
      if (!strncmp(op, "??", 2) || !strncmp(op, "&&", 2) || !strncmp(op, "||", 2)) {
        Check branch = *c;
        if (op[0] != '?') {
          check_narrow(&branch, n->a, op[0] == '&');
        }
        Type *right = check_expression(&branch, n->b, assignment_context(c, n, a));
        require_type(n->a, right, a);
        Type *written = right;
        // Keep contextual element and field types when initializing an
        // empty collection. The left value may already have been narrowed.
        if (a->kind == ZX_ARRAY || a->kind == ZX_OBJECT) {
          right = a;
        } else if (a->kind == TYPE_UNION) {
          right = assigned_union(c->frontend, a, right);
        }
        t = frontend_logical(c->frontend, read, right, n);
        check_assign(c, n->a, assigned_top(n->a, a, t));
        if (op[0] == '&') {
          /* The expression includes the declared falsy alternatives, while
           * the binding keeps its control-flow narrowing after the write. */
          t = frontend_logical(c->frontend, a, assignment_value(c, n->b, written), n);
        }
        break;
      }
      if (strcmp(op, "=")) {
        Type *right = check_expression(c, n->b, NULL);
        if (read->kind == TYPE_ANY && a && n->a->kind == N_GET) {
          read = a;
        }
        size_t before = c->frontend->arena.diagnostic_count;
        read = declared_read(c, n->a, read);
        t = arithmetic(c, n, read, right);
        /* A compound write depends on the previous value. Widen literal
         * reads but retain the narrowed domain, even when the result is any.
         * A property may have a separate setter type. */
        Type *target = n->a->kind == N_NAME ? literal_base(c->frontend, read) : a;
        if (before == c->frontend->arena.diagnostic_count && target &&
            !(t->kind == ZX_NUMBER && frontend_kind(target) == ZX_NUMBER)) {
          require_type(n->a, t, target);
        }
        /* Reading an uninitialized variable cannot establish assignment.
         * Leave any independent writes in the right operand intact. */
        if (before == c->frontend->arena.diagnostic_count && n->a->kind == N_NAME &&
            !(n->a->flags & F_UNASSIGNED_READ)) {
          check_assign(c, n->a, target);
        }
        break;
      }
      /* A synthetic installation of a method belongs to its declaration.
       * Looking up this[key] may instead find another implementation, whose
       * inferred return type must not contextually type this method. */
      if ((n->flags & F_METHOD_INSTALL) && n->b->kind == N_FUNCTION) {
        a = frontend_infer(c->frontend, c->scope, n->b);
      } else if (n->annotation && n->annotation->type) {
        a = n->annotation->type;
      }
      Node *empty = write_var ? check_evolving_literal(n->a) : NULL;
      Type *context = empty ? NULL : a;
      context = assignment_context(c, n, context);
      Scope *initializer = c->skip_constructor_reads;
      if (n->flags & F_FIELD_VALUE) {
        c->skip_constructor_reads = c->execution;
      }
      t = check_expression(c, n->b, context);
      c->skip_constructor_reads = initializer;
      if ((n->flags & F_FIELD_VALUE) && symbol_initializer(n->b, n->annotation, a)) {
        t = n->b->type = a;
      }
      if (write_index &&
          (n->a->b->kind == N_NUMBER ||
           (n->a->b->type && frontend_kind(n->a->b->type) == ZX_NUMBER))) {
        add_array_element(c, n->a->a, t);
      }
      if ((n->flags & F_FOR_IN_WRITE) && a && !check_assignable(t, a, 0)) {
        source_diagnostic(n->source, n->a->start,
                          "TS2405: The left-hand side of a 'for...in' statement must "
                          "be of type 'string' or 'any'.");
      } else {
        /* Report a missing call on the function expression. Its result,
         * unlike the function itself, has the requested type. */
        Node *location = t->kind == ZX_FUNCTION && t->result && a &&
                                 a->kind != ZX_FUNCTION &&
                                 check_assignable(t->result, a, 0)
                             ? n->b
                             : n->a;
        Type *value = a && a->kind != ZX_FUNCTION &&
                              (n->b->flags & F_UNASSIGNED_READ) && n->b->symbol
                          ? frontend_symbol_type(c->frontend, n->b->symbol)
                          : t;
        /* Flow can narrow the apparent constraint after a write, but a
         * dependent destination still requires the original type identity. */
        if (a && a->nonnull_generic && value->nonnull_generic && n->b->kind == N_NAME &&
            n->b->symbol) {
          Type *declared = frontend_symbol_type(c->frontend, n->b->symbol);
          if (declared && !declared->nonnull_generic) {
            value = declared;
          }
        }
        /* The assignment span includes grouping parentheses. Binding errors
         * on an immutable name still refer to the name itself. */
        Node span = *location;
        if (location == n->a && n->start < location->start) {
          span.start = n->start;
        }
        /* A receiver-dependent field can hold only the current subtype,
         * even when the declared class happens to have the same shape. */
        if (a && a->kind == ZX_OBJECT && a->syntax && (a->syntax->flags & F_CLASS) &&
            value->kind != TYPE_ANY && value->kind != TYPE_NEVER &&
            !frontend_javascript_source(n->source) && check_receiver_value(n->a) &&
            !check_receiver_value(n->b)) {
          source_diagnostic(span.source, span.start,
                            "TS2322: Value is not assignable to type 'this'.");
        } else {
          require_initializer(c, &span, n->b, value, a);
        }
      }
      /* A successful write of a function to an optional callback establishes
         its declared signature. Keep the same type as the already-defined
         path so their join remains callable after lazy initialization. */
      if (a && a->kind == TYPE_UNION && t->kind == ZX_FUNCTION) {
        Type *present = strip_nullish(c->frontend, a);
        if (present && present->kind == ZX_FUNCTION) {
          a = present;
        }
      }
      /* An invalid write does not change the binding's declared type. In
       * particular, assigning U to T must not make the next read of T a U. */
      Type *known = a && ((a->syntax && (a->syntax->kind == N_TYPE_PARAMETER ||
                                         a->syntax->kind == N_TYPE_KEYOF)) ||
                          a->kind == TYPE_INDEXED || !check_assignable(t, a, 0))
                        ? a
                        : t;
      if (a && (a->kind == ZX_OBJECT || a->kind == ZX_ARRAY || a->kind == ZX_FUNCTION ||
                a->kind == TYPE_PROMISE)) {
        known = a;
      } else if (a && a->kind == TYPE_UNION && known != a) {
        known = assigned_union(c->frontend, a, t);
      }
      known = assigned_top(n->a, a, known);
      if (a && t->nonnull_generic && a->syntax && a->syntax->kind == N_TYPE_PARAMETER &&
          t->syntax == a->syntax && check_assignable(t, a, 0)) {
        known = t;
      }
      if (empty && t->kind == ZX_ARRAY) {
        known = n->b->kind == N_ARRAY && !n->b->items ? array_flow(c, empty, NULL) : t;
      }
      if (a && a->kind == TYPE_INDEXED && n->a->kind == N_INDEX &&
          !check_assignable(t, a, 0)) {
        /* A rejected write through T[K] does not remove the readable
         * constraint of the property on the next access. */
        known = read;
      }
      /* A write through an unassigned receiver cannot establish a known
       * property value for subsequent reads of that receiver. */
      Node *base = n->a;
      while (base->kind == N_GET || base->kind == N_INDEX) {
        base = base->a;
      }
      if (!(base != n->a && base->kind == N_NAME &&
            (base->flags & F_UNASSIGNED_READ)) &&
          ((n->a->kind != N_GET && n->a->kind != N_INDEX) ||
           !setter_parameter(n->a, n->a->a->type))) {
        check_assign(c, n->a, known);
      }
      t = assignment_value(c, n->b, t);
      break;
    }
    if (!strcmp(op, "&&") || !strcmp(op, "||") || !strcmp(op, "??")) {
      if (!strcmp(op, "??") && !frontend_javascript_source(n->source) &&
          n->name_start) {
        check_coalescing_operand(n->a);
      }
      Check left = *c, branch = *c;
      Type *returned = frontend_logical_left(c->frontend, a, op);
      Type *continued = !strcmp(op, "&&")
                            ? frontend_logical_left(c->frontend, a, "||")
                            : short_circuit_type(c->frontend, a, !strcmp(op, "??"));
      if (returned) {
        check_remember(&left, n->a, returned);
      }
      if (strcmp(op, "??")) {
        check_void_condition(n->a, n->start, a);
        check_narrow(&branch, n->a, !strcmp(op, "&&"));
      }
      if (strcmp(op, "&&") && a->kind == TYPE_UNION) {
        check_remember(&branch, n->a,
                       short_circuit_type(c->frontend, a, !strcmp(op, "??")));
      }
      if (!context && strcmp(op, "&&") && n->b->kind == N_FUNCTION) {
        Type *declared = declared_read(c, n->a, a);
        context = strip_nullish(c->frontend, declared);
      }
      Narrow *entry = branch.flow;
      /* Only possible result values are checked against the assignment
       * target. Still check the right operand for its own errors. */
      Type *right_context = context ? context : expected;
      if (!continued && n->b->kind == N_OBJECT) {
        right_context = NULL;
      }
      Type *b = check_expression(&branch, n->b, right_context);
      t = !continued && returned ? returned : frontend_logical(c->frontend, a, b, n);
      /* Pure guards only narrow the right operand. Rejoining those facts
       * into the enclosing expression loses the original receiver type. */
      if (branch.flow == entry) {
        break;
      }
      if (!returned) {
        c->flow = branch.flow;
      } else if (!continued) {
        c->flow = left.flow;
      } else {
        check_join_flow(c, &left, &branch);
      }
      break;
    }
    Type *b = check_expression(c, n->b, NULL);
    int equality = !strcmp(op, "===") || !strcmp(op, "!==") || !strcmp(op, "==") ||
                   !strcmp(op, "!=");
    int concatenation = !strcmp(op, "+") && (frontend_kind(a) == ZX_STRING ||
                                             frontend_kind(b) == ZX_STRING);
    const char *extension = strrchr(n->source->path, '.');
    int typed = extension && (!strcmp(extension, ".ts") || !strcmp(extension, ".tsx") ||
                              !strcmp(extension, ".mts") || !strcmp(extension, ".cts"));
    if (typed && !strcmp(op, "instanceof")) {
      if (primitive_instance_operand(a)) {
        source_diagnostic(
            n->source, n->start,
            "TS2358: The left operand of 'instanceof' must allow an object value.");
      }
      if (!intrinsic_instance_target(n->b) && !instance_target(b, 0)) {
        source_diagnostic(
            n->source, n->name_start,
            "TS2359: The right operand of 'instanceof' must be a function, "
            "a constructor or an object with a 'Symbol.hasInstance' method.");
      } else {
        unsigned errors = instance_errors(c, n, a, b);
        if (errors & INSTANCE_ARGUMENT) {
          source_diagnostic(n->source, n->start,
                            "TS2860: The '[Symbol.hasInstance]' method must accept the "
                            "left operand as its only argument.");
        } else if (errors & INSTANCE_RECEIVER) {
          source_diagnostic(n->source, n->name_start,
                            "TS2860: The right operand does not satisfy the 'this' "
                            "parameter of '[Symbol.hasInstance]'.");
        }
        if (errors & INSTANCE_RESULT) {
          source_diagnostic(
              n->source, n->name_start,
              "TS2861: The '[Symbol.hasInstance]' method must return a boolean value.");
        }
      }
    }
    int ordered =
        !strcmp(op, "<") || !strcmp(op, ">") || !strcmp(op, "<=") || !strcmp(op, ">=");
    if (typed && !strcmp(op, "in")) {
      Type *key = present_operand(c, n->a, n->start, a);
      Type *object = present_operand(c, n->b, n->name_start, b);
      if (key && !property_key_operand(key)) {
        source_diagnostic(n->source, n->start,
                          "TS2322: The left operand of 'in' must be a property key.");
      }
      if (object && !object_operand(object)) {
        source_diagnostic(n->source, n->name_start,
                          "TS2322: The right operand of 'in' must be an object.");
      }
    } else if (typed && (equality || ordered)) {
      a = declared_read(c, n->a, a);
      b = declared_read(c, n->b, b);
      Type *left = equality ? a : present_operand(c, n->a, n->start, a);
      Type *right = equality ? b : present_operand(c, n->b, n->name_start, b);
      int null_test = equality && ((a->kind != TYPE_UNION && nullish_parts(a)) ||
                                   (b->kind != TYPE_UNION && nullish_parts(b)));
      if (ordered && (a->kind == TYPE_SYMBOL || b->kind == TYPE_SYMBOL)) {
        source_diagnostic(n->source, a->kind == TYPE_SYMBOL ? n->start : n->name_start,
                          "TS2469: a symbol cannot be used in an ordered comparison");
      } else if (ordered && left && right && left->kind != TYPE_ANY &&
                 right->kind != TYPE_ANY &&
                 numeric_operand(c, left) != numeric_operand(c, right)) {
        /* If either side is numeric, each alternative on the other side
         * must also be a number or bigint. Equality only needs overlap. */
        incompatible_operands(n);
      } else if (!null_test && left && right &&
                 (!operands_overlap(left, right, equality, NULL) ||
                  (equality && (invalid_typeof_test(n->a, n->b) ||
                                invalid_typeof_test(n->b, n->a))))) {
        if (equality) {
          source_range_diagnostic(
              n->source, n->start, n->name_start,
              "TS2367: this comparison appears unintentional because the "
              "types have no overlap");
        } else {
          incompatible_operands(n);
        }
      }
    }
    if (!strcmp(op, "in") || !strcmp(op, "instanceof") || equality || ordered) {
      t = primitive(c, ZX_BOOLEAN);
    } else if (concatenation) {
      t = arithmetic(c, n, a, b);
      if ((n->flags & F_TEMPLATE) && a->kind == TYPE_LITERAL &&
          b->kind == TYPE_LITERAL) {
        size_t length = strlen(a->name) + strlen(b->name) + 1;
        char *text = source_alloc(&c->frontend->arena, length);
        snprintf(text, length, "%s%s", a->name, b->name);
        Type *result = primitive(c, TYPE_LITERAL);
        result->element = t;
        result->name = text;
        t = result;
      } else if ((n->flags & F_TEMPLATE) && !n->name_start && n->end &&
                 (c->const_context || (expected && expected->syntax &&
                                       expected->syntax->kind == N_TYPE_TEMPLATE))) {
        t = template_expression_type(c, n);
      }
    } else {
      t = arithmetic(c, n, a, b);
    }
    break;
  }
  case N_UNARY:
  case N_POSTFIX: {
    Node *operand = n->a;
    int member = operand->kind == N_GET || operand->kind == N_INDEX;
    /* A delete acts on the property when its receiver exists. Short-circuit
     * undefined belongs to a read of the chain, not to the property type. */
    Type *value = member && !strcmp(n->text, "delete")
                      ? check_part(c, operand, NULL)
                      : check_expression(c, operand, NULL);
    if (!strcmp(n->text, "[[PrivateBrandReceiver]]")) {
      /* Check the source operand before the generated WeakMap.has call. */
      if (!frontend_javascript_source(n->source)) {
        Type *object = present_operand(c, operand, n->start, value);
        if (object && !object_operand(object)) {
          source_diagnostic(n->source, operand->start,
                            "TS2322: The right operand of 'in' must be an object.");
        }
      }
      t = primitive(c, TYPE_ANY);
      break;
    }
    size_t at = n->name_start;
    if (!strcmp(n->text, "++") || !strcmp(n->text, "--")) {
      if (optional_target(operand)) {
        source_diagnostic(n->source, operand->start,
                          "TS2777: The operand of an increment or decrement operator "
                          "may not be an optional property access.");
        t = primitive(c, ZX_NUMBER);
        break;
      }
      Type *present = present_operand(c, operand, at, value);
      int immutable = 0;
      if (operand->kind == N_NAME) {
        check_strict_write(c, operand);
        immutable = immutable_binding(operand, frontend_resolve(operand->symbol));
      }
      if (global_this_operand(operand) ||
          (!immutable && present && !numeric_operand(c, present))) {
        source_diagnostic(
            n->source, at,
            "TS2356: An arithmetic operand must be a number, bigint, any or an enum.");
      } else if (!member && operand->kind != N_NAME && operand->kind != N_NON_NULL &&
                 operand->kind != N_CAST) {
        source_diagnostic(n->source, at,
                          "TS2357: The operand of an increment or decrement must be a "
                          "variable or a property access.");
      }
      if (member) {
        Type *object = check_expression(c, operand->a, NULL);
        check_field_write(c->frontend, operand, object);
        if (operand->kind == N_INDEX && operand->b->kind != N_STRING &&
            frontend_readonly_array(object)) {
          source_diagnostic(n->source, at, "TS2542: cannot write to a readonly array");
        }
      }
      t = present && present->kind == TYPE_BIGINT ? present : primitive(c, ZX_NUMBER);
    } else if (!strcmp(n->text, "delete")) {
      if (check_private_access(operand)) {
        if (value->kind != TYPE_ANY && value->kind != TYPE_UNKNOWN &&
            !check_assignable(frontend_undefined(c->frontend), value, 0)) {
          source_diagnostic(n->source, operand->start,
                            "TS2790: delete requires an optional property");
        }
        source_diagnostic(n->source, operand->start,
                          "TS18011: The operand of a 'delete' operator cannot be a "
                          "private identifier.");
      } else if (!member) {
        if (operand->kind == N_NAME && strcmp(operand->text, "this")) {
          source_diagnostic(
              n->source, operand->start,
              "TS1102: 'delete' cannot be called on an identifier in strict mode.");
        }
        source_diagnostic(n->source, operand->start,
                          "TS2703: expected a property access after delete");
      } else {
        Type *object = check_expression(c, operand->a, NULL);
        /* A previous assignment can narrow an optional property to a present
         * value. Deletion is checked against its declared write type. */
        const char *key = operand->kind == N_GET         ? operand->text
                          : operand->b->kind == N_STRING ? operand->b->text
                                                         : NULL;
        Type *declared =
            key ? check_property(c->frontend, strip_nullish(c->frontend, object), key)
                : NULL;
        if (declared) {
          value = declared;
        }
        if (check_readonly_field(c->frontend, operand, object, 1)) {
          source_diagnostic(n->source, operand->start,
                            "TS2704: Cannot delete a read-only property.");
        } else if ((operand->kind == N_GET || operand->b->kind == N_STRING) &&
                   value->kind != TYPE_ANY && value->kind != TYPE_UNKNOWN &&
                   !check_assignable(frontend_undefined(c->frontend), value, 0)) {
          source_diagnostic(n->source, operand->start,
                            "TS2790: delete requires an optional property");
        }
      }
      t = primitive(c, ZX_BOOLEAN);
    } else if (!strcmp(n->text, "!")) {
      check_truthiness(n->a, at);
      t = primitive(c, ZX_BOOLEAN);
    } else if (!strcmp(n->text, "void")) {
      t = frontend_undefined(c->frontend);
    } else if (!strcmp(n->text, "typeof")) {
      t = typeof_names(c->frontend);
    } else if (!present_operand(c, operand, at, value)) {
      t = primitive(c, ZX_NUMBER);
    } else if (value->kind == TYPE_SYMBOL) {
      source_diagnostic(n->source, at,
                        "TS2469: Operator '%s' cannot be applied to type 'symbol'.",
                        n->text);
      t = primitive(c, TYPE_ANY);
    } else if (contains_bigint(value)) {
      if (!strcmp(n->text, "+")) {
        source_diagnostic(n->source, at,
                          "TS2736: Unary '+' cannot be applied to a bigint.");
        t = primitive(c, ZX_NUMBER);
      } else if (operand->kind == N_BIGINT && !strcmp(n->text, "-") &&
                 value->kind == TYPE_LITERAL) {
        Node negative = *operand;
        if (strcmp(operand->text, "0")) {
          char *digits = source_alloc(&c->frontend->arena, operand->text_length + 2);
          digits[0] = '-';
          strcpy(digits + 1, operand->text);
          negative.text = digits;
        }
        t = literal(c, &negative, TYPE_BIGINT);
      } else {
        t = literal_base(c->frontend, value);
      }
    } else if (n->a->kind == N_NUMBER && !strcmp(n->text, "-")) {
      Node negative = *n->a;
      negative.number = -negative.number;
      t = literal(c, &negative, ZX_NUMBER);
    } else if ((!strcmp(n->text, "+") || !strcmp(n->text, "-") ||
                !strcmp(n->text, "~")) &&
               value->kind != TYPE_BIGINT && value->kind != TYPE_SYMBOL &&
               value->kind != TYPE_UNKNOWN) {
      t = primitive(c, ZX_NUMBER);
    } else if (!strncmp(n->text, "[[", 2)) {
      /* The parser's own operators take any operand. */
      t = primitive(c, TYPE_ANY);
    } else {
      require_type(n->a, frontend_widen(c->frontend, value), primitive(c, ZX_NUMBER));
      t = primitive(c, ZX_NUMBER);
    }
    break;
  }
  case N_CONDITIONAL: {
    check_truthiness(n->a, n->name_start);
    Type *test = check_expression(c, n->a, NULL);
    check_void_condition(n->a, n->name_start, test);
    check_callable_condition(n, test);
    Check yes = *c, no = *c;
    int condition = boolean_condition(n->a);
    yes.unreachable |= condition < 0;
    no.unreachable |= condition > 0;
    check_narrow(&yes, n->a, 1);
    check_narrow(&no, n->a, 0);
    if (n->b->kind == N_FUNCTION && n->c->kind == N_FUNCTION) {
      expected = parameter_context(c, expected);
    }
    Type *a = check_expression(&yes, n->b, expected),
         *b = check_expression(&no, n->c, expected);
    if (condition) {
      check_join_assignments(c, c->flow, condition > 0 ? &yes : &no, c->flow, NULL);
    } else {
      check_join_assignments(c, c->flow, &yes, c->flow, &no);
    }
    // As in TypeScript, a union with a dynamic branch is itself dynamic,
    // matching frontend_logical. `cond ? [] : untyped()` is any, not never[] | any.
    if (a->kind == TYPE_ANY || b->kind == TYPE_ANY) {
      t = a->kind == TYPE_ANY ? a : b;
    } else if (n->b->kind == N_ARRAY && !n->b->items && !n->b->b &&
               b->kind == ZX_ARRAY && !b->syntax && !b->readonly_array) {
      // Match array literal inference in frontend_infer. A bare empty branch
      // contributes no elements to the other branch's mutable array type.
      t = b;
    } else if (n->c->kind == N_ARRAY && !n->c->items && !n->c->b &&
               a->kind == ZX_ARRAY && !a->syntax && !a->readonly_array) {
      t = a;
    } else {
      t = check_union(c->frontend, a, b);
    }
    break;
  }
  case N_AWAIT: {
    if (!c->may_wait && !(n->flags & F_STATIC_BLOCK)) {
      source_diagnostic(
          n->source, n->start,
          "TS1308: await is only allowed within async functions and at the "
          "top level of modules");
    }
    Type *value = check_await_operand(c, n->a, expected);
    if (invalid_then_receiver(c, n, value)) {
      source_diagnostic(n->source, n->start,
                        "TS1320: The awaited value cannot be used as the receiver of "
                        "its then method.");
      t = primitive(c, TYPE_ANY);
    } else {
      t = frontend_awaited(c->frontend, value);
    }
    break;
  }
  case N_EMPTY:
    if (n->flags & F_SPREAD) {
      source_error(n->source, n->start,
                   "spread is only supported in array, object and call lists");
    }
    source_error(n->source, n->start, "unsupported expression in type checking");
  case N_JSX:
    t = jsx(c, n);
    break;
  default:
    source_error(n->source, n->start, "unsupported expression in type checking");
  }
  if (!t) {
    t = primitive(c, TYPE_UNKNOWN);
  }
  n->type = t;
  c->scope = previous;
  check_effects(c, n);
  return t;
}

static void remember_iteration(Check *c, Node *target) {
  if (target->kind == N_NAME) {
    check_assign(c, target, frontend_symbol_type(c->frontend, target->symbol));
    return;
  }
  for (Node *item = target->items; item; item = item->next) {
    if (item->kind != N_EMPTY) {
      remember_iteration(c, item->a);
    }
  }
}

/* In an open generic body the library utilities and their written mapped
 * forms have different representations. Compare the key and value binders
 * before any concrete properties exist. */
static int same_mapped_utility(Check *c, Node *utility, Node *body) {
  if (!utility || utility->kind != N_TYPE_NAME || !utility->items || !body ||
      body->kind != N_TYPE_OBJECT || !body->items || body->items->next) {
    return 0;
  }
  Node *map = body->items;
  if (!(map->flags & F_MAPPED) || map->d || !map->annotation) {
    return 0;
  }
  Symbol *s = frontend_find(c->scope, utility->text, 1);
  if (s && s->scope != c->frontend->library && s->scope != c->frontend->builtins) {
    return 0;
  }
  Node *arg = utility->items, *key = map->a, *value = map->annotation;
  int modifiers =
      map->flags & (F_READONLY | F_OPTIONAL | F_DEFINITE | F_REMOVE_READONLY);
  if (!arg->type || !key->type) {
    return 0;
  }
  if (!strcmp(utility->text, "Record")) {
    return !modifiers && arg->next && arg->type == key->type && arg->next->type &&
           arg->next->type == map->type;
  }
  if (value->kind != N_TYPE_INDEX || value->b->kind != N_TYPE_NAME ||
      strcmp(value->b->text, map->text) || !map->type ||
      map->type->kind != TYPE_INDEXED || map->type->element != arg->type) {
    return 0;
  }
  if (!strcmp(utility->text, "Pick")) {
    return !modifiers && arg->next && arg->next->type == key->type;
  }
  return key->kind == N_TYPE_KEYOF && key->a->type == arg->type &&
         ((!strcmp(utility->text, "Partial") && modifiers == F_OPTIONAL) ||
          (!strcmp(utility->text, "Required") && modifiers == F_DEFINITE) ||
          (!strcmp(utility->text, "Readonly") && modifiers == F_READONLY));
}

static void check_redeclaration(Check *, Node *, Type *, Type *);

/* The type of a for-of variable depends on the return types of the
 * iterable's iterator method and the resulting iterator's next method.
 * A reference from either inferred return expression closes that cycle. */
static int iteration_return_reads(Node *n, Symbol *binding, int returning) {
  if (!n || n->kind == N_FUNCTION) {
    return 0;
  }
  if (returning && n->kind == N_NAME && n->symbol == binding) {
    return 1;
  }
  returning |= n->kind == N_RETURN;
  for (Node *item = n->items; item; item = item->next) {
    if (iteration_return_reads(item, binding, returning)) {
      return 1;
    }
  }
  return iteration_return_reads(n->a, binding, returning) ||
         iteration_return_reads(n->b, binding, returning) ||
         iteration_return_reads(n->c, binding, returning) ||
         iteration_return_reads(n->d, binding, returning);
}

static int check_iteration_cycle(Type *object, const char *name, Symbol *binding) {
  for (Symbol *p = object ? object->properties : NULL; p; p = p->next) {
    if (strcmp(p->name, name)) {
      continue;
    }
    Node *decl = p->declaration;
    Node *fn = decl && decl->kind == N_PROPERTY ? decl->b : NULL;
    if (fn && fn->kind == N_FUNCTION && !fn->annotation && !fn->c &&
        iteration_return_reads(fn->a, binding, 0)) {
      source_diagnostic(decl->source, decl->name_start ? decl->name_start : decl->start,
                        "TS7023: '%s' implicitly has return type 'any' because it is "
                        "referenced in one of its return expressions.",
                        name);
      Node *target = binding->declaration;
      source_diagnostic(
          target->source, target->start,
          "TS7022: '%s' implicitly has type 'any' because its initializer "
          "references it.",
          binding->name);
      return 1;
    }
    break;
  }
  return 0;
}

void check_iteration(Check *c, Node *n) {
  if (!n->a->items) {
    if (n->kind == N_FOR_OF && n->c) {
      check_expression(c, n->c, NULL);
      source_diagnostic(n->source, n->c->start,
                        "TS2487: The left-hand side of a 'for...of' statement must be "
                        "a variable or a property access.");
      check_expression(c, n->b, NULL);
    } else if (n->kind == N_FOR_IN) {
      if (n->c) {
        Type *target = check_expression(c, n->c, NULL);
        int valid_type = target->kind == TYPE_ANY || frontend_kind(target) == ZX_STRING;
        if (global_this_operand(n->c)) {
          valid_type = 0;
        }
        source_diagnostic(n->source, n->c->start,
                          valid_type
                              ? "TS2406: The left-hand side of a 'for...in' statement "
                                "must be a variable or a property access."
                              : "TS2405: The left-hand side of a 'for...in' statement "
                                "must be of type 'string' or 'any'.");
      }
      check_expression(c, n->b, NULL);
    }
    return;
  }
  /* A block-scoped loop variable is in its temporal dead zone while
   * computing the iterable, even when it shadows an outer binding. */
  Node *binding = n->a->items->a;
  Symbol *pending = binding && binding->kind == N_NAME && binding->symbol &&
                            binding->symbol->declaration == n->a->items &&
                            (!(n->a->flags & F_VAR) || !n->a->items->annotation)
                        ? binding->symbol
                        : NULL;
  if (pending) {
    pending->checking = 1;
  }
  Type *source = check_expression(c, n->b, NULL);
  if (pending) {
    pending->checking = 0;
  }
  int circular = 0;
  if (pending && n->kind == N_FOR_OF && (n->a->flags & F_VAR) &&
      !(n->flags & F_ASYNC) && !frontend_javascript_source(n->source)) {
    Type *method = check_property(c->frontend, source, "[Symbol.iterator]");
    if (method && method->kind == ZX_FUNCTION) {
      circular = check_iteration_cycle(source, "[Symbol.iterator]", pending);
      circular |= check_iteration_cycle(method->result, "next", pending);
    }
  }
  int kind = frontend_kind(source);
  Type *value = primitive(c, ZX_STRING);
  if (n->kind == N_FOR_IN) {
    if (check_optional_descent(n->b)) {
      Type *present = strip_nullish(c->frontend, source);
      if (present) {
        source = present;
        kind = frontend_kind(source);
        check_narrow(c, n->b, 1);
      }
    }
    Node *map = source->syntax;
    if (map && map->kind == N_PROPERTY && (map->flags & F_MAPPED) && !map->d &&
        map->a && map->a->type &&
        (map->a->kind == N_TYPE_KEYOF ||
         (map->a->type->syntax && map->a->type->syntax->kind == N_TYPE_PARAMETER))) {
      /* A mapped object preserves its generic domain until keys are remapped. */
      value->syntax = map->a->type->syntax;
      value->element = map->a->type->element;
    } else if (map && map->kind == N_TYPE_NAME && !strcmp(map->text, "Pick") &&
               map->items && map->items->next && map->items->next->type) {
      Type *keys = map->items->next->type;
      value->syntax = keys->syntax;
      value->element = keys->element;
    } else if (source->syntax && source->syntax->kind == N_TYPE_PARAMETER) {
      /* for-in produces the string component of keyof T. */
      value->syntax = source_node(n->source, N_TYPE_KEYOF, n->start);
      value->syntax->a = source_node(n->source, N_TYPE_NAME, n->b->start);
      value->syntax->a->type = source;
    }
    if (!(source->syntax && source->syntax->kind == N_TYPE_PARAMETER) &&
        source->kind != TYPE_ANY && source->kind != TYPE_NON_PRIMITIVE &&
        kind != ZX_OBJECT && kind != ZX_ARRAY && kind != ZX_FUNCTION) {
      size_t start = n->b->kind == N_CONDITIONAL ? n->b->name_start : n->b->start;
      source_range_diagnostic(n->source, start, n->b->start,
                              "TS2407: for-in requires an object or array");
    }
    /* The loop body cannot run for a nullish receiver. The initial
     * read still diagnoses an unassigned variable, as does a later read
     * outside the loop (which may have had no iterations). */
    if (n->b->kind == N_NAME && n->b->symbol && for_in_target(n) == binding) {
      Type *declared = declared_read(c, n->b, source);
      check_assign(c, n->b, strip_nullish(c->frontend, declared));
    }
    if (n->a->items->a->kind != N_NAME) {
      source_diagnostic(n->source, binding->start,
                        "TS2491: for-in does not allow a destructuring pattern");
    }
  } else if (n->flags & F_ASYNC) {
    if (!c->may_wait && !(n->flags & F_STATIC_BLOCK)) {
      source_error(n->source, n->start, "TS1103: for await requires an async context");
    }
    value = frontend_async_iteration_element(c->frontend, source);
    if (value) {
      check_iteration_input(c, source, n->b, NULL, 2763);
    }
    if (!value) {
      source_error(n->source, n->b->start, "TS2504: for await requires an iterable");
    }
  } else if (kind == ZX_ARRAY) {
    value = n->b->kind == N_ARRAY && !n->b->items
                ? primitive(c, TYPE_NEVER)
                : frontend_element(c->frontend, source);
    if (!value) {
      value = primitive(c, TYPE_UNKNOWN);
    }
  } else if (circular) {
    /* The iterator result depends on the binding being inferred. Recover
     * its element as any before validating an incomplete protocol. */
    value = primitive(c, TYPE_ANY);
  } else if (!(value = implicit_iteration(c, source, n->b, 2763))) {
    source_diagnostic(n->source, n->b->start, "TS2488: for-of requires an iterable");
    value = primitive(c, TYPE_ANY);
  }
  Node *target = n->a->items->a;
  if ((n->a->flags & F_VAR) && target->kind == N_NAME &&
      target->symbol->declaration != n->a->items) {
    check_redeclaration(c, n->a->items,
                        frontend_symbol_type(c->frontend, target->symbol), value);
  } else {
    check_pattern(c, target, value, 0);
  }
  /* The parser reports multiple declarations in a loop head. Each binding
   * still takes its type from the iterable and checks its own key reads. */
  for (Node *extra = n->a->items->next; extra; extra = extra->next) {
    if (extra->b) {
      check_expression(c, extra->b, NULL);
    }
    check_pattern(c, extra->a, value, 0);
  }
  if (n->a->flags & F_VAR) {
    // The loop may execute zero times. Its body always has an element.
    remember_iteration(c, target);
  }
}

/* String concatenation can be a constant enum expression even where the
 * ordinary expression checker widens its result to string. */
/* Calls and constructions cannot participate in a constant enum expression,
 * including as operands of otherwise constant arithmetic. */
static int enum_runtime_call(Node *n) {
  if (!n) {
    return 0;
  }
  if (n->kind == N_CALL) {
    return 1;
  }
  if (n->kind == N_BINARY || n->kind == N_INDEX) {
    return enum_runtime_call(n->a) || enum_runtime_call(n->b);
  }
  return (n->kind == N_UNARY || n->kind == N_GET || n->kind == N_CAST) &&
         enum_runtime_call(n->a);
}

static int enum_constant(Node *n) {
  if (n->kind == N_BINARY && !strcmp(n->text, "+")) {
    return enum_constant(n->a) && enum_constant(n->b);
  }
  return n->type && n->type->kind == TYPE_LITERAL &&
         (frontend_kind(n->type) == ZX_STRING || frontend_kind(n->type) == ZX_NUMBER);
}

/* A typeof query needs the binding's type now, including when it is a
 * generic argument. Members and signatures establish an object identity
 * first and can refer to that object recursively. */
typedef struct QueryPath {
  const struct QueryPath *outer;
  Symbol *symbol;
} QueryPath;

static Node *binding_annotation(Node *decl) {
  if (decl->annotation) {
    return decl->annotation;
  }
  return decl->b && decl->b->kind == N_CAST ? decl->b->annotation : NULL;
}

static int circular_query(Node *type, Scope *scope, Symbol *root, const QueryPath *path,
                          int report_alias) {
  if (!type) {
    return 0;
  }
  if (type->kind == N_TYPE_QUERY && !type->a) {
    Symbol *s = frontend_find(scope, type->text, 0);
    if (!s || !s->declaration || s->declaration->kind != N_BIND) {
      return 0;
    }
    if (s == root) {
      return 1;
    }
    for (const QueryPath *p = path; p; p = p->outer) {
      if (s == p->symbol) {
        return 0;
      }
    }
    QueryPath next = {path, s};
    return circular_query(binding_annotation(s->declaration), s->scope, root, &next,
                          report_alias);
  }
  if (type->kind == N_TYPE_ARRAY || type->kind == N_TYPE_UNION) {
    return circular_query(type->a, scope, root, path, report_alias) ||
           circular_query(type->b, scope, root, path, report_alias);
  }
  if (type->kind == N_TYPE_NAME && !type->items) {
    Symbol *s = frontend_resolve(frontend_find(scope, type->text, 1));
    Node *alias = s ? s->declaration : NULL;
    if (alias && alias->kind == N_TYPE && alias->annotation &&
        alias->annotation->kind == N_TYPE_QUERY && !alias->type_parameters) {
      for (const QueryPath *p = path; p; p = p->outer) {
        if (p->symbol == s) {
          return 0;
        }
      }
      QueryPath next = {path, s};
      if (circular_query(alias->annotation, s->scope, root, &next, report_alias)) {
        if (report_alias) {
          source_diagnostic(alias->source, alias->name_start,
                            "TS2456: Type alias '%s' circularly references itself.",
                            s->name);
        }
        return 1;
      }
    }
  }
  if (type->kind == N_TYPE_NAME || type->kind == N_TYPE_TUPLE) {
    for (Node *item = type->items; item; item = item->next) {
      if (circular_query(item, scope, root, path, report_alias)) {
        return 1;
      }
    }
  }
  return 0;
}

/* Repeated declarations compare the constituents of a union. Mutual
 * assignability of the whole union would lose a subtype in Base | Derived.
 * Numeric and string literals, on the other hand, are absorbed by their
 * primitive, and boolean contributes both possible literals. */
typedef struct DeclarationMember {
  Type *type;
  struct DeclarationMember *next;
} DeclarationMember;

static int same_declaration_type(Check *, Type *, Type *, unsigned);

static int declaration_template(Type *type) {
  return type->syntax && type->syntax->kind == N_TYPE_TEMPLATE;
}

static int declaration_includes(Type *wide, Type *narrow) {
  if (narrow->kind == TYPE_LITERAL && narrow->element->kind == wide->kind) {
    return !declaration_template(wide) || check_assignable(narrow, wide, 0);
  }
  return wide->kind == ZX_STRING && !declaration_template(wide) &&
         declaration_template(narrow);
}

static void declaration_members(Check *c, Type *type, DeclarationMember **members,
                                unsigned depth) {
  if (type->kind == TYPE_UNION) {
    declaration_members(c, type->element, members, depth);
    declaration_members(c, type->result, members, depth);
    return;
  }
  if (type->kind == ZX_BOOLEAN) {
    for (int i = 0; i < 2; i++) {
      Type *value = primitive(c, TYPE_LITERAL);
      value->element = type;
      value->name = i ? "true" : "false";
      declaration_members(c, value, members, depth);
    }
    return;
  }
  DeclarationMember **slot = members;
  while (*slot) {
    Type *prior = (*slot)->type;
    if (prior == type || prior->kind == TYPE_ANY ||
        (prior->kind == TYPE_UNKNOWN && !prior->syntax && type->kind != TYPE_ANY) ||
        (prior->kind == type->kind &&
         (prior->kind <= ZX_STRING || prior->kind == ZX_NULL ||
          prior->kind == ZX_ARRAY) &&
         same_declaration_type(c, prior, type, depth + 1)) ||
        declaration_includes(prior, type) ||
        (type->kind == TYPE_LITERAL && prior->kind == TYPE_LITERAL &&
         type->element->kind == prior->element->kind && type->result == prior->result &&
         !strcmp(type->name, prior->name))) {
      return;
    }
    if (type->kind == TYPE_ANY || (type->kind == TYPE_UNKNOWN && !type->syntax) ||
        declaration_includes(type, prior)) {
      *slot = (*slot)->next;
    } else {
      slot = &(*slot)->next;
    }
  }
  DeclarationMember *member = source_alloc(&c->frontend->arena, sizeof *member);
  *member = (DeclarationMember){type, *members};
  *members = member;
}

static int same_declaration_type(Check *c, Type *left, Type *right, unsigned depth) {
  if (left == right) {
    return 1;
  }
  if (depth > 64) {
    return check_assignable(left, right, 0) && check_assignable(right, left, 0);
  }
  if (left->kind != TYPE_UNION && right->kind != TYPE_UNION) {
    if (left->kind == TYPE_ANY || right->kind == TYPE_ANY) {
      return left->kind == right->kind;
    }
    Node *a = left->syntax, *b = right->syntax;
    if (a && b && a->kind == N_PROPERTY && b->kind == N_PROPERTY &&
        (a->flags & b->flags & F_MAPPED) && a->type && b->type) {
      return !((a->flags ^ b->flags) &
               (F_OPTIONAL | F_DEFINITE | F_READONLY | F_REMOVE_READONLY)) &&
             same_declaration_type(c, a->type, b->type, depth + 1) &&
             same_declaration_type(c, a->a->type, b->a->type, depth + 1);
    }
    if (left->kind == ZX_ARRAY && right->kind == ZX_ARRAY && left->element &&
        right->element && !(left->syntax && left->syntax->kind == N_TYPE_TUPLE) &&
        !(right->syntax && right->syntax->kind == N_TYPE_TUPLE)) {
      return left->readonly_array == right->readonly_array &&
             same_declaration_type(c, left->element, right->element, depth + 1);
    }
    return check_assignable(left, right, 0) && check_assignable(right, left, 0);
  }
  DeclarationMember *a = NULL, *b = NULL;
  declaration_members(c, left, &a, depth);
  declaration_members(c, right, &b, depth);
  for (; a; a = a->next) {
    DeclarationMember **slot = &b;
    while (*slot) {
      Type *type = (*slot)->type;
      if (type->kind == a->type->kind &&
          same_declaration_type(c, a->type, type, depth + 1)) {
        break;
      }
      slot = &(*slot)->next;
    }
    if (!*slot) {
      return 0;
    }
    *slot = (*slot)->next;
  }
  return !b;
}

/* for-in infers Extract<keyof T, string> for a type parameter or the
 * polymorphic instance receiver. Retain the operand identity when comparing
 * declarations, even though the loop body uses its string constraint. */
static Node *declaration_key(Node *decl) {
  Node *loop = decl->scope ? decl->scope->owner : NULL;
  if (loop && loop->kind == N_FOR_IN && loop->a->items == decl) {
    Node *source = loop->b;
    Type *type = source->type;
    if (type && type->syntax && type->syntax->kind == N_TYPE_PARAMETER) {
      return type->syntax;
    }
    if (type && type->kind == ZX_OBJECT && type->syntax &&
        (type->syntax->flags & F_CLASS)) {
      for (unsigned i = 0; source && source->kind == N_NAME && source->symbol && i < 64;
           i++) {
        Node *binding = source->symbol->declaration;
        if (!binding || binding->kind != N_BIND || binding->annotation) {
          break;
        }
        if (!strcmp(source->text, "this")) {
          return type->syntax;
        }
        source = binding->b;
      }
    }
  }
  Node *name = decl->annotation;
  if (name && name->kind == N_TYPE_NAME && !strcmp(name->text, "Extract") &&
      name->items && name->items->kind == N_TYPE_KEYOF && name->items->next &&
      name->items->next->type && name->items->next->type->kind == ZX_STRING) {
    Type *operand = name->items->a->type;
    if (operand && operand->syntax && operand->syntax->kind == N_TYPE_PARAMETER) {
      return operand->syntax;
    }
  }
  return NULL;
}

/* Nested empty arrays have no element candidates. When a sibling supplies
 * an array type, it determines the element type of the containing literal. */
static Type *declaration_array(Check *c, Node *expr, Type *type) {
  if (!expr || expr->kind != N_ARRAY || type->kind != ZX_ARRAY || type->syntax) {
    return type;
  }
  Type *elements = NULL;
  int changed = 0;
  for (Node *item = expr->items; item; item = item->next) {
    if (!item->type || item->type->kind != ZX_ARRAY || item->flags & F_SPREAD) {
      return type;
    }
    if (item->kind == N_ARRAY && !item->items && !item->b) {
      changed = 1;
      continue;
    }
    Type *value = declaration_array(c, item, item->type);
    changed |= value != item->type;
    elements = check_union(c->frontend, elements, value);
  }
  if (!changed || !elements) {
    return type;
  }
  Type *array = primitive(c, ZX_ARRAY);
  array->element = elements;
  return array;
}

static void check_redeclaration(Check *c, Node *n, Type *previous, Type *next) {
  Node *first = n->a->symbol->declaration;
  if (!first->annotation) {
    previous = declaration_array(c, first->b, previous);
  }
  if (!n->annotation) {
    next = declaration_array(c, n->b, next);
  }
  /* Inference can join multiple anonymous expressions with the same
   * shape, or yield any while recovering an invalid initializer. Explicit
   * types, class alternatives and array elements retain their identity. */
  int exact = (first->annotation && n->annotation) ||
              (previous->kind == TYPE_ANY &&
               (first->annotation || !first->b || previous->syntax == first)) ||
              (next->kind == TYPE_ANY && (n->annotation || !n->b)) ||
              (previous->kind == ZX_ARRAY && next->kind == ZX_ARRAY) ||
              (first->annotation && previous->kind == TYPE_UNION && n->b &&
               n->b->kind == N_OBJECT && next->kind == ZX_OBJECT) ||
              (n->annotation && next->kind == TYPE_UNION && first->b &&
               first->b->kind == N_OBJECT && previous->kind == ZX_OBJECT) ||
              (previous->kind == ZX_OBJECT && previous->syntax &&
               (previous->syntax->flags & F_CLASS) && next->kind == TYPE_UNION) ||
              (next->kind == ZX_OBJECT && next->syntax &&
               (next->syntax->flags & F_CLASS) && previous->kind == TYPE_UNION);
  int identical = exact ? same_declaration_type(c, next, previous, 0)
                        : check_assignable(next, previous, 0) &&
                              check_assignable(previous, next, 0);
  if (!identical && (same_mapped_utility(c, first->annotation, n->annotation) ||
                     same_mapped_utility(c, n->annotation, first->annotation))) {
    identical = 1;
  }
  /* An inferred instance receiver is polymorphic even when its apparent
   * type is the class. An explicit this parameter fixes its own type. */
  if (identical && !first->annotation && first->b && first->b->kind == N_NAME &&
      !strcmp(first->b->text, "this") && first->b->symbol && n->annotation &&
      n->annotation->kind == N_TYPE_NAME && strcmp(n->annotation->text, "this") &&
      next->kind == ZX_OBJECT && next->syntax && (next->syntax->flags & F_CLASS)) {
    Node *owner = first->b->symbol->scope->owner;
    Node *param = first->b->symbol->declaration;
    if (owner && owner->kind == N_FUNCTION &&
        ((owner->flags & F_CLASS) ||
         (param && param->kind == N_PARAM && param->start == owner->start))) {
      identical = 0;
    }
  }
  if (!identical || next->distributive != previous->distributive ||
      declaration_key(first) != declaration_key(n) ||
      (next->kind == ZX_FUNCTION && previous->kind == ZX_FUNCTION &&
       next->arity != previous->arity)) {
    source_diagnostic(
        n->source, n->a->start,
        "TS2403: subsequent variable declarations must have the same type");
  }
}

/* An implicit constructor depends on its specialized base. If that
 * specialization needs the very class whose base we are resolving, only
 * the static members are available to the factory at this use site. */
static void check_heritage_arguments(Check *c, Node *binding) {
  Symbol *derived = frontend_find(c->scope, binding->declaring_class->text, 0);
  for (Node *arg = binding->b->items; arg; arg = arg->next) {
    Symbol *symbol = arg->kind == N_NAME ? frontend_resolve(arg->symbol) : NULL;
    Node *decl = symbol ? symbol->declaration : NULL;
    Node *statics = decl && decl->kind == N_BIND ? decl->annotation : NULL;
    Node *shape = statics ? statics->declaring_class : NULL;
    if (!shape || (shape->flags & F_CONSTRUCT) || !shape->c ||
        shape->c->kind != N_TYPE_NAME ||
        !circular_query(shape->c, symbol->scope, derived, NULL, 0)) {
      continue;
    }
    Type *view = primitive(c, ZX_OBJECT);
    view->properties = frontend_symbol_type(c->frontend, symbol)->properties;
    arg->symbol = source_alloc(&c->frontend->arena, sizeof *symbol);
    *arg->symbol = *symbol;
    arg->symbol->type = view;
    arg->type = NULL;
  }
}

/* A local typeof this query observes the receiver and property narrowings
 * at the declaration. Keep the expression out of the emitted syntax tree. */
static Type *binding_type(Check *c, Node *query) {
  if (query->kind == N_TYPE_QUERY && !query->items && !(query->flags & F_CONSTRUCT)) {
    Node *root = query;
    while (root->a) {
      root = root->a;
    }
    if (root->kind == N_TYPE_QUERY && !strcmp(root->text, "this")) {
      Node *path = NULL;
      Node **tail = &path;
      for (Node *part = query; part; part = part->a) {
        Node *read = source_node(part->source, part->a ? N_GET : N_NAME, root->start);
        read->text = part->text;
        read->name_start = part->start;
        read->flags = part->flags & F_NAMESPACE;
        *tail = read;
        tail = &read->a;
        if (!part->a) {
          read->symbol = frontend_find(c->scope, "this", 0);
        }
      }
      Check local = *c;
      /* A type query never reads the constructor's field at runtime. */
      local.skip_constructor_reads = local.execution;
      return query->type = check_expression(&local, path, NULL);
    }
  }
  return frontend_type(c->frontend, c->scope, query);
}

void check_binding(Check *c, Node *n) {
  size_t before = c->frontend->arena.diagnostic_count;
  if (n->a->kind == N_NAME && n->a->symbol && n->a->symbol->declaration == n &&
      circular_query(binding_annotation(n), c->scope, n->a->symbol, NULL, 1)) {
    source_diagnostic(
        n->source, n->a->start,
        n->annotation
            ? "TS2502: '%s' is referenced in its own type annotation."
            : "TS7022: '%s' is referenced in its own initializer and needs a type.",
        n->a->text);
    binding_annotation(n)->type = n->a->symbol->type = primitive(c, TYPE_ANY);
  }
  int heritage = (n->flags & F_AMBIENT) && n->declaring_class && n->b &&
                 (n->b->kind == N_CALL || n->b->kind == N_NAME);
  if (heritage && n->b->kind == N_CALL) {
    check_heritage_arguments(c, n);
  }
  Type *declared = n->annotation ? binding_type(c, n->annotation) : NULL,
       *value = class_key_reference(n->a) ? check_member_name(c, n->b, declared)
                                          : check_expression(c, n->b, declared);
  if ((n->flags & F_AMBIENT) && n->annotation && n->annotation->kind == N_TYPE_OBJECT) {
    check_ambient_overrides(c, n->annotation, NULL);
  }
  if (heritage && before == c->frontend->arena.diagnostic_count &&
      value->kind != TYPE_ANY) {
    Type *bound = signature_bound(value);
    if (!value->constructor && !(bound && bound->constructor)) {
      source_diagnostic(n->source, n->b->start,
                        "TS2507: Type is not a constructor function type.");
    }
  }
  if ((n->flags & F_AMBIENT) && (n->flags & F_TEMPLATE) && !n->b &&
      n->a->kind == N_NAME && n->annotation && n->annotation->kind == N_TYPE_FUNCTION) {
    /* Each declaration contributes a signature, rather than assigning over
     * the callable type collected from all declarations of this symbol. */
    frontend_symbol_type(c->frontend, n->a->symbol);
    return;
  }
  if (n->flags & F_CONST_ENUM_INITIALIZER) {
    double number;
    if (enum_runtime_call(n->b)) {
      source_diagnostic(
          n->source, n->b->start,
          "TS2474: const enum member initializers must be constant expressions.");
    } else if (source_enum_number(n->b, &number) && !isfinite(number)) {
      source_diagnostic(
          n->source, n->b->start,
          isnan(number)
              ? "TS2478: 'const' enum member initializer was evaluated to NaN."
              : "TS2477: 'const' enum member initializer was evaluated to a non-finite "
                "value.");
    }
  }
  if ((n->flags & F_ENUM_INITIALIZER) &&
      !(frontend_kind(value) == ZX_STRING && enum_constant(n->b)) &&
      !check_assignable(value, primitive(c, ZX_NUMBER), 0)) {
    source_diagnostic(n->source, n->b->start,
                      "TS18033: Computed enum member value must be a number.");
    /* Avoid a second diagnostic on the generated reverse mapping. */
    value = primitive(c, ZX_NUMBER);
  }
  if (!declared && !n->b && (n->flags & F_AMBIENT) && n->a->kind == N_NAME) {
    source_diagnostic(n->source, n->a->start,
                      "TS7005: Variable '%s' implicitly has an 'any' type.",
                      n->a->text);
  }
  if (!declared && !n->b && n->a->kind != N_NAME &&
      (n->a->kind == N_ARRAY || n->a->kind == N_OBJECT)) {
    frontend_implicit_bindings(n->a);
    check_pattern(c, n->a, primitive(c, TYPE_ANY), 0);
    return;
  }
  if ((n->flags & F_CONST) && symbol_initializer(n->b, n->annotation, declared)) {
    value = n->b->type = declared;
  }
  if (declared && declared->kind == ZX_FUNCTION && declared->properties &&
      (n->flags & F_CONST) && n->b && n->b->kind == N_FUNCTION && value &&
      value->kind == ZX_FUNCTION && value != declared) {
    /* Assignments to properties of a const function participate in checking
     * its initializer. Subsequent writes still use the annotated type. */
    for (Symbol *field = declared->properties; field; field = field->next) {
      function_member(c, value, field->name);
    }
  }
  if (n->b) {
    /* Contextual object members report mismatches at their own keys. */
    int invalid_empty_pattern =
        n->a->kind == N_OBJECT && !n->a->items && declared &&
        (declared->kind == ZX_VOID || declared->kind == ZX_NULL);
    if (!invalid_empty_pattern && (n->a->kind == N_NAME || n->b->kind != N_OBJECT ||
                                   before == c->frontend->arena.diagnostic_count)) {
      require_initializer(c, n, n->b, value, declared);
    }
  } else if ((n->flags & F_CONST) && !(n->flags & F_AMBIENT)) {
    source_diagnostic(n->source, n->start,
                      "TS1155: 'const' declarations must be initialized.");
    if (!declared && n->a->kind == N_NAME) {
      source_diagnostic(n->source, n->a->start,
                        "TS7005: Variable '%s' implicitly has an 'any' type.",
                        n->a->text);
      value = primitive(c, TYPE_ANY);
    }
  }
  if ((n->flags & F_VAR) && n->a->kind == N_NAME) {
    Symbol *s = n->a->symbol;
    if (declared && !c->external_module && n->scope && !n->scope->owner &&
        n->scope->parent == c->frontend->builtins) {
      Symbol *global = frontend_find(c->frontend->builtins, n->a->text, 0);
      if (global && s != global && !strcmp(global->name, "Symbol")) {
        /* The global symbol constructor already has a value. Declaring its
         * type again neither shadows it nor makes it uninitialized. */
        if (!n->annotation || n->annotation->kind != N_TYPE_NAME ||
            !n->annotation->text || strcmp(n->annotation->text, "SymbolConstructor")) {
          source_diagnostic(
              n->source, n->start,
              "TS2403: subsequent variable declarations must have the same type");
        }
        if (!n->b) {
          s->alias = global;
          return;
        }
      } else if ((n->flags & F_AMBIENT) && global && global->builtin == -2 &&
                 declared->kind == ZX_OBJECT && declared->properties &&
                 !declared->name) {
        Type *previous = frontend_infer(c->frontend, c->frontend->builtins,
                                        &(Node){.kind = N_NAME,
                                                .text = n->a->text,
                                                .symbol = global,
                                                .source = n->source,
                                                .start = n->start});
        if (!check_assignable(declared, previous, 0) ||
            !check_assignable(previous, declared, 0)) {
          source_diagnostic(
              n->source, n->start,
              "TS2403: subsequent variable declarations must have the same type");
        }
      }
    }
    if (!declared && !n->b) {
      // An uninitialized declaration performs no assignment, including
      // when it repeats a parameter or an earlier initialized declaration.
      if (s->declaration == n) {
        s->type = primitive(c, TYPE_ANY);
        return;
      }
      if (n->flags & F_AMBIENT) {
        return;
      }
      value = primitive(c, TYPE_ANY);
    }
    /* A same-named var declares an outer variable while its initializer
     * writes to the catch parameter. They are not merged declarations. */
    if (s->declaration->kind == N_TRY) {
      Symbol *outer = frontend_find(s->scope->parent, s->name, 0);
      if (outer && outer->declaration == n) {
        outer->type = declared ? declared : frontend_widen(c->frontend, value);
      }
      return;
    }
    if (s->declaration == n && s->type && s->type->kind == TYPE_ANY &&
        s->type->syntax == n) {
      value = s->type;
    }
    if (s->declaration != n) {
      /* A class/var collision is a duplicate identifier, not a pair of
       * variable declarations to compare for type identity. */
      if (s->declaration->kind == N_BIND && !(s->declaration->flags & F_VAR) &&
          parse_class_factory(s->declaration->b)) {
        return;
      }
      Type *previous = frontend_symbol_type(c->frontend, s);
      Type *next = declared ? declared : frontend_widen(c->frontend, value);
      check_redeclaration(c, n, previous, next);
      if (n->b) {
        /* Even an invalid redeclaration executes its initializer. Retain
         * the binding's declared type when that initializer is incompatible. */
        check_assign(c, n->a, check_assignable(next, previous, 0) ? next : previous);
      }
      return;
    }
  }
  if (!declared && check_no_value(n->b) && n->a->kind == N_NAME &&
      !(n->flags & (n->b ? F_CONST | F_EXPORT : F_AMBIENT))) {
    // An unannotated let can take different types over its lifetime. Reads
    // see undefined, or its null, until an assignment supplies its current value.
    check_pattern(c, n->a, primitive(c, TYPE_UNKNOWN), 0);
    check_remember(c, n->a, n->b ? value : frontend_undefined(c->frontend));
    return;
  }
  Type *initial = value;
  // A const binding keeps its initializer's literal alternatives. Widen only
  // mutable bindings, whose later writes need the primitive type.
  if (!declared) {
    value = binding_source(
        c->frontend, c->scope, n->a, n->b,
        (n->flags & F_CONST) ? value : frontend_widen(c->frontend, value), 0);
  }
  pattern(c, n->a, declared ? declared : value, declared != NULL,
          declared ? NULL : n->b);
  if (n->b && (n->flags & F_VAR) && n->a->kind == N_NAME) {
    check_assign(c, n->a, declared ? declared : value);
  }
  /* A mutable boolean has both alternatives in its declared type. Its
   * initializer establishes just one until a write or control-flow join. */
  if (n->b && n->a->kind == N_NAME && !(n->flags & F_CONST) &&
      (declared ? declared : value)->kind == ZX_BOOLEAN &&
      initial->kind == TYPE_LITERAL && initial->element->kind == ZX_BOOLEAN) {
    check_remember(c, n->a, initial);
  }
  if (n->b && n->b == check_evolving_literal(n->a)) {
    check_assign(c, n->a, array_flow(c, n->b, NULL));
  }
  if (declared && declared->kind == TYPE_UNION && n->b &&
      (value->kind == ZX_ARRAY || value->kind == TYPE_LITERAL) &&
      n->a->kind == N_NAME && check_assignable(value, declared, 0)) {
    /* A broad constituent such as number in number | undefined
     * absorbs its literal. A literal union keeps the exact alternative. */
    if (value->kind == TYPE_LITERAL && check_assignable(value->element, declared, 0)) {
      value = value->element;
    }
    check_remember(c, n->a, assigned_union(c->frontend, declared, value));
  }
}
