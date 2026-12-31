#include "../checking/check.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* A union has only the index signatures shared by all its alternatives.
 * A string index accepts numeric keys, but it does not declare an additional
 * number signature that can be combined with a number-only dictionary. */
int check_index_signature(Type *type, int key) {
  if (type->kind == TYPE_UNION) {
    return check_index_signature(type->element, key) &&
           check_index_signature(type->result, key);
  }
  if (type->kind == TYPE_LITERAL ||
      (type->syntax && type->syntax->kind == N_TYPE_PARAMETER && type->element)) {
    return check_index_signature(type->element, key);
  }
  if (type->kind == ZX_ARRAY || type->kind == ZX_STRING) {
    return key == ZX_NUMBER;
  }
  if (type->kind != ZX_OBJECT && type->kind != ZX_FUNCTION) {
    return 0;
  }
  return key == ZX_NUMBER   ? type->number_index != NULL
         : key == ZX_STRING ? type->element != NULL
                            : type->symbol_index != NULL;
}

int check_declared_member(Type *type, const char *name) {
  if (type->kind == TYPE_UNION) {
    return check_declared_member(type->element, name) ||
           check_declared_member(type->result, name);
  }
  for (Symbol *p = type->properties; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      return 1;
    }
  }
  return 0;
}

static int numeric_name(const char *name) {
  return *name && (name[0] != '0' || !name[1]) && name[strspn(name, "0123456789")] == 0;
}

static int receiver_returns(Node *node, unsigned depth);

static int receiver_method(Symbol *field, unsigned depth) {
  Node *decl = field->declaration;
  Node *method = decl ? decl->b : NULL;
  Node *signature = field->type->syntax;
  Node *result = signature && signature->kind == N_TYPE_FUNCTION ? signature->a : NULL;
  if (method && method->kind == N_FUNCTION && (method->flags & F_METHOD_NAME)) {
    if (!method->annotation) {
      return field->type->result && field->type->result->kind == ZX_OBJECT &&
             receiver_returns(method->a, depth + 1) == 1;
    }
    result = method->annotation;
  }
  return result && result->kind == N_TYPE_NAME && !strcmp(result->text, "this");
}

/* Inferred methods have no signature syntax. Only returns of the receiver
 * (including a fluent call on this or super) are polymorphic. A method that
 * constructs another instance of the same class still returns the base. */
static int receiver_returns(Node *node, unsigned depth) {
  if (!node || node->kind == N_FUNCTION) {
    return 0;
  }
  if (depth > 64) {
    return -1;
  }
  if (node->kind == N_RETURN) {
    Node *expr = node->a;
    if (expr && expr->kind == N_NAME && !strcmp(expr->text, "this")) {
      return 1;
    }
    Node *get = expr && expr->kind == N_CALL ? expr->a : NULL;
    Node *object = get && get->kind == N_GET ? get->a : NULL;
    /* A super method is looked up on the base but invoked on this. The
     * parser records the home object in c and casts this to the base. */
    Node *receiver = object && object->kind == N_CAST && get->c ? object->a : object;
    if (!receiver || receiver->kind != N_NAME || !object->type ||
        (strcmp(receiver->text, "super") && strcmp(receiver->text, "this"))) {
      return -1;
    }
    for (Symbol *p = object->type->properties; p; p = p->next) {
      if (!strcmp(p->name, get->text)) {
        return receiver_method(p, depth) ? 1 : -1;
      }
    }
    return -1;
  }
  int found = 0;
  Node *children[] = {node->a, node->b, node->c, node->d, node->items};
  for (size_t i = 0; i < sizeof children / sizeof *children; i++) {
    for (Node *child = children[i]; child; child = i == 4 ? child->next : NULL) {
      int result = receiver_returns(child, depth + 1);
      if (result < 0) {
        return -1;
      }
      found |= result;
    }
  }
  return found;
}

