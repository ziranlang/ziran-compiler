/* Keep interface signatures alongside their forwarding methods. A delegated
 * receiver is evaluated at construction and retained for subsequent calls. */
static Text interface_decl(Parser *p) {
  Text n = name(p), members = "", forward = "";
  need(p, "{");
  while (!take(p, "}")) {
    need(p, "fun");
    Text method = name(p), params = "", args = "";
    need(p, "(");
    while (!take(p, ")")) {
      Text arg = name(p);
      need(p, ":");
      Text t = type(p);
      params = fmt(p, "%s%s%s:%s", params, *params ? "," : "", arg, t);
      args = fmt(p, "%s%s%s", args, *args ? "," : "", arg);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    Text ret = take(p, ":") ? type(p) : "void";
    Text signature = fmt(p, "%s(%s):%s", method, params, ret);
    members = fmt(p, "%s%s;", members, signature);
    forward = fmt(p, "%s%s{return this.$delegate_%s.%s(%s);}", forward, signature, n,
                  method, args);
    take(p, ";");
  }
  associate(p, &p->interfaces, n, forward);
  return fmt(p, "interface %s{%s}", n, members);
}

static Text companion(Parser *p) {
  need(p, "object");
  need(p, "{");
  Text members = "";
  while (!take(p, "}")) {
    take(p, "const");
    if (take(p, "fun")) {
      members = fmt(p, "%s static %s", members, function(p, METHOD));
    } else {
      need(p, "val");
      Text n = name(p);
      Text t = take(p, ":") ? fmt(p, ":%s", type(p)) : "";
      need(p, "=");
      members = fmt(p, "%s static readonly %s%s=%s;", members, n, t, expr(p, 0));
    }
    take(p, ";");
  }
  return members;
}

static Text property(Parser *p, Text *init) {
  int mutable = take(p, "var");
  if (!mutable) {
    need(p, "val");
  }
  Text n = name(p);
  int annotated = take(p, ":");
  Numeric declared = annotated ? numeric_type(p->token) : NON_NUMERIC;
  Text t = annotated ? type(p) : "any";
  if (take(p, "by")) {
    return delegated_member(p, init, n, t, declared, mutable);
  }
  if (!mutable && take(p, "get")) {
    need(p, "(");
    need(p, ")");
    bind_name(p, &p->fields, n);
    p->fields->numeric = declared;
    Text body;
    if (take(p, "=")) {
      Numeric result;
      body = fmt(p, "{return %s;}", typed_expr(p, 0, &result));
      if (!annotated) {
        p->fields->numeric = result;
      }
    } else {
      body = block(p);
    }
    return fmt(p, "get %s():%s%s", n, t, body);
  }
  need(p, "=");
  Numeric inferred;
  Text value = typed_expr(p, 0, &inferred);
  bind_name(p, &p->fields, n);
  p->fields->numeric = annotated ? declared : inferred;
  if (mutable && take(p, "set")) {
    need(p, "(");
    Text arg = name(p);
    need(p, ")");
    p->backing = fmt(p, "this.$field_%s", n);
    Text body = block(p);
    p->backing = NULL;
    *init = fmt(p, "%sthis.$field_%s=%s;", *init, n, value);
    return fmt(p, "$field_%s:%s;get %s():%s{return this.$field_%s;}set %s(%s:%s)%s", n,
               t, n, t, n, n, arg, t, body);
  }
  *init = fmt(p, "%sthis.%s=%s;", *init, n, value);
  return fmt(p, "%s:%s;", n, t);
}

static Text enum_entries(Parser *p, Text owner) {
  Text entries = "", values = "";
  int ordinal = 0;
  while (!at(p, "}") && !at(p, ";")) {
    Text item = name(p);
    values = fmt(p, "%s%s%s.%s", values, ordinal ? "," : "", owner, item);
    Text args = at(p, "(") ? arguments(p) : "";
    entries = fmt(p, "%s static readonly %s=new %s(\"%s\",%d%s%s);", entries, item,
                  owner, item, ordinal++, *args ? "," : "", args);
    if (!take(p, ",")) {
      break;
    }
  }
  if (!at(p, "}")) {
    need(p, ";");
  }
  return fmt(p, "%s static readonly entries:%s[]=[%s];", entries, owner, values);
}

static Text klass(Parser *p, int data, int is_enum) {
  Text n = name(p), generic = parameters(p), fields = "", params = "", init = "",
       methods = "", base = "", super = "", interfaces = "";
  int component = 0;
  if (is_enum) {
    fields = "readonly name:string;readonly ordinal:number;";
    params = "$name:string,$ordinal:number";
    init = "this.name=$name;this.ordinal=$ordinal;";
    bind_name(p, &p->fields, "name");
    bind_name(p, &p->fields, "ordinal");
    p->fields->numeric = INTEGER;
  }
  if (take(p, "(")) {
    while (!take(p, ")")) {
      take(p, "private");
      int property = take(p, "val") || take(p, "var");
      Text field = name(p);
      need(p, ":");
      Numeric kind = numeric_type(p->token);
      Text t = type(p);
      Text def = take(p, "=") ? fmt(p, "=%s", expr(p, 0)) : "";
      params = fmt(p, "%s%s%s:%s%s", params, *params ? "," : "", field, t, def);
      if (property) {
        bind_name(p, &p->fields, field);
        p->fields->numeric = kind;
        bind_name(p, &p->properties, fmt(p, "%s.%s", n, field));
        p->properties->numeric = kind;
        fields = fmt(p, "%s%s:%s;", fields, field, t);
        init = fmt(p, "%sthis.%s=%s;", init, field, field);
        if (data) {
          methods =
              fmt(p, "%scomponent%d(){return this.%s;}", methods, ++component, field);
        }
      }
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (take(p, ":")) {
    do {
      annotations(p);
      Text parent = type(p);
      Name *saved = p->fields;
      p->fields = NULL;
      if (at(p, "(")) {
        if (*base) {
          source_error(p->src, p->start, "multiple base classes");
        }
        base = fmt(p, " extends %s", parent);
        super = fmt(p, "super(%s);", arguments(p));
      } else {
        interfaces =
            fmt(p, "%s%s%s", interfaces, *interfaces ? "," : " implements ", parent);
        if (take(p, "by")) {
          Text receiver = expr(p, 0);
          Text forward = lookup(p->interfaces, parent);
          if (!forward) {
            source_error(p->src, p->start, "unknown delegated interface %s", parent);
          }
          fields = fmt(p, "%s$delegate_%s:%s;", fields, parent, parent);
          init = fmt(p, "%sthis.$delegate_%s=%s;", init, parent, receiver);
          methods = fmt(p, "%s%s", methods, forward);
        }
      }
      p->fields = saved;
    } while (take(p, ","));
  }
  if (take(p, "{")) {
    if (is_enum) {
      methods = enum_entries(p, n);
    }
    while (!take(p, "}")) {
      annotations(p);
      if (take(p, "override") || take(p, "open") || take(p, "private") ||
          take(p, "public") || take(p, ";")) {
        continue;
      }
      if (take(p, "init")) {
        init = fmt(p, "%s%s", init, block(p));
      } else if (take(p, "constructor")) {
        need(p, "(");
        need(p, ")");
        need(p, ":");
        need(p, "this");
        Text args = arguments(p);
        associate(p, &p->constructors, n, args);
        methods = fmt(p, "%s static $create(){return new %s(%s);}", methods, n, args);
      } else if (take(p, "companion")) {
        methods = fmt(p, "%s%s", methods, companion(p));
      } else if (at(p, "val") || at(p, "var")) {
        fields = fmt(p, "%s%s", fields, property(p, &init));
      } else {
        if (take(p, "operator")) {
          Parser look = *p;
          need(&look, "fun");
          if (!at(&look, "getValue") && !at(&look, "setValue")) {
            source_error(p->src, p->start, "unsupported Kotlin operator");
          }
        }
        need(p, "fun");
        methods = fmt(p, "%s%s", methods, function(p, METHOD));
      }
    }
  }
  p->fields = NULL;
  return fmt(p, "class %s%s%s%s{%s constructor(%s){%s%s}%s}", n, generic, base,
             interfaces, fields, params, super, init, methods);
}
