/* Each stream stage pulls only as much as the downstream terminal requests.
 * Keep primitive stream element kinds when lowering implicit lambda parameters. */
static const char *pipe_owners[] = {
    "java.util.stream.IntStream",    "java.util.stream.LongStream",
    "java.util.stream.DoubleStream", "java.util.stream.Stream",
    "java.util.OptionalInt",         "java.util.OptionalLong",
    "java.util.OptionalDouble",      "java.util.Optional"};

static const char *pipeline_kind(const char *owner) {
  static const char *kinds[] = {"Int", "Long", "Double", ""};
  if (!strcmp(owner, "$SplitCursor") || !strcmp(owner, "$PipeIterator")) {
    return "";
  }
  if (!strcmp(owner, "$BoxedDoubles") || !strcmp(owner, "$BoxedDoubleOptional") ||
      !strcmp(owner, "$DoubleIterator") || !strcmp(owner, "$DoubleStatistics")) {
    return "Double";
  }
  for (int i = 0; i < 8; i++) {
    if (!strcmp(owner, pipe_owners[i])) {
      return kinds[i % 4];
    }
  }
  return NULL;
}

static int pipe_lambda(Java *j) {
  if (j->l.token.kind == TOK_NAME) {
    return after(j, "->");
  }
  if (!token_is(&j->l, "(")) {
    return 0;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (!token_is(&look, ")")) {
    do {
      if (look.token.kind != TOK_NAME) {
        return 0;
      }
      lex_next(&look);
      if (look.token.kind == TOK_NAME) {
        lex_next(&look);
      }
    } while (token_take(&look, ","));
  }
  return token_take(&look, ")") && token_is(&look, "->");
}

static int pipeline_args(Java *j, const char *kind, const char *prefix,
                         const char **result) {
  int count = 0;
  expect(j, "(");
  write_word(j, "(");
  if (prefix) {
    write_word(j, prefix);
  }
  int comma = prefix != NULL;
  if (!token_is(&j->l, ")")) {
    do {
      count++;
      if (comma) {
        write_word(j, ",");
      }
      comma = 1;
      if (!pipe_lambda(j)) {
        expression(j, NULL);
        continue;
      }
      Name *scope = j->locals;
      int parens = take(j, "(");
      write_word(j, "(");
      if (!parens || !token_is(&j->l, ")")) {
        int i = 0;
        do {
          const char *name = identifier(j);
          if (j->l.token.kind == TOK_NAME) {
            kind = !strcmp(name, "int")      ? "Int"
                   : !strcmp(name, "double") ? "Double"
                                             : "Long";
            name = identifier(j);
          }
          if (i++) {
            write_word(j, ",");
          }
          declare(j, &j->locals, name,
                  !strcmp(kind, "String") && count <= 2 ? "String"
                  : !strcmp(kind, "Double")             ? "double"
                  : !strcmp(kind, "Int")                ? "int"
                                                        : "",
                  0);
          write_word(j, name);
          write_word(j, ":any");
        } while (parens && take(j, ","));
      }
      if (parens) {
        expect(j, ")");
      }
      expect(j, "->");
      write_word(j, ")=>");
      if (token_is(&j->l, "{")) {
        block(j);
      } else {
        const char *value = operation(j, 2);
        if (result) {
          *result = value;
        }
      }
      j->locals = scope;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  return count;
}

static const char *pipeline_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer look;
  const char *op = sdk_call(j, "java.util.Arrays", &look);
  if (op && (!strcmp(op, "stream") || !strcmp(op, "spliterator"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    expect(j, "(");
    size_t start = j->length;
    const char *type = operation(j, 2);
    const char *k = !strcmp(type, "int[]")      ? "Int"
                    : !strcmp(type, "long[]")   ? "Long"
                    : !strcmp(type, "double[]") ? "Double"
                                                : "";
    wrap(j, start, format(j, "$arrayPipe('%s','%s',", k, op), "");
    while (take(j, ",")) {
      write_word(j, ",");
      expression(j, "int");
    }
    expect(j, ")");
    write_word(j, ")");
    return !strcmp(op, "stream") ? format(j, "java.util.stream.%sStream", k)
                                 : "$SplitCursor";
  }
  op = sdk_call(j, "java.util.Spliterators", &look);
  if (op &&
      (!strcmp(op, "iterator") || !strcmp(op, "spliterator") ||
       !strcmp(op, "spliteratorUnknownSize") || !strcmp(op, "emptySpliterator") ||
       !strcmp(op, "emptyIntSpliterator") || !strcmp(op, "emptyLongSpliterator") ||
       !strcmp(op, "emptyDoubleSpliterator"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    write_word(j, "$splitFactory");
    argument_list(j, format(j, "'%s'", op));
    return !strcmp(op, "iterator") ? "$PipeIterator" : "$SplitCursor";
  }
  op = sdk_call(j, "java.util.stream.StreamSupport", &look);
  if (op && (!strcmp(op, "stream") || !strcmp(op, "intStream") ||
             !strcmp(op, "longStream") || !strcmp(op, "doubleStream"))) {
    const char *k = *op == 'i'   ? "Int"
                    : *op == 'l' ? "Long"
                    : *op == 'd' ? "Double"
                                 : "";
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    write_word(j, "$fromSplit");
    pipeline_args(j, k, format(j, "'%s'", k), NULL);
    return format(j, "java.util.stream.%sStream", k);
  }
  for (int i = 0; i < 8; i++) {
    Lexer look;
    const char *method = sdk_call(j, pipe_owners[i], &look);
    if (!method) {
      continue;
    }
    int basic = !strcmp(method, "of") || !strcmp(method, "empty") ||
                !strcmp(method, "ofNullable");
    if (!basic &&
        (i >= 4 || (strcmp(method, "concat") && strcmp(method, "builder") &&
                    strcmp(method, "iterate") && strcmp(method, "generate") &&
                    strcmp(method, "range") && strcmp(method, "rangeClosed")))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    const char *k = pipeline_kind(pipe_owners[i]);
    write_word(j, i < 4 ? "$pipeFactory" : "$optionalFactory");
    pipeline_args(j, k, format(j, "'%s','%s'", k, method), NULL);
    return pipe_owners[i];
  }
  return NULL;
}

static const char *pipeline_method(Java *j, const char *owner, const char *name) {
  const char *k = pipeline_kind(owner);
  write_word(j, format(j, ".%s", name));
  const char *value = "";
  int count = pipeline_args(j, k, NULL, &value);
  if (!strcmp(owner, "$DoubleStatistics") &&
      (!strcmp(name, "getMax") || !strcmp(name, "getMin") || !strcmp(name, "getSum") ||
       !strcmp(name, "getAverage"))) {
    return "double";
  }
  if (!strcmp(owner, "$DoubleIterator") &&
      (!strcmp(name, "next") || !strcmp(name, "nextDouble"))) {
    return "double";
  }
  if (!strcmp(owner, "$BoxedDoubleOptional") && !strcmp(name, "get")) {
    return "double";
  }
  if (!strcmp(owner, "$BoxedDoubles") &&
      (!strcmp(name, "findAny") || !strcmp(name, "findFirst"))) {
    return "$BoxedDoubleOptional";
  }
  if (!strcmp(owner, "java.util.OptionalDouble") &&
      (!strcmp(name, "orElse") || !strcmp(name, "orElseGet") ||
       !strcmp(name, "orElseThrow"))) {
    return "double";
  }
  if (!strcmp(name, "mapToObj") && !strcmp(value, "double")) {
    return "$BoxedDoubles";
  }
  if (!strcmp(owner, "java.util.stream.DoubleStream")) {
    if (!strcmp(name, "toArray")) {
      return "double[]";
    }
    if (!strcmp(name, "boxed")) {
      return "$BoxedDoubles";
    }
    if (!strcmp(name, "iterator")) {
      return "$DoubleIterator";
    }
    if (!strcmp(name, "summaryStatistics")) {
      return "$DoubleStatistics";
    }
    if (!strcmp(name, "reduce")) {
      return count == 1 ? "java.util.OptionalDouble" : "double";
    }
  }

  if (!strcmp(name, "spliterator") || !strcmp(name, "trySplit")) {
    return "$SplitCursor";
  }
  if (!strcmp(name, "iterator")) {
    return "$PipeIterator";
  }
  if (!strcmp(name, "onClose")) {
    return owner;
  }
  if (!strcmp(name, "toArray") && (!strcmp(k, "Int") || !strcmp(k, "Long"))) {
    return !strcmp(k, "Int") ? "int[]" : "long[]";
  }
  if (!strcmp(name, "boxed") || !strcmp(name, "mapToObj")) {
    return "java.util.stream.Stream";
  }
  if (!strncmp(name, "mapTo", 5)) {
    return format(j, "java.util.stream.%sStream", name + 5);
  }
  if (!strncmp(name, "flatMapTo", 9)) {
    return format(j, "java.util.stream.%sStream", name + 9);
  }
  if (!strcmp(name, "asDoubleStream") || !strcmp(name, "asLongStream")) {
    return format(j, "java.util.stream.%s", name + 2);
  }
  if (!strcmp(name, "stream")) {
    return format(j, "java.util.stream.%sStream", k);
  }
  if (!strcmp(name, "average")) {
    return "java.util.OptionalDouble";
  }
  if (!strcmp(name, "findAny") || !strcmp(name, "findFirst") || !strcmp(name, "min") ||
      !strcmp(name, "max")) {
    return format(j, "java.util.Optional%s", k);
  }
  if (!strcmp(name, "toString")) {
    return "String";
  }
  if (!strcmp(name, "getAsDouble") || (!strcmp(name, "sum") && !strcmp(k, "Double"))) {
    return "double";
  }
  if (!strcmp(name, "getAsInt") || (!strcmp(name, "sum") && !strcmp(k, "Int"))) {
    return "int";
  }
  if (!strcmp(name, "peek") || !strcmp(name, "filter") || !strcmp(name, "map") ||
      !strcmp(name, "flatMap") || !strcmp(name, "or") || !strcmp(name, "sorted") ||
      !strcmp(name, "limit") || !strcmp(name, "skip") || !strcmp(name, "takeWhile") ||
      !strcmp(name, "dropWhile") || !strcmp(name, "distinct") ||
      !strcmp(name, "build") || !strcmp(name, "add")) {
    return owner;
  }
  return "";
}