Type *check_property(Frontend *f, Type *t, const char *name) {
  if (!t) {
    return NULL;
  }
  Type *receiver = t;
  t = frontend_expand_application(f, t);
  /* Look up members on the bound, retaining the original receiver through
   * every link in U extends T extends Base. */
  while (t && t->syntax && t->syntax->kind == N_TYPE_PARAMETER) {
    t = frontend_expand_application(f, t->element);
  }
  if (!t) {
    return NULL;
  }
  if (t->kind == TYPE_UNION) {
    if (numeric_name(name) && !check_index_signature(t, ZX_NUMBER) &&
        !check_index_signature(t, ZX_STRING) && !check_declared_member(t, name)) {
      return NULL;
    }
    Type *a = check_property(f, t->element, name),
         *b = check_property(f, t->result, name);
    return a && b ? check_union(f, a, b) : NULL;
  }
  if (t->kind == TYPE_LITERAL) {
    return check_property(f, t->element, name);
  }
  if (t->kind == TYPE_ANY) {
    return t->library_name ? frontend_webidl_member(f, t, name) : t;
  }
  if (t->library_name && !strcmp(t->library_name, "globalThis") && t->scope) {
    if (!strcmp(name, "globalThis")) {
      return t;
    }
    Symbol *s = frontend_find(t->scope, name, 0);
    if (!s) {
      Type *handler = frontend_window_handler(f, name);
      return handler ? handler : frontend_object_member(f, t, name);
    }
    if (s->scope != f->builtins && s->declaration &&
        s->declaration->kind != N_FUNCTION &&
        !(s->declaration->flags & (F_VAR | F_NAMESPACE))) {
      return NULL;
    }
    Node value = {.kind = N_NAME,
                  .text = name,
                  .symbol = s,
                  .source = s->declaration ? s->declaration->source : NULL};
    return frontend_infer(f, t->scope, &value);
  }
  for (Symbol *p = t->properties; p; p = p->next) {
    if (!strcmp(p->name, name)) {
      Type *value = frontend_expand_application(f, p->type);
      if (value->kind == ZX_FUNCTION && value->result != receiver &&
          receiver_method(p, 0)) {
        Type *bound = frontend_primitive(f, ZX_FUNCTION);
        *bound = *value;
        bound->result = receiver;
        value = bound;
      }
      return p->optional ? check_union(f, value, frontend_undefined(f)) : value;
    }
  }
  if (t->kind == ZX_ARRAY && t->syntax && t->syntax->kind == N_TYPE_TUPLE && !t->rest &&
      !strcmp(name, "length")) {
    Type *length = NULL;
    for (size_t i = t->required; i <= t->arity; i++) {
      length = frontend_union(f, length,
                              frontend_literal(f, &(Node){.number = i}, ZX_NUMBER));
    }
    return length;
  }
  if ((t->kind == ZX_ARRAY || t->kind == ZX_STRING) && !strcmp(name, "length")) {
    return frontend_primitive(f, ZX_NUMBER);
  }
  if (numeric_name(name)) {
    if (t->kind == ZX_STRING) {
      return frontend_primitive(f, ZX_STRING);
    }
    if ((t->kind == ZX_OBJECT || t->kind == ZX_FUNCTION) && t->number_index) {
      return t->number_index;
    }
    if (t->kind == ZX_ARRAY &&
        (!t->syntax || t->syntax->kind != N_TYPE_TUPLE || t->rest)) {
      return t->rest ? t->result : t->element;
    }
  }
  if ((t->kind == ZX_OBJECT || t->kind == ZX_FUNCTION) && t->element) {
    /* A named read selects the matching pattern before a broad string
     * index, independently of the order of the declarations. */
    Node *shape = t->syntax;
    if (shape && shape->kind == N_INTERFACE) {
      shape = shape->annotation;
    }
    Type *literal = NULL;
    int broad = 0;
    for (Node *index = shape && shape->kind == N_TYPE_OBJECT ? shape->items : NULL;
         index; index = index->next) {
      if (!index->text || strcmp(index->text, "[]") || !index->a || !index->a->type ||
          !index->annotation || !index->annotation->type) {
        continue;
      }
      Type *domain = index->a->type;
      if (domain->kind == ZX_STRING && domain->syntax &&
          domain->syntax->kind == N_TYPE_TEMPLATE) {
        if (!literal) {
          literal = frontend_literal(f, &(Node){.text = name}, ZX_STRING);
        }
        if (check_assignable(literal, domain, 0)) {
          return index->annotation->type;
        }
      } else if (domain->kind == ZX_STRING) {
        broad = 1;
      }
    }
    if (!literal || broad) {
      return t->element;
    }
  }
  if (t->kind == ZX_FUNCTION) {
    return frontend_function_member(f, t, name);
  }
  return t->kind == ZX_OBJECT || t->kind == TYPE_NON_PRIMITIVE ||
                 t->kind == TYPE_BIGINT || t->kind == TYPE_PROMISE
             ? frontend_object_member(f, t, name)
             : NULL;
}

