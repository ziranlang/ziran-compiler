/* The generated masks describe direct superclass delegation all the way to
 * Throwable. Specialized exception constructors are not covered by this path. */
typedef struct {
  const char *name;
  unsigned signatures;
} ThrowableType;

#include "jdk_throwables.h"

static const ThrowableType *throwable_type(const char *name) {
  size_t low = 0, high = sizeof jdk_throwables / sizeof *jdk_throwables;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    int order = strcmp(name, jdk_throwables[middle].name);
    if (!order) {
      return &jdk_throwables[middle];
    }
    if (order < 0) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return NULL;
}

static const ThrowableType *throwable_constructor(Java *j) {
  Lexer look = j->l;
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *name = look.token.text;
  Name *import = lookup(j->declared_types, name);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    name = import->type;
  }
  lex_next(&look);
  if (!import && token_is(&look, "(")) {
    name = format(j, "java.lang.%s", name);
  }
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    name = format(j, "%s.%s", name, look.token.text);
    lex_next(&look);
  }
  const ThrowableType *type = token_is(&look, "(") ? throwable_type(name) : NULL;
  if (type) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
  }
  return type;
}

/* Java constructors carry a binary class name, C99 bindings throw named
 * records, and generated Error instances carry a simple type as their tag. */
static const char catch_support[] =
    "function $javaCatches(e:any, type:string):boolean { "
    "const actual = typeof e.typeName === 'string' ? e.typeName : 'java.lang.' + "
    "(typeof e.name === 'string' && e.name !== 'Error' ? e.name : e.message); "
    "if (type === 'IndexOutOfBoundsException' && "
    "    (actual === 'java.lang.ArrayIndexOutOfBoundsException' || "
    "     actual === 'java.lang.StringIndexOutOfBoundsException')) return true; "
    "return actual === 'java.lang.' + type || (type === 'ReflectiveOperationException' "
    "&& (actual === 'java.lang.IllegalAccessException' || "
    "actual === 'java.lang.NoSuchFieldException')); } ";

/* Use the runtime error stack while preserving Java’s nullable message. */
static const char throwable_support[] =
    "class $JavaThrowable extends Error { "
    "  typeName: string; cause: $JavaThrowable | null; "
    "  constructor(name: string, message: string | null, cause: $JavaThrowable | null) "
    "{ "
    "    super(); this.typeName=name; this.message=message as any; this.cause=cause; } "
    "  getMessage(): string | null { return this.message; } "
    "  getLocalizedMessage(): string | null { return this.getMessage(); } "
    "  getCause(): $JavaThrowable { return this.cause as $JavaThrowable; } "
    "  toString(): string { const m=this.getLocalizedMessage(); return m===null ? "
    "this.typeName : this.typeName+': '+m; } "
    "} "
    "function $withCause(name: string, cause: $JavaThrowable | null): $JavaThrowable { "
    " return new $JavaThrowable(name, cause===null ? null : cause.toString(), cause); "
    "} ";

static void construct_throwable(Java *j, const ThrowableType *type) {
  j->throwables = 1;
  const char *binary = sdk_type_info(type->name)->binary;
  size_t start = j->length;
  expect(j, "(");
  unsigned signature = 1;
  if (!token_is(&j->l, ")")) {
    const char *first = operation(j, 2);
    if (take(j, ",")) {
      signature = 8;
      write_word(j, ",");
      expression(j, NULL);
    } else {
      signature = throwable_type(first) || !(type->signatures & 2) ? 4 : 2;
    }
  }
  expect(j, ")");
  if (!(type->signatures & signature)) {
    error(j, "unsupported JDK throwable constructor");
  }
  if (signature == 4) {
    wrap(j, start, format(j, "$withCause('%s',", binary), ")");
  } else {
    wrap(j, start, format(j, "new $JavaThrowable('%s',", binary),
         signature == 1   ? "null,null)"
         : signature == 2 ? ",null)"
                          : ")");
  }
}
