/* The types of builtin functions that a program reads without calling them, as in
 * `const { slice } = Array.prototype` or `codes.map(String.fromCharCode)`. A direct
 * call has checks of its own. The signatures are TypeScript's, from lib.es5.d.ts and
 * its later parts; T is the element type and A the array type itself. */
#define VISIT "value: T, index: number, array: A"
#define FOLD(U) "(previous: " U ", current: T, index: number, array: A) => " U

static const struct {
  const char *owner, *name, *text;
} member_values[] = {
    {"Array", "at", "(index: number) => T | undefined"},
    {"Array", "concat", "(...items: (T | ConcatArray<T>)[]) => T[]"},
    {"Array", "copyWithin", "(target: number, start: number, end?: number) => A"},
    {"Array", "entries", "() => ArrayIterator<[number, T]>"},
    {"Array", "every", "(predicate: (" VISIT ") => unknown, self?: any) => boolean"},
    {"Array", "fill", "(value: T, start?: number, end?: number) => A"},
    {"Array", "filter",
     "{ <S extends T>(predicate: (" VISIT ") => value is S, self?: any): S[];"
     " (predicate: (" VISIT ") => unknown, self?: any): T[] }"},
    {"Array", "find",
     "{ <S extends T>(predicate: (" VISIT ") => value is S, self?: any): S | undefined;"
     " (predicate: (" VISIT ") => unknown, self?: any): T | undefined }"},
    {"Array", "findIndex", "(predicate: (" VISIT ") => unknown, self?: any) => number"},
    {"Array", "findLast",
     "{ <S extends T>(predicate: (" VISIT ") => value is S, self?: any): S | undefined;"
     " (predicate: (" VISIT ") => unknown, self?: any): T | undefined }"},
    {"Array", "findLastIndex",
     "(predicate: (" VISIT ") => unknown, self?: any) => number"},
    {"Array", "flatMap",
     "<U>(callback: (" VISIT ") => U | readonly U[], self?: any) => U[]"},
    {"Array", "forEach", "(callback: (" VISIT ") => void, self?: any) => void"},
    {"Array", "includes", "(element: T, from?: number) => boolean"},
    {"Array", "indexOf", "(element: T, from?: number) => number"},
    {"Array", "join", "(separator?: string) => string"},
    {"Array", "keys", "() => ArrayIterator<number>"},
    {"Array", "lastIndexOf", "(element: T, from?: number) => number"},
    {"Array", "map", "<U>(callback: (" VISIT ") => U, self?: any) => U[]"},
    {"Array", "pop", "() => T | undefined"},
    {"Array", "push", "(...items: T[]) => number"},
    {"Array", "reduce",
     "{ (callback: " FOLD("T") "): T; (callback: " FOLD(
         "T") ", first: T): T;"
              " <U>(callback: " FOLD("U") ", first: U): U }"},
    {"Array", "reduceRight",
     "{ (callback: " FOLD("T") "): T; (callback: " FOLD(
         "T") ", first: T): T;"
              " <U>(callback: " FOLD("U") ", first: U): U }"},
    {"Array", "reverse", "() => A"},
    {"Array", "shift", "() => T | undefined"},
    {"Array", "slice", "(start?: number, end?: number) => T[]"},
    {"Array", "some", "(predicate: (" VISIT ") => unknown, self?: any) => boolean"},
    {"Array", "sort", "(compare?: (a: T, b: T) => number) => A"},
    {"Array", "splice",
     "{ (start: number, count?: number): T[];"
     " (start: number, count: number, ...items: T[]): T[] }"},
    {"Array", "toReversed", "() => T[]"},
    {"Array", "toSorted", "(compare?: (a: T, b: T) => number) => T[]"},
    {"Array", "toSpliced",
     "{ (start: number, count: number, ...items: T[]): T[];"
     " (start: number, count?: number): T[] }"},
    {"Array", "toString", "() => string"},
    {"Array", "unshift", "(...items: T[]) => number"},
    {"Array", "values", "() => ArrayIterator<T>"},
    {"Array", "with", "(index: number, value: T) => T[]"},
    {"ArrayConstructor", "from",
     "{ <T>(items: Iterable<T> | ArrayLike<T>): T[];"
     " <T, U>(items: Iterable<T> | ArrayLike<T>, map: (value: T, index: number) => U,"
     " self?: any): U[] }"},
    {"ArrayConstructor", "isArray", "(value: any) => value is any[]"},
    {"ArrayConstructor", "of", "<T>(...items: T[]) => T[]"},
    {"PromiseConstructor", "all",
     "<T extends readonly unknown[] | []>(values: T) =>"
     " Promise<{ [P in keyof T]: Awaited<T[P]> }>"},
    {"PromiseConstructor", "race",
     "<T extends readonly unknown[] | []>(values: T) => Promise<Awaited<T[number]>>"},
    {"PromiseConstructor", "reject", "<T = never>(reason?: any) => Promise<T>"},
    {"PromiseConstructor", "resolve",
     "{ (): Promise<void>; <T>(value: T | PromiseLike<T>): Promise<Awaited<T>> }"},
    {"StringConstructor", "fromCharCode", "(...codes: number[]) => string"},
    {"StringConstructor", "fromCodePoint", "(...codePoints: number[]) => string"},
    {"StringConstructor", "raw",
     "(template: { raw: readonly string[] | ArrayLike<string> },"
     " ...substitutions: any[]) => string"},
};

#undef VISIT
#undef FOLD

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
    source->text = member_values[i].text;
    source->length = strlen(source->text);
    extern Node *compiler_parse_type(Source *);
    Node *syntax = compiler_parse_type(source);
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