// Contextual object fields can belong to just one union member. Ordinary
// property access still requires the field on every possible member.
Type *check_context_property(Frontend *f, Type *t, const char *name) {
  if (t && t->kind == TYPE_UNION) {
    return check_union(f, check_context_property(f, t->element, name),
                       check_context_property(f, t->result, name));
  }
  if (t && t->syntax && t->syntax->kind == N_PROPERTY &&
      (t->syntax->flags & F_MAPPED) && t->syntax->type && t->syntax->a &&
      t->syntax->a->kind == N_TYPE_KEYOF && !t->properties) {
    return t->syntax->type;
  }
  return check_property(f, t, name);
}

Type *check_index(Frontend *f, Type *object, Type *key) {
  if (object->kind == TYPE_INDEXED && key->syntax &&
      key->syntax->kind == N_TYPE_PARAMETER) {
    return frontend_indexed(f, object, key);
  }
  /* Resolve dependent mapped keys before splitting keyof or erasing a
   * parameter to its constraint. Remapped names have a different domain. */
  Node *map = object->syntax;
  if (map && map->kind == N_PROPERTY && (map->flags & F_MAPPED) && map->d &&
      map->type) {
    Type *origin = key->syntax && key->syntax->kind == N_TYPE_KEYOF && key->syntax->a
                       ? key->syntax->a->type
                       : NULL;
    if (origin && (origin == object || frontend_same_application(origin, object))) {
      return map->type;
    }
    /* Remapped names need not be invertible. Reading through a transformed
     * key must remain dependent until the mapping is instantiated. */
    if (map->a->type && map->a->type->syntax &&
        map->a->type->syntax->kind == N_TYPE_PARAMETER && map->d->type &&
        frontend_kind(key) == ZX_STRING) {
      if (map->d->type == map->a->type || !check_assignable(key, map->d->type, 0)) {
        return NULL;
      }
      Type *read = frontend_primitive(f, TYPE_INDEXED);
      read->element = object;
      read->result = key;
      return read;
    }
  }
  if (map && map->kind == N_PROPERTY && (map->flags & F_MAPPED) && !map->d && map->a &&
      map->a->type && map->type && key->syntax &&
      (key->syntax->kind == N_TYPE_PARAMETER || key->syntax->kind == N_TYPE_KEYOF) &&
      check_assignable(key, map->a->type, 0)) {
    return frontend_indexed(f, object, key);
  }
  if (key->syntax && key->syntax->kind == N_TYPE_KEYOF &&
      (object->kind == TYPE_UNION ||
       (object->syntax && object->syntax->kind == N_TYPE_INTERSECTION))) {
    return frontend_indexed(f, object, key);
  }
  if (object->syntax &&
      (object->syntax->kind == N_TYPE_PARAMETER ||
       (object->syntax->kind == N_TYPE_NAME &&
        (!strcmp(object->syntax->text, "Pick") ||
         !strcmp(object->syntax->text, "Record")))) &&
      key->syntax &&
      (key->syntax->kind == N_TYPE_PARAMETER || key->syntax->kind == N_TYPE_KEYOF)) {
    return frontend_indexed(f, object, key);
  }
  if (key->syntax && key->syntax->kind == N_TYPE_PARAMETER && key->element) {
    return check_index(f, object, key->element);
  }
  if (key->kind == TYPE_UNION) {
    Type *a = check_index(f, object, key->element),
         *b = check_index(f, object, key->result);
    return a && b ? check_union(f, a, b) : NULL;
  }
  if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element) {
    return check_index(f, object->element, key);
  }
  if (key->kind == TYPE_LITERAL &&
      (key->element->kind == ZX_STRING || key->element->kind == ZX_NUMBER)) {
    /* Literal types retain round-trip precision. Property names use the
     * shortest decimal spelling of the same numeric value. */
    char number[48];
    const char *name = key->name;
    if (key->element->kind == ZX_NUMBER) {
      zx_format_number(strtod(name, NULL), number, sizeof number);
      name = number;
    }
    Type *field = check_property(f, object, name);
    if (field || key->element->kind == ZX_STRING) {
      return field;
    }
  }
  if (object->kind == TYPE_UNION) {
    int kind = key->kind == TYPE_SYMBOL ? TYPE_SYMBOL : frontend_kind(key);
    if (kind == ZX_NUMBER && !check_index_signature(object, ZX_NUMBER)) {
      kind = ZX_STRING;
    }
    if ((kind == ZX_NUMBER || kind == ZX_STRING || kind == TYPE_SYMBOL) &&
        check_index_signature(object, kind)) {
      return frontend_indexed(f, object, frontend_primitive(f, kind));
    }
    return NULL;
  }
  if (object->kind == TYPE_ANY) {
    return object;
  }
  if (object->number_index &&
      (frontend_kind(key) == ZX_NUMBER || key->kind == TYPE_ANY)) {
    return object->number_index;
  }
  if ((object->kind == ZX_OBJECT || object->kind == ZX_FUNCTION) &&
      key->kind == TYPE_SYMBOL) {
    return object->symbol_index;
  }
  if ((object->kind == ZX_OBJECT || object->kind == ZX_FUNCTION) && object->element) {
    return object->element;
  }
  return NULL;
}

