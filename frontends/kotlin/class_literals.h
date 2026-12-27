#include "../java/parser.h"

/* Resolve after all declarations are known, including later package files. */
struct ClassLiteral {
  Source *source;
  size_t position;
  Text type, key;
  struct ClassLiteral *next;
};

static Text class_literal(Parser *p, Text first, size_t position) {
  Parser look = *p;
  Text type = lookup(p->type_imports, first);
  if (!type) {
    type = first;
  }
  while (take(&look, ".")) {
    if (!letter(*look.token)) {
      return NULL;
    }
    type = fmt(p, "%s.%s", type, next(&look));
  }
  if (!take(&look, ":") || !take(&look, ":") || !take(&look, "class")) {
    return NULL;
  }
  need(&look, ".");
  need(&look, "java");
  *p = look;
  struct ClassLiteral *item = source_alloc(p->src->arena, sizeof *item);
  *item = (struct ClassLiteral){p->src, position, type, fmt(p, "$class%u", ++p->serial),
                                p->literals};
  p->literals = item;
  return item->key;
}

static Text class_binary_name(Parser *p, Text type) {
  Text local = lookup(p->source_types, type);
  if (local) {
    return local;
  }

  static const struct {
    Text kotlin, java;
  } types[] = {{"Any", "java.lang.Object"},
               {"String", "java.lang.String"},
               {"Unit", "kotlin.Unit"},
               {"Number", "java.lang.Number"},
               {"CharSequence", "java.lang.CharSequence"},
               {"Throwable", "java.lang.Throwable"},
               {"Nothing", "java.lang.Void"},
               {"Int", "int"},
               {"Long", "long"},
               {"Double", "double"},
               {"Float", "float"},
               {"Byte", "byte"},
               {"Short", "short"},
               {"Boolean", "boolean"},
               {"Char", "char"},
               {"IntArray", "[I"},
               {"LongArray", "[J"},
               {"DoubleArray", "[D"},
               {"FloatArray", "[F"},
               {"ByteArray", "[B"},
               {"ShortArray", "[S"},
               {"BooleanArray", "[Z"},
               {"CharArray", "[C"}};

  Text simple = !strncmp(type, "kotlin.", 7) ? type + 7 : type;
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(simple, types[i].kotlin)) {
      return types[i].java;
    }
  }
  return java_sdk_binary_name(type);
}

static Text class_descriptors(Parser *p) {
  Binding *keys = NULL;
  Text declarations = "class $JavaClass { readonly name:string; "
                      "constructor(name:string){this.name=name;} "
                      "getName():string{return this.name;} }\n";
  Text aliases = "";
  for (struct ClassLiteral *item = p->literals; item; item = item->next) {
    Text binary = class_binary_name(p, item->type);
    if (!binary) {
      source_error(item->source, item->position, "unresolved Kotlin class '%s'",
                   item->type);
    }
    Text key = lookup(keys, binary);
    if (key) {
      aliases = fmt(p, "%sconst %s=%s;\n", aliases, item->key, key);
    } else {
      associate(p, &keys, binary, item->key);
      declarations = fmt(p, "%sconst %s=new $JavaClass(\"%s\");\n", declarations,
                         item->key, binary);
    }
  }
  return fmt(p, "%s%s", declarations, aliases);
}
