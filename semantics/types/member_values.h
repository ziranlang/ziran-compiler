/* The types of builtin functions that a program reads without calling them, as in
 * `const { slice } = Array.prototype` or `codes.map(String.fromCharCode)`. A direct
 * call has checks of its own. The signatures are TypeScript's, from lib.es5.d.ts and
 * its later parts; T is the element type and A the array type itself. */
#include "member_signatures.h"

/* The type of member NAME of OWNER, or NULL. ARRAY is the array it is read from. */
static Type *member_value(Frontend *f, const char *owner, Type *array,
                          const char *name) {
  for (size_t i = 0; i < sizeof member_values / sizeof *member_values; i++) {
    if (strcmp(member_values[i].name, name) || strcmp(member_values[i].owner, owner)) {
      continue;
    }
    const ArrayMethod *method = array ? frontend_array_method(name) : NULL;
    if (method && method->mutates && array->readonly_array) {
      return NULL;
    }
    Source *source = source_alloc(&f->arena, sizeof *source);
    source->arena = &f->arena;
    source->path = owner;
    source->text = "";
    Node *syntax = member_values[i].signature(source);
    if (!f->library) {
      f->library = frontend_scope(f, NULL, NULL);
    }
    Scope *scope = frontend_scope(f, f->library, NULL);
    if (array) {
      Type *item = frontend_element(f, array);
      Node *use = source_node(source, N_TYPE_NAME, 0);
      frontend_declare(f, scope, "T", use, 1)->type =
          item ? item : frontend_primitive(f, TYPE_ANY);
      frontend_declare(f, scope, "A", use, 1)->type = array;
    }
    return frontend_type(f, scope, syntax);
  }
  return NULL;
}

/* The type of a static function of a constructor, or of a prototype's method. */
static Type *constructor_member_value(Frontend *f, Node *n) {
  if (n->kind != N_GET) {
    return NULL;
  }
  int owner = frontend_builtin(n->a);
  if (owner == ZX_BUILTIN_PROTOTYPE) {
    owner = frontend_builtin(n->a->a);
    int kind = owner == ZX_BUILTIN_STRING    ? ZX_STRING
               : owner == ZX_BUILTIN_NUMBER  ? ZX_NUMBER
               : owner == ZX_BUILTIN_BOOLEAN ? ZX_BOOLEAN
                                             : -1;
    return kind < 0 ? NULL
                    : frontend_primitive_member(f, NULL, frontend_primitive(f, kind),
                                                n->text);
  }
  const char *name = owner == ZX_BUILTIN_STRING  ? "StringConstructor"
                     : owner == ZX_BUILTIN_ARRAY ? "ArrayConstructor"
                     : owner == FRONTEND_PROMISE ? "PromiseConstructor"
                                                 : NULL;
  return name ? member_value(f, name, NULL, n->text) : NULL;
}
