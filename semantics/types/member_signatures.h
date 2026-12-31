/* Builtins read as values need the same function, overload and predicate
 * nodes as user signatures. Build a fresh tree for each lookup because the
 * checker caches resolved types on the nodes, including receiver T and A. */
static Node *signature_node(Source *source, int kind, const char *text, int flags,
                            Node *a, Node *b, Node *items, Node *annotation,
                            Node *parameters) {
  Node *node = source_node(source, kind, 0);
  node->text = text;
  node->flags = flags;
  node->a = a;
  node->b = b;
  node->items = items;
  node->annotation = annotation;
  node->type_parameters = parameters;
  return node;
}

static Node *signature_list(Node **nodes) {
  for (size_t i = 0; nodes[i]; i++) {
    nodes[i]->next = nodes[i + 1];
  }
  return nodes[0];
}

#define LIST(...) signature_list((Node *[]){__VA_ARGS__, NULL})
#define TYPE(name) APPLY(name, NULL)
#define APPLY(name, arg)                                                               \
  signature_node(s, N_TYPE_NAME, #name, 0, NULL, NULL, arg, NULL, NULL)
#define UNARY(kind, flags, arg)                                                        \
  signature_node(s, kind, NULL, flags, arg, NULL, NULL, NULL, NULL)
#define ARRAY(arg) UNARY(N_TYPE_ARRAY, 0, arg)
#define READONLY(arg) UNARY(N_TYPE_ARRAY, F_READONLY, arg)
#define UNION(x, y) signature_node(s, N_TYPE_UNION, NULL, 0, x, y, NULL, NULL, NULL)
#define INDEX(key)                                                                     \
  signature_node(s, N_TYPE_INDEX, NULL, 0, TYPE(T), key, NULL, NULL, NULL)
#define IS(arg)                                                                        \
  signature_node(s, N_TYPE_PREDICATE, "value", 0, arg, NULL, NULL, NULL, NULL)
#define PARAM(name, flags, type)                                                       \
  signature_node(s, N_PARAM, NULL, flags,                                              \
                 signature_node(s, N_NAME, #name, 0, NULL, NULL, NULL, NULL, NULL),    \
                 NULL, NULL, type, NULL)
#define ARG(name, type) PARAM(name, 0, type)
#define OPT(name, type) PARAM(name, F_OPTIONAL, type)
#define REST(name, type) PARAM(name, F_REST, ARRAY(type))
#define GENERIC(name, bound, initial)                                                  \
  signature_node(s, N_TYPE_PARAMETER, #name, 0, initial, NULL, NULL, bound, NULL)
#define FN(params, args, result)                                                       \
  signature_node(s, N_TYPE_FUNCTION, NULL, 0, result, NULL, args, NULL, params)
#define CALL(args, result) FN(NULL, args, result)
#define OVERLOAD(...) UNARY(N_TYPE_OBJECT, 0, LIST(__VA_ARGS__))
#define OBJECT(prop)                                                                   \
  signature_node(s, N_TYPE_OBJECT, NULL, 0, NULL, NULL, prop, NULL, NULL)
#define VISIT(result)                                                                  \
  CALL(LIST(ARG(value, TYPE(T)), ARG(index, TYPE(number)), ARG(array, TYPE(A))), result)
#define TEST(result) LIST(ARG(predicate, VISIT(result)), OPT(self, TYPE(any)))
#define FOLD(acc)                                                                      \
  ARG(callback, CALL(LIST(ARG(previous, TYPE(acc)), ARG(current, TYPE(T)),             \
                          ARG(index, TYPE(number)), ARG(array, TYPE(A))),              \
                     TYPE(acc)))
#define MAYBE(name) UNION(TYPE(name), TYPE(undefined))
#define METHOD(key, signature)                                                         \
  static Node *signature_##key(Source *s) {                                            \
    return signature;                                                                  \
  }

METHOD(at, CALL(ARG(index, TYPE(number)), MAYBE(T)))
METHOD(concat,
       CALL(REST(items, UNION(TYPE(T), APPLY(ConcatArray, TYPE(T)))), ARRAY(TYPE(T))))
METHOD(copyWithin, CALL(LIST(ARG(target, TYPE(number)), ARG(start, TYPE(number)),
                             OPT(end, TYPE(number))),
                        TYPE(A)))
METHOD(entries,
       CALL(NULL, APPLY(ArrayIterator,
                        signature_node(s, N_TYPE_TUPLE, NULL, 0, NULL, NULL,
                                       LIST(TYPE(number), TYPE(T)), NULL, NULL))))
METHOD(every, CALL(TEST(TYPE(unknown)), TYPE(boolean)))
METHOD(fill,
       CALL(LIST(ARG(value, TYPE(T)), OPT(start, TYPE(number)), OPT(end, TYPE(number))),
            TYPE(A)))
METHOD(filter,
       OVERLOAD(FN(GENERIC(S, TYPE(T), NULL), TEST(IS(TYPE(S))), ARRAY(TYPE(S))),
                CALL(TEST(TYPE(unknown)), ARRAY(TYPE(T)))))
METHOD(find, OVERLOAD(FN(GENERIC(S, TYPE(T), NULL), TEST(IS(TYPE(S))), MAYBE(S)),
                      CALL(TEST(TYPE(unknown)), MAYBE(T))))
METHOD(findIndex, CALL(TEST(TYPE(unknown)), TYPE(number)))
METHOD(flatMap, FN(GENERIC(U, NULL, NULL),
                   LIST(ARG(callback, VISIT(UNION(TYPE(U), READONLY(TYPE(U))))),
                        OPT(self, TYPE(any))),
                   ARRAY(TYPE(U))))
METHOD(forEach,
       CALL(LIST(ARG(callback, VISIT(TYPE(void))), OPT(self, TYPE(any))), TYPE(void)))
METHOD(includes,
       CALL(LIST(ARG(element, TYPE(T)), OPT(from, TYPE(number))), TYPE(boolean)))
METHOD(indexOf,
       CALL(LIST(ARG(element, TYPE(T)), OPT(from, TYPE(number))), TYPE(number)))
METHOD(join, CALL(OPT(separator, TYPE(string)), TYPE(string)))
METHOD(keys, CALL(NULL, APPLY(ArrayIterator, TYPE(number))))
METHOD(map,
       FN(GENERIC(U, NULL, NULL),
          LIST(ARG(callback, VISIT(TYPE(U))), OPT(self, TYPE(any))), ARRAY(TYPE(U))))
METHOD(pop, CALL(NULL, MAYBE(T)))
METHOD(push, CALL(REST(items, TYPE(T)), TYPE(number)))
METHOD(reduce, OVERLOAD(CALL(FOLD(T), TYPE(T)),
                        CALL(LIST(FOLD(T), ARG(first, TYPE(T))), TYPE(T)),
                        FN(GENERIC(U, NULL, NULL), LIST(FOLD(U), ARG(first, TYPE(U))),
                           TYPE(U))))
METHOD(reverse, CALL(NULL, TYPE(A)))
METHOD(slice,
       CALL(LIST(OPT(start, TYPE(number)), OPT(end, TYPE(number))), ARRAY(TYPE(T))))
METHOD(some, CALL(TEST(TYPE(unknown)), TYPE(boolean)))
#define COMPARE OPT(compare, CALL(LIST(ARG(a, TYPE(T)), ARG(b, TYPE(T))), TYPE(number)))
METHOD(sort, CALL(COMPARE, TYPE(A)))
METHOD(toSorted, CALL(COMPARE, ARRAY(TYPE(T))))
#undef COMPARE
#define REMOVE                                                                         \
  CALL(LIST(ARG(start, TYPE(number)), OPT(count, TYPE(number))), ARRAY(TYPE(T)))
#define REPLACE                                                                        \
  CALL(LIST(ARG(start, TYPE(number)), ARG(count, TYPE(number)), REST(items, TYPE(T))), \
       ARRAY(TYPE(T)))
METHOD(splice, OVERLOAD(REMOVE, REPLACE))
METHOD(toSpliced, OVERLOAD(REPLACE, REMOVE))
#undef REPLACE
#undef REMOVE
METHOD(toReversed, CALL(NULL, ARRAY(TYPE(T))))
METHOD(toString, CALL(NULL, TYPE(string)))
METHOD(values, CALL(NULL, APPLY(ArrayIterator, TYPE(T))))
METHOD(with, CALL(LIST(ARG(index, TYPE(number)), ARG(value, TYPE(T))), ARRAY(TYPE(T))))
#define INPUT ARG(items, UNION(APPLY(Iterable, TYPE(T)), APPLY(ArrayLike, TYPE(T))))
METHOD(from, OVERLOAD(FN(GENERIC(T, NULL, NULL), INPUT, ARRAY(TYPE(T))),
                      FN(LIST(GENERIC(T, NULL, NULL), GENERIC(U, NULL, NULL)),
                         LIST(INPUT,
                              ARG(map, CALL(LIST(ARG(value, TYPE(T)),
                                                 ARG(index, TYPE(number))),
                                            TYPE(U))),
                              OPT(self, TYPE(any))),
                         ARRAY(TYPE(U)))))
#undef INPUT
METHOD(isArray, CALL(ARG(value, TYPE(any)), IS(ARRAY(TYPE(any)))))
METHOD(of, FN(GENERIC(T, NULL, NULL), REST(items, TYPE(T)), ARRAY(TYPE(T))))
#define VALUES                                                                         \
  GENERIC(T, UNION(READONLY(TYPE(unknown)), source_node(s, N_TYPE_TUPLE, 0)), NULL)
METHOD(all, FN(VALUES, ARG(values, TYPE(T)),
               APPLY(Promise,
                     OBJECT(signature_node(s, N_PROPERTY, "P", F_TYPE_ONLY | F_MAPPED,
                                           UNARY(N_TYPE_KEYOF, 0, TYPE(T)), NULL, NULL,
                                           APPLY(Awaited, INDEX(TYPE(P))), NULL)))))
METHOD(race, FN(VALUES, ARG(values, TYPE(T)),
                APPLY(Promise, APPLY(Awaited, INDEX(TYPE(number))))))
#undef VALUES
METHOD(reject, FN(GENERIC(T, NULL, TYPE(never)), OPT(reason, TYPE(any)),
                  APPLY(Promise, TYPE(T))))
METHOD(resolve, OVERLOAD(CALL(NULL, APPLY(Promise, TYPE(void))),
                         FN(GENERIC(T, NULL, NULL),
                            ARG(value, UNION(TYPE(T), APPLY(PromiseLike, TYPE(T)))),
                            APPLY(Promise, APPLY(Awaited, TYPE(T))))))
METHOD(fromCharCode, CALL(REST(codes, TYPE(number)), TYPE(string)))
METHOD(fromCodePoint, CALL(REST(codePoints, TYPE(number)), TYPE(string)))
METHOD(raw,
       CALL(LIST(ARG(template,
                     OBJECT(signature_node(
                         s, N_PROPERTY, "raw", F_TYPE_ONLY, NULL, NULL, NULL,
                         UNION(READONLY(TYPE(string)), APPLY(ArrayLike, TYPE(string))),
                         NULL))),
                 REST(substitutions, TYPE(any))),
            TYPE(string)))

#undef LIST
#undef TYPE
#undef APPLY
#undef UNARY
#undef ARRAY
#undef READONLY
#undef UNION
#undef INDEX
#undef IS
#undef PARAM
#undef ARG
#undef OPT
#undef REST
#undef GENERIC
#undef FN
#undef CALL
#undef OVERLOAD
#undef OBJECT
#undef VISIT
#undef TEST
#undef FOLD
#undef MAYBE
#undef METHOD

/* Keep declaration order for keyof Array. Aliases use the same builder. */
static const struct {
  const char *owner, *name;
  Node *(*signature)(Source *);
} member_values[] = {
    {"Array", "at", signature_at},
    {"Array", "concat", signature_concat},
    {"Array", "copyWithin", signature_copyWithin},
    {"Array", "entries", signature_entries},
    {"Array", "every", signature_every},
    {"Array", "fill", signature_fill},
    {"Array", "filter", signature_filter},
    {"Array", "find", signature_find},
    {"Array", "findIndex", signature_findIndex},
    {"Array", "findLast", signature_find},
    {"Array", "findLastIndex", signature_findIndex},
    {"Array", "flatMap", signature_flatMap},
    {"Array", "forEach", signature_forEach},
    {"Array", "includes", signature_includes},
    {"Array", "indexOf", signature_indexOf},
    {"Array", "join", signature_join},
    {"Array", "keys", signature_keys},
    {"Array", "lastIndexOf", signature_indexOf},
    {"Array", "map", signature_map},
    {"Array", "pop", signature_pop},
    {"Array", "push", signature_push},
    {"Array", "reduce", signature_reduce},
    {"Array", "reduceRight", signature_reduce},
    {"Array", "reverse", signature_reverse},
    {"Array", "shift", signature_pop},
    {"Array", "slice", signature_slice},
    {"Array", "some", signature_some},
    {"Array", "sort", signature_sort},
    {"Array", "splice", signature_splice},
    {"Array", "toReversed", signature_toReversed},
    {"Array", "toSorted", signature_toSorted},
    {"Array", "toSpliced", signature_toSpliced},
    {"Array", "toString", signature_toString},
    {"Array", "unshift", signature_push},
    {"Array", "values", signature_values},
    {"Array", "with", signature_with},
    {"ArrayConstructor", "from", signature_from},
    {"ArrayConstructor", "isArray", signature_isArray},
    {"ArrayConstructor", "of", signature_of},
    {"PromiseConstructor", "all", signature_all},
    {"PromiseConstructor", "race", signature_race},
    {"PromiseConstructor", "reject", signature_reject},
    {"PromiseConstructor", "resolve", signature_resolve},
    {"StringConstructor", "fromCharCode", signature_fromCharCode},
    {"StringConstructor", "fromCodePoint", signature_fromCodePoint},
    {"StringConstructor", "raw", signature_raw},
};
