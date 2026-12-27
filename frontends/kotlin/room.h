/* Room's constructor-backed entities. Keep SQLite defaults distinct from
 * default arguments, which are evaluated when Kotlin constructs a row. */
static int room_symbol(Parser *p, Text n, Text want) {
  Text path = lookup(p->type_imports, n);
  if (path) {
    return !strncmp(path, "androidx.room.", 14) && !strcmp(path + 14, want);
  }
  return p->room_star && !strcmp(n, want) && !has(p->annotations, n) &&
         !lookup(p->source_types, n);
}

static void room_identifier(Parser *p, Text n) {
  for (; *n; n++) {
    if (!isalnum((unsigned char)*n) && *n != '_') {
      source_error(p->src, p->start, "unsupported Room identifier");
    }
  }
}

static Text room_default(Parser *p) {
  need(p, "(");
  need(p, "defaultValue");
  need(p, "=");
  Text token = p->token;
  size_t size = strlen(token);
  if (size < 3 || token[0] != '"' || token[size - 1] != '"') {
    source_error(p->src, p->start, "expected Room default literal");
  }
  Text value = fmt(p, "%.*s", (int)size - 2, token + 1);
  size_t count = size - 2;
  int quoted = value[0] == '\'' && count >= 2 && value[count - 1] == '\'';
  if (quoted) {
    for (size_t i = 1; i < count - 1; i++) {
      if (!isalnum((unsigned char)value[i]) && value[i] != ' ' && value[i] != '_') {
        source_error(p->src, p->start, "unsupported Room text default");
      }
    }
  } else {
    size_t i = value[0] == '-';
    if (i == count || strspn(value + i, "0123456789") != count - i) {
      source_error(p->src, p->start, "unsupported Room numeric default");
    }
  }
  next(p);
  need(p, ")");
  return fmt(p, " DEFAULT %s", value);
}

static Text room_affinity(Parser *p, Text name) {
  if (!strcmp(name, "String")) {
    return "TEXT";
  }
  if (!strcmp(name, "Boolean") || numeric_type(name) == INTEGER ||
      numeric_type(name) == WIDE_INTEGER) {
    return "INTEGER";
  }
  if (numeric_type(name) == SINGLE || numeric_type(name) == FLOATING) {
    return "REAL";
  }
  source_error(p->src, p->start, "unsupported Room column type %s", name);
}
