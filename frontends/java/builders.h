/* Java overload selection precedes numeric lowering. A char and an int
 * otherwise arrive at the same generated method as a number. */
static const char *builder_method(Java *j, const char *kind, const char *name) {
  write_word(j, format(j, ".%s(", name));
  expect(j, "(");
  int index = 0;
  if (!token_is(&j->l, ")")) {
    do {
      if (index) {
        write_word(j, ",");
      }
      size_t start = j->length;
      const char *arg = operation(j, 2);
      if (((!strcmp(name, "append") || !strcmp(name, "print") ||
            !strcmp(name, "println")) &&
           index == 0) ||
          (!strcmp(name, "insert") && index == 1)) {
        if (!strcmp(arg, "char")) {
          wrap(j, start, "String.fromCharCode(", ")");
        }
        if (!strcmp(arg, "float") || !strcmp(arg, "double")) {
          wrap(j, start, "$builderDecimal(", ")");
        }
      }
      index++;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  if (!strcmp(name, "charAt")) {
    return "char";
  }
  if (!strcmp(name, "toString") || !strcmp(name, "substring")) {
    return "String";
  }
  if (!strcmp(name, "subSequence")) {
    return "CharSequence";
  }
  if (!strcmp(name, "append") || !strcmp(name, "appendCodePoint") ||
      !strcmp(name, "delete") || !strcmp(name, "deleteCharAt") ||
      !strcmp(name, "insert") || !strcmp(name, "repeat") || !strcmp(name, "replace") ||
      !strcmp(name, "reverse")) {
    return kind;
  }
  if (!strcmp(name, "print") || !strcmp(name, "println") ||
      !strcmp(name, "setLength") || !strcmp(name, "getChars") ||
      !strcmp(name, "setCharAt") || !strcmp(name, "ensureCapacity") ||
      !strcmp(name, "trimToSize")) {
    return "void";
  }
  return "int";
}
