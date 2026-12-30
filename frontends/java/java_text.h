#include "character.h"

/* Resolve java.lang only in unshadowed scopes, keeping Java overload types
 * available until after primitive and reference arguments have been read. */
static const char *java_text_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look = j->l;
  int make = token_take(&look, "new");
  const char *op = NULL;
  if (make) {
    if (token_take(&look, "java")) {
      if (!token_take(&look, ".") || !token_take(&look, "lang") ||
          !token_take(&look, ".")) {
        return NULL;
      }
    } else if (lookup(j->declared_types, "String")) {
      return NULL;
    }
    if (!token_take(&look, "String") || !token_is(&look, "(")) {
      return NULL;
    }
    op = "new";
  }
  const char *classes[] = {"java.lang.Character", "java.lang.String",
                           "java.lang.CharSequence", NULL};
  int i = 0;
  if (!make) {
    for (; classes[i]; i++) {
      op = sdk_call(j, classes[i], &look);
      if (!op) {
        op = sdk_call(j, classes[i] + 10, &look);
      }
      if (op) {
        break;
      }
    }
    if (!op) {
      return NULL;
    }
  }
  if (!make && i == 0) {
    static const char *names[] = {"charCount",
                                  "codePointAt",
                                  "codePointBefore",
                                  "codePointCount",
                                  "offsetByCodePoints",
                                  "highSurrogate",
                                  "lowSurrogate",
                                  "isBmpCodePoint",
                                  "isHighSurrogate",
                                  "isLowSurrogate",
                                  "isISOControl",
                                  "isSpace",
                                  "isSpaceChar",
                                  "isSupplementaryCodePoint",
                                  "isSurrogate",
                                  "isSurrogatePair",
                                  "isValidCodePoint",
                                  "isWhitespace",
                                  "toChars",
                                  "toCodePoint",
                                  "forDigit",
                                  NULL};
    int n = 0;
    while (names[n] && strcmp(op, names[n])) {
      n++;
    }
    if (!names[n]) {
      return character_call(j, op, look);
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->java_text = j->builders = j->pipelines = 1;
    write_word(j, "$characterOp");
    int count = argument_list(j, format(j, "'%s'", op));
    if (!strncmp(op, "is", 2)) {
      return "boolean";
    }
    if (!strcmp(op, "toChars") && count == 1) {
      return "char[]";
    }
    if (!strcmp(op, "highSurrogate") || !strcmp(op, "lowSurrogate") ||
        !strcmp(op, "forDigit")) {
      return "char";
    }
    return "int";
  }
  if (i == 2 && strcmp(op, "compare")) {
    return NULL;
  }
  if (!make && i == 1 && strcmp(op, "copyValueOf") && strcmp(op, "valueOf") &&
      strcmp(op, "join")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->java_text = j->builders = j->pipelines = 1;
  expect(j, "(");
  write_word(j, format(j, "$stringFactory('%s'", op));
  const char *first = "";
  int count = 0;
  if (!token_is(&j->l, ")")) {
    do {
      write_word(j, ",");
      const char *type = operation(j, 2);
      if (!count) {
        first = type;
      }
      count++;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, format(j, ",'%s')", first));
  return i == 2 ? "int" : "String";
}

static const char *java_text_method(Java *j, size_t start, const char *name,
                                    int sequence) {
  if (!sequence && (!strcmp(name, "matches") || !strcmp(name, "split") ||
                    !strcmp(name, "splitWithDelimiters") ||
                    !strcmp(name, "replaceAll") || !strcmp(name, "replaceFirst"))) {
    j->scan = 1;
    wrap(j, start, format(j, "$stringRegex('%s',", name), "");
    expect(j, "(");
    write_word(j, ",");
    expression(j, "String");
    int second = take(j, ",");
    if (second) {
      write_word(j, ",");
      expression(j, !strncmp(name, "split", 5) ? "int" : "String");
    }
    if ((second && !strcmp(name, "matches")) ||
        (!second && strcmp(name, "matches") && strcmp(name, "split"))) {
      error(j, "wrong argument count for String regular expression");
    }
    expect(j, ")");
    write_word(j, ")");
    return !strcmp(name, "matches")     ? "boolean"
           : !strncmp(name, "split", 5) ? "String[]"
                                        : "String";
  }

  static const struct {
    const char *name, *type;
  } ops[] = {{"isEmpty", "boolean"},
             {"chars", "java.util.stream.IntStream"},
             {"codePoints", "java.util.stream.IntStream"},
             {"lines", "java.util.stream.Stream"},
             {"codePointAt", "int"},
             {"codePointBefore", "int"},
             {"codePointCount", "int"},
             {"offsetByCodePoints", "int"},
             {"equals", "boolean"},
             {"equalsIgnoreCase", "boolean"},
             {"contentEquals", "boolean"},
             {"compareTo", "int"},
             {"compareToIgnoreCase", "int"},
             {"contains", "boolean"},
             {"isBlank", "boolean"},
             {"strip", "String"},
             {"stripLeading", "String"},
             {"stripTrailing", "String"},
             {"trim", "String"},
             {"toCharArray", "char[]"},
             {"getChars", "void"},
             {"getBytes", "byte[]"},
             {"toUpperCase", "String"},
             {"toLowerCase", "String"},
             {"regionMatches", "boolean"},
             {"hashCode", "int"},
             {"replace", "String"},
             {"indexOf", "int"},
             {"lastIndexOf", "int"},
             {"indent", "String"},
             {"stripIndent", "String"},
             {"translateEscapes", "String"},
             {"transform", ""},
             {"intern", "String"},
             {NULL, NULL}};

  int i = 0;
  while (ops[i].name && strcmp(ops[i].name, name)) {
    i++;
  }
  if (!ops[i].name || (sequence && i > 2)) {
    return NULL;
  }
  j->java_text = j->builders = j->pipelines = 1;
  wrap(j, start, format(j, "$stringOp('%s',", name), "");
  expect(j, "(");
  if (!token_is(&j->l, ")")) {
    do {
      write_word(j, ",");
      expression(j, NULL);
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  return ops[i].type;
}