/* Keep the edit distance bounded and exclude inaccessible declarations. */
static size_t spelling_candidate(const char *name, size_t length, const char *candidate,
                                 size_t limit, size_t best, const char **suggestion) {
  size_t size = strlen(candidate);
  size_t delta = size > length ? size - length : length - size;
  if (delta > limit || delta * 10 >= best || (size < 3 && size != length)) {
    return best;
  }
  size_t row[65];
  for (size_t i = 0; i <= length; i++) {
    row[i] = i * 10;
  }
  for (size_t j = 1; j <= size; j++) {
    size_t diagonal = row[0];
    row[0] = j * 10;
    for (size_t i = 1; i <= length; i++) {
      unsigned char a = name[i - 1], b = candidate[j - 1];
      size_t replace = diagonal + (a == b ? 0 : tolower(a) == tolower(b) ? 1 : 20);
      size_t edit = (row[i] < row[i - 1] ? row[i] : row[i - 1]) + 10;
      diagonal = row[i];
      row[i] = replace < edit ? replace : edit;
    }
  }
  if (row[length] < best && (size >= 3 || row[length] < 10)) {
    *suggestion = candidate;
    return row[length];
  }
  return best;
}

static const char *suggest_name(Scope *scope, const char *name, int member, int space) {
  size_t length = strlen(name);
  if (!length || length > 64) {
    return NULL;
  }
  /* Distances in tenths: case changes cost one, insertions and deletions
   * ten, and an unrelated substitution costs a delete and an insert. */
  size_t best = (length * 2 / 5 + 1) * 10;
  size_t limit = length * 34 / 100;
  if (limit < 2) {
    limit = 2;
  }
  const char *suggestion = NULL;
  for (; scope; scope = scope->parent) {
    for (Symbol *s = scope->symbols; s; s = s->next) {
      int is_namespace =
          s->is_type == SYMBOL_NAMESPACE ||
          (!s->is_type && s->declaration && (s->declaration->flags & F_NAMESPACE));
      if ((space == SYMBOL_NAMESPACE ? !is_namespace : s->is_type != space) ||
          !s->name || (!member && !isalpha((unsigned char)*s->name)) ||
          !strcmp(name, s->name)) {
        continue;
      }
      best = spelling_candidate(name, length, s->name, limit, best, &suggestion);
    }
  }
  if (space == 1) {
    /* Utility types are resolved intrinsically, outside the lexical scopes. */
    static const char *const utilities[] = {
        "Awaited",     "Exclude", "Extract",    "InstanceType", "NoInfer",
        "NonNullable", "Omit",    "Parameters", "Partial",      "Pick",
        "Readonly",    "Record",  "Required",   "ReturnType",   "ThisParameterType"};
    for (size_t i = 0; i < sizeof utilities / sizeof *utilities; i++) {
      best = spelling_candidate(name, length, utilities[i], limit, best, &suggestion);
    }
  }
  return suggestion;
}

