/* Android exposes the constructors and mutable components of these value
 * classes. The vector arithmetic in the platform sources is hidden from apps. */
static const char rs_package[] = "android.renderscript.";
static const char rs_components[] = "xyzw";

static Name *rs_vector(Java *j, const char *name) {
  if (!name || !*name) {
    return NULL;
  }
  size_t n = strlen(name);
  if (name[n - 1] < '2' || name[n - 1] > '4' || java_profile() == JAVA_JDK) {
    return NULL;
  }
  Name *import = lookup(j->declared_types, name);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    name = import->type;
  }
  if (!strncmp(name, rs_package, sizeof rs_package - 1)) {
    name += sizeof rs_package - 1;
  } else if (import || !lookup(j->imports, "android.renderscript")) {
    return NULL;
  }
  Name *known = lookup(j->rs_vectors, name);
  if (known) {
    return known;
  }

  static const struct {
    const char *prefix, *type;
  } types[] = {{"Byte", "byte"}, {"Short", "short"}, {"Int", "int"},
               {"Long", "long"}, {"Float", "float"}, {"Double", "double"}};

  n = strlen(name);
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (n == strlen(types[i].prefix) + 1 && !strncmp(name, types[i].prefix, n - 1)) {
      declare(j, &j->rs_vectors, name, types[i].type, 0);
      j->rs_vectors->arity = name[n - 1] - '0';
      j->rs_vectors->base = format(j, "$Rs%s", name);
      return j->rs_vectors;
    }
  }
  return NULL;
}

static const char *rs_component_type(Java *j, const char *owner, const char *name) {
  if (!name[0] || name[1]) {
    return NULL;
  }
  const char *component = strchr(rs_components, name[0]);
  Name *vector = component ? rs_vector(j, owner) : NULL;
  return vector && component - rs_components < vector->arity ? vector->type : NULL;
}

static void rs_constructor(Java *j, const Name *vector, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  write_word(j, format(j, "new %s(", vector->base));
  if (!token_is(&j->l, ")")) {
    for (int i = 0; i < vector->arity; i++) {
      if (i) {
        expect(j, ",");
        write_word(j, ",");
      }
      expression(j, vector->type);
    }
  }
  expect(j, ")");
  write_word(j, ")");
}

static void emit_rs_vectors(Java *j) {
  for (Name *v = j->rs_vectors; v; v = v->next) {
    const char *fields = "", *params = "", *stores = "";
    for (int i = 0; i < v->arity; i++) {
      char c = rs_components[i];
      fields = format(j, "%s%c:number;", fields, c);
      params = format(j, "%s%s%c:number=0", params, i ? "," : "", c);
      stores = format(j, "%sthis.%c=%c;", stores, c, c);
    }
    wrap(j, 0,
         format(j, "class %s{%sconstructor(%s){%s}}", v->base, fields, params, stores),
         "");
  }
}
