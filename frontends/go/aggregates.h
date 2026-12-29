typedef struct GoType GoType;

struct GoType {
  Text name, code;
  GoType *next;
  int record;
};

static GoType *lookup_type(Parser *p, Text name) {
  for (GoType *t = p->types; t; t = t->next) {
    if (same(name, t->name)) {
      return t;
    }
  }
  return NULL;
}

static Text type(Parser *p);
static Text expression(Parser *p, int min);

static Text nested_type(Parser *p) {
  enter(p);
  Text t = type(p);
  p->depth--;
  return t;
}

static Text type(Parser *p) {
  if (take(p, "int") || take(p, "float64")) {
    return "number";
  }
  if (take(p, "string")) {
    return "string";
  }
  if (take(p, "bool")) {
    return "boolean";
  }
  if (take(p, "[")) {
    if (!at(p, "]")) {
      expression(p, 1);
    }
    need(p, "]");
    return format(p, "%s[]", nested_type(p));
  }
  if (take(p, "map")) {
    need(p, "[");
    Text key = nested_type(p);
    need(p, "]");
    return format(p, "{[k:%s]:%s}", key, nested_type(p));
  }
  if (take(p, "struct")) {
    Text fields = "";
    need(p, "{");
    while (!take(p, "}")) {
      Text field = name(p);
      Text kind;
      if (at(p, ";") || at(p, "}") || *p->tok->text == '`' || *p->tok->text == '"') {
        GoType *embedded = lookup_type(p, field);
        if (!embedded) {
          fail(p, "unknown embedded type");
        }
        kind = embedded->code;
      } else {
        kind = nested_type(p);
      }
      if (*p->tok->text == '`' || *p->tok->text == '"') {
        pop(p);
      }
      fields = format(p, "%s$go_%s:%s;", fields, field, kind);
      if (!at(p, "}")) {
        need(p, ";");
      }
    }
    return format(p, "{%s}", fields);
  }
  GoType *t = lookup_type(p, p->tok->text);
  if (t) {
    pop(p);
    return t->code;
  }
  fail(p, "unsupported type");
}

static void define_type(Parser *p) {
  Text key = name(p);
  if (lookup_type(p, key)) {
    fail(p, "duplicate type");
  }
  take(p, "=");
  Text code = type(p);
  GoType *t = source_alloc(p->src->arena, sizeof *t);
  *t = (GoType){key, code, p->types, *code == '{' && code[1] != '['};
  p->types = t;
}

static Text composite(Parser *p) {
  int array = take(p, "[");
  Text length = NULL;
  if (array) {
    if (!at(p, "]")) {
      length = expression(p, 1);
    }
    need(p, "]");
    type(p);
  } else {
    type(p);
  }
  need(p, "{");
  Text items = "";
  int n = 0;
  while (!at(p, "}")) {
    Text key = "";
    if (!array) {
      if (*p->tok->text == '"' || *p->tok->text == '`') {
        key = expression(p, 1);
      } else {
        key = id(p);
      }
      need(p, ":");
    }
    Text value = expression(p, 1);
    items =
        format(p, "%s%s%s%s%s", items, n++ ? "," : "", key, array ? "" : ":", value);
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, "}");
  if (length && !same(length, format(p, "%d", n))) {
    fail(p, "array literal requires all elements");
  }
  return format(p, array ? "[%s]" : "({%s})", items);
}

static Text postfix(Parser *p, Text value) {
  while (1) {
    if (take(p, ".")) {
      value = format(p, "%s.%s", value, id(p));
    } else if (take(p, "[")) {
      Text low = at(p, ":") ? "0" : expression(p, 1);
      if (take(p, ":")) {
        Text high = at(p, "]") ? "" : format(p, ",%s", expression(p, 1));
        value = format(p, "%s.slice(%s%s)", value, low, high);
      } else {
        value = format(p, "%s[%s]", value, low);
      }
      need(p, "]");
    } else if (at(p, "(")) {
      value = format(p, "%s(%s)", value, arguments(p));
    } else {
      return value;
    }
  }
}
