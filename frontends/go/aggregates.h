typedef struct Method Method;

struct Method {
  Text receiver, name, function;
  Method *next;
  int arity;
};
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
  if (at(p, "io") && same(p->tok->next->text, ".") &&
      word(p->tok->next->next->text,
           "PipeReader PipeWriter Reader Writer ReaderAt WriterAt")) {
    pop(p);
    pop(p);
    pop(p);
    return "any";
  }
  if (take(p, "any") || take(p, "error")) {
    return "any";
  }
  if (take(p, "chan")) {
    nested_type(p);
    return "any";
  }
  if (take(p, "*")) {
    Text base = nested_type(p);
    if (same(base, "any")) {
      return "any";
    }
    return format(p, "{get:()=>%s;set:(v:%s)=>void}", base, base);
  }
  if (take(p, "func")) {
    need(p, "(");
    Text params = "";
    int count = 0;
    while (!at(p, ")")) {
      Text arg = nested_type(p);
      params = format(p, "%s%sa%d:%s", params, *params ? "," : "", count++, arg);
      if (!take(p, ",")) {
        break;
      }
    }
    need(p, ")");
    return format(p, "(%s)=>%s", params, nested_type(p));
  }
  if (take(p, "interface")) {
    need(p, "{");
    if (take(p, "~")) {
      Text underlying = nested_type(p);
      take(p, ";");
      need(p, "}");
      return underlying;
    }
    Text fields = "";
    while (!take(p, "}")) {
      Text method = id(p);
      need(p, "(");
      need(p, ")");
      Text result = nested_type(p);
      fields = format(p, "%s%s:()=>%s;", fields, method, result);
      if (!at(p, "}")) {
        need(p, ";");
      }
    }
    return format(p, "{%s}", fields);
  }
  if (take(p, "uint64") || take(p, "int64") || take(p, "int") || take(p, "byte") ||
      take(p, "rune") || take(p, "float64")) {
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
    nested_type(p);
    return "any";
  }
  if (take(p, "map")) {
    need(p, "[");
    nested_type(p);
    need(p, "]");
    nested_type(p);
    return "any";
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

#include "collections.h"

static Text composite(Parser *p) {
  Text declared = p->tok->text;
  int array = take(p, "[");
  int dict = at(p, "map");
  Text z = NULL;
  Text length = NULL;
  if (array) {
    if (!take(p, "...") && !at(p, "]")) {
      length = expression(p, 1);
    }
    need(p, "]");
    z = zero_value(p, type(p));
  } else if (dict) {
    z = map_zero(p);
  } else {
    type(p);
  }
  need(p, "{");
  Text items = "";
  int n = 0;
  while (!at(p, "}")) {
    Text key = "";
    if (dict) {
      key = expression(p, 1);
      need(p, ":");
    } else if (!array) {
      if (*p->tok->text == '"' || *p->tok->text == '`') {
        key = expression(p, 1);
      } else {
        key = id(p);
      }
      need(p, ":");
    }
    Text value = expression(p, 1);
    items = format(p, "%s%s%s%s%s", items, n++ ? "," : "", key,
                   array  ? ""
                   : dict ? ","
                          : ":",
                   value);
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, "}");
  if (array || dict) {
    p->collections = 1;
    if (dict) {
      return format(p, "$dict([%s],%s,0)", items, z);
    }
    return format(p, "$array([%s],%s,null,%s)", items, length ? length : "null", z);
  }
  Text result = format(p, "({$kind:'%s',%s})", declared, items);
  Text methods = "";
  for (Method *m = p->methods; m; m = m->next) {
    if (same(m->receiver, declared)) {
      Text args = "", params = "";
      for (int i = 0; i < m->arity; i++) {
        params = format(p, "%s%s$p%d:any", params, i ? "," : "", i);
        args = format(p, "%s,$p%d", args, i);
      }
      methods = format(p, "%s,%s:(%s)=>%s($self%s)", methods, m->name, params,
                       m->function, args);
    }
  }
  if (*methods) {
    return format(p, "(($self:any)=>({...$self%s}))(%s)", methods, result);
  }
  return result;
}

static Text postfix(Parser *p, Text value) {
  while (1) {
    if (take(p, ".")) {
      if (take(p, "(")) {
        Text kind = type(p);
        need(p, ")");
        value = format(p, "$assert(%s,'%s')", value, kind);
      } else {
        value = format(p, "%s.%s", value, id(p));
      }
    } else if (take(p, "[")) {
      p->collections = 1;
      Text low = at(p, ":") ? "0" : expression(p, 1);
      if (take(p, ":")) {
        Text high = at(p, "]") ? "null" : expression(p, 1);
        Text cap = take(p, ":") ? expression(p, 1) : "null";
        value = format(p, "$part(%s,%s,%s,%s)", value, low, high, cap);
      } else {
        p->container = value;
        p->key = low;
        p->indexed = value = format(p, "$read(%s,%s)", value, low);
      }
      need(p, "]");
    } else if (at(p, "(")) {
      value = format(p, "%s(%s)", value, arguments(p));
    } else {
      return value;
    }
  }
}
