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
    if (take(p, "private") || take(p, "internal") || take(p, "public")) {
      continue;
    }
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
  if (annotated && !at(p, "=")) {
    bind_name(p, &p->fields, n);
    p->fields->numeric = declared;
    p->fields->pending_init = 1;
    return fmt(p, "%s:%s;", n, t);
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
    bind_name(p, &p->enum_entries, fmt(p, "%s.%s", owner, item));
    p->enum_entries->declared_type = owner;
    bind_name(p, &p->fields, item);
    p->fields->access = p->enum_entries->name;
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

static Text klass(Parser *p, int data, int is_enum, int singleton) {
  Text n = name(p), generic = parameters(p), fields = "", params = "", init = "",
       methods = "", base = "", super = "", interfaces = "";
  if (singleton) {
    if (*generic || at(p, "(")) {
      source_error(p->src, p->start,
                   "object cannot have type or constructor parameters");
    }
    bind_name(p, &p->getters, n);
  }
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
        if (!strcmp(parent, "Exception") && !lookup(p->source_types, parent)) {
          Text message = arguments(p);
          fields = fmt(p, "%s$exception:string;message:string|null;", fields);
          super = fmt(p, "this.$exception='%s';this.message=%s;", n,
                      *message ? message : "null");
        } else {
          base = fmt(p, " extends %s", parent);
          super = fmt(p, "super(%s);", arguments(p));
        }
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
    /* Initializers may call methods declared later in the class. */
    Parser members = *p;
    int level = 1, member_suspend = 0;
    while (level && *members.token) {
      if (take(&members, "{")) {
        level++;
        continue;
      }
      if (take(&members, "}")) {
        level--;
        continue;
      }
      if (level == 1 && take(&members, "suspend")) {
        member_suspend = at(&members, "fun");
        continue;
      }
      if (level == 1 && take(&members, "fun")) {
        if (letter(*members.token)) {
          bind_name(p, &p->fields, members.token);
          p->fields->suspends = member_suspend;
        }
        member_suspend = 0;
        continue;
      }
      next(&members);
    }
    if (is_enum) {
      p->enum_owner = n;
      methods = enum_entries(p, n);
    }
    while (!take(p, "}")) {
      annotations(p);
      if (take(p, "override") || take(p, "open") || take(p, "private") ||
          take(p, "public") || take(p, "internal") || take(p, ";")) {
        continue;
      }
      if (singleton && take(p, "const") && !at(p, "val")) {
        source_error(p->src, p->start, "const requires val");
      }
      if (take(p, "init")) {
        p->init_depth = p->depth + 1;
        init = fmt(p, "%s%s", init, block(p));
        p->init_depth = 0;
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
        p->suspend_modifier = take(p, "suspend");
        need(p, "fun");
        methods = fmt(p, "%s%s", methods, function(p, METHOD));
      }
    }
  }
  for (Name *field = p->fields; field; field = field->next) {
    if (field->pending_init) {
      source_error(p->src, p->start, "property must be initialized: %s", field->name);
    }
  }
  p->fields = NULL;
  p->enum_owner = NULL;
  if (singleton) {
    return fmt(p,
               "class $object_%s%s%s{%s constructor(){%s%s}%s}"
               "let $instance_%s:$object_%s;function %s():$object_%s{"
               "if(!$instance_%s)$instance_%s=new $object_%s();return $instance_%s;}",
               n, base, interfaces, fields, super, init, methods, n, n, n, n, n, n, n,
               n);
  }
  return fmt(p, "class %s%s%s%s{%s constructor(%s){%s%s}%s}", n, generic, base,
             interfaces, fields, params, super, init, methods);
}