const char *frontend_suggest_type(Scope *scope, const char *name) {
  return suggest_name(scope, name, 0, 1);
}

const char *frontend_suggest_binding(Scope *scope, const char *name) {
  return suggest_name(scope, name, 0, 0);
}

const char *frontend_suggest_namespace(Scope *scope, const char *name) {
  return suggest_name(scope, name, 0, SYMBOL_NAMESPACE);
}

const char *frontend_suggest_member(Frontend *f, Type *object, const char *name) {
  if (object->kind == TYPE_UNION) {
    const char *suggestion = frontend_suggest_member(f, object->element, name);
    if (!suggestion) {
      suggestion = frontend_suggest_member(f, object->result, name);
    }
    return suggestion && check_property(f, object, suggestion) ? suggestion : NULL;
  }
  if (object->syntax && object->syntax->kind == N_TYPE_PARAMETER && object->element) {
    return frontend_suggest_member(f, object->element, name);
  }
  if (frontend_kind(object) == ZX_STRING) {
    /* Primitive methods live in the runtime API table rather than the
     * object's own symbol list. Include them in spelling suggestions. */
    Scope members = {.symbols = object->properties};
    size_t count = sizeof zx_string_api / sizeof *zx_string_api;
    Symbol *methods = source_alloc(&f->arena, count * sizeof *methods);
    for (size_t i = count; i; i--) {
      methods[i - 1].name = zx_string_api[i - 1].name;
      methods[i - 1].next = members.symbols;
      members.symbols = &methods[i - 1];
    }
    return suggest_name(&members, name, 1, 0);
  }
  return suggest_name(&(Scope){.symbols = object->properties}, name, 1, 0);
}

static int never_function(Type *type) {
  if (type && type->kind == TYPE_UNION) {
    return never_function(type->element) && never_function(type->result);
  }
  int kind = frontend_kind(type);
  return kind == ZX_NUMBER || kind == ZX_BOOLEAN || kind == ZX_STRING ||
         kind == ZX_ARRAY || kind == ZX_VOID || kind == ZX_NULL ||
         (kind == ZX_OBJECT && type->properties);
}

int check_own_member(Frontend *f, Type *type, const char *name) {
  if (type && type->kind == TYPE_UNION) {
    return check_own_member(f, type->element, name) &&
           check_own_member(f, type->result, name);
  }
  int kind = frontend_kind(type);
  if (kind == ZX_VOID || kind == ZX_NULL) {
    return 1;
  }
  if (kind != ZX_OBJECT || !type->properties) {
    return 0;
  }
  Type *member = check_property(f, type, name);
  return member && never_function(member);
}
