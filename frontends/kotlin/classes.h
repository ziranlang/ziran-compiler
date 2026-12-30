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

/* Companion declarations are visible from the entire enclosing class,
 * including methods that precede the companion object in source order. */
static void companion_names(Parser *p, Parser scan, Text owner) {
  if (!take(&scan, "object") || !take(&scan, "{")) {
    return;
  }
  int level = 1;
  while (level && *scan.token) {
    if (take(&scan, "{")) {
      level++;
    } else if (take(&scan, "}")) {
      level--;
    } else if (level == 1 &&
               (take(&scan, "fun") || take(&scan, "val") || take(&scan, "var"))) {
      if (letter(*scan.token) && !has(p->fields, scan.token)) {
        Text field = next(&scan);
        bind_name(p, &p->fields, field);
        p->fields->access = fmt(p, "%s.%s", owner, field);
        if ((take(&scan, "=") || take(&scan, ":")) && at(&scan, "Regex")) {
          p->fields->declared_type = "Regex";
        }
      }
    } else {
      next(&scan);
    }
  }
}

static Text companion(Parser *p, Text owner) {
  need(p, "object");
  need(p, "{");
  Text members = "";
  while (!take(p, "}")) {
    annotations(p);
    if (take(p, "private") || take(p, "internal") || take(p, "public")) {
      continue;
    }
    take(p, "const");
    if (take(p, "fun")) {
      Text method = function(p, METHOD);
      p->fields->access = fmt(p, "%s.%s", owner, p->fields->name);
      members = fmt(p, "%s static %s", members, method);
    } else {
      int mutable = take(p, "var");
      if (!mutable) {
        need(p, "val");
      }
      p->volatile_member = 0;
      Text n = name(p);
      Name *known = find_name(p->fields, n);
      int explicit_type = take(p, ":");
      Numeric declared = explicit_type ? numeric_type(p->token) : NON_NUMERIC, inferred;
      Text t = explicit_type ? fmt(p, ":%s", type(p)) : "";
      need(p, "=");
      Text value = typed_expr(p, 0, &inferred);
      bind_name(p, &p->fields, n);
      p->fields->numeric = explicit_type ? declared : inferred;
      p->fields->declared_type = known ? known->declared_type : NULL;
      int text_flow = collection_expression(p->text_flows, value);
      if (text_flow || held_number(p, value)) {
        bind_name(p, &p->properties, fmt(p, "%s.%s", owner, n));
        p->properties->element_type = text_flow ? "$text" : NULL;
        p->properties->callback_result = held_number(p, value);
      }
      Parser look = *p;
      if (mutable && take(&look, "private") && take(&look, "set") && !at(&look, "(")) {
        *p = look;
        p->fields->access = fmt(p, "%s.$field_%s", owner, n);
        members = fmt(
            p,
            "%s private static $field_%s%s=%s;static get %s()%s{return %s.$field_%s;}",
            members, n, t, value, n, t, owner, n);
      } else {
        p->fields->access = fmt(p, "%s.%s", owner, n);
        members = fmt(p, "%s static %s%s%s=%s;", members, mutable ? "" : "readonly ", n,
                      t, value);
      }
    }
    take(p, ";");
  }
  return members;
}

/* Retain the receiver type of constructed fields and lazy Room DAO accessors
 * so a subsequent suspend call is driven by the enclosing coroutine. */
static Text property_value_type(Parser *p, Text value) {
  if (!strncmp(value, "new ", 4)) {
    Text end = strchr(value + 4, '(');
    if (end) {
      Text owner = source_text(p->src->arena, value + 4, end - value - 4);
      if (lookup(p->source_types, owner)) {
        return owner;
      }
    }
  }
  Text open = strstr(value, ".$open("), getter = strrchr(value, '.');
  if (open && getter && getter > open && strlen(getter) > 3 &&
      !strcmp(getter + strlen(getter) - 2, "()")) {
    Name *accessor =
        find_name(p->properties, fmt(p, "%.*s%.*s", (int)(open - value), value,
                                     (int)strlen(getter) - 2, getter));
    if (accessor) {
      return accessor->declared_type;
    }
  }
  size_t length = strlen(value);
  if (open && value[length - 1] == ')' && value[length - 2] != '(') {
    return source_text(p->src->arena, value, open - value);
  }
  /* A DAO that a local database hands out. */
  Text dot = strchr(value, '.');
  Name *database =
      dot ? find_name(p->locals, source_text(p->src->arena, value, dot - value)) : NULL;
  if (database && database->declared_type && length > 2 &&
      !strcmp(value + length - 2, "()")) {
    Name *accessor =
        find_name(p->properties, fmt(p, "%s%.*s", database->declared_type,
                                     (int)(value + length - 2 - dot), dot));
    if (accessor && !accessor->suspends) {
      return accessor->declared_type;
    }
  }
  return NULL;
}

static Text property(Parser *p, Text *init) {
  /* A ZX isolate executes one callback at a time. Keep volatile state in
   * the owning object and reload it on each access, including callbacks. */
  int volatile_member = p->volatile_member;
  p->volatile_member = 0;
  int mutable = take(p, "var");
  if (!mutable) {
    need(p, "val");
  }
  Text n = name(p);
  int annotated = take(p, ":");
  Numeric declared = annotated ? numeric_type(p->token) : NON_NUMERIC;
  Text t = annotated ? type(p) : "any";
  if (take(p, "by")) {
    if (volatile_member) {
      source_error(p->src, p->start, "volatile delegated property");
    }
    if (at(p, "lazy") && !has(p->locals, "lazy") && !has(p->fields, "lazy")) {
      if (mutable) {
        source_error(p->src, p->start, "lazy requires val");
      }
      next(p);
      need(p, "{");
      Text value = expr(p, 0);
      need(p, "}");
      bind_name(p, &p->fields, n);
      p->fields->numeric = declared;
      p->fields->declared_type = annotated ? t : property_value_type(p, value);
      return fmt(p,
                 "$ready_%s=false;$value_%s:any;get "
                 "%s():%s{if(!this.$ready_%s){this.$value_%s=%s;this.$ready_%s=true;}"
                 "return this.$value_%s;}",
                 n, n, n, t, n, n, value, n, n);
    }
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
  p->fields->declared_type = annotated ? t : property_value_type(p, value);
  p->fields->callback_result = held_number(p, value);
  if (collection_expression(p->map_flows, value) || map_flow_type(t)) {
    p->fields->declared_type = "$KMapFlow";
  }
  if (collection_expression(p->text_flows, value)) {
    p->fields->element_type = "$text";
  }
  if (!strcmp(t, "$KDeferred") ||
      (!annotated &&
       !strncmp(value, "new $KDeferred(", sizeof("new $KDeferred(") - 1))) {
    p->fields->declared_type = "$KDeferred";
  }
  if (mutable && at(p, "private")) {
    Parser look = *p;
    next(&look);
    if (take(&look, "set") && !at(&look, "(")) {
      *p = look;
      p->fields->access = fmt(p, "this.$field_%s", n);
      *init = fmt(p, "%sthis.$field_%s=%s;", *init, n, value);
      return fmt(p, "private $field_%s:%s;get %s():%s{return this.$field_%s;}", n, t, n,
                 t, n);
    }
  }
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
  Binding *outer_names = p->private_names;
  Text nested = "";
  int entity = p->room_entity;
  p->room_entity = 0;
  int outer_activity = p->activity_receiver;
  p->activity_receiver = 0;
  Name *outer_locals = p->class_outer_locals;
  p->class_outer_locals = p->locals;
  Text outer_class_label = p->class_label;
  p->class_label = p->token;
  Text table = p->token, columns = "", primary = NULL, read_args = "",
       column_names = "", markers = "", assignments = "", write_args = "";
  if (entity) {
    room_identifier(p, table);
  }
  Text n = name(p), generic = parameters(p), fields = "", params = "", init = "",
       methods = "", base = "", super = "", interfaces = "";
  if (singleton) {
    if (*generic || at(p, "(")) {
      source_error(p->src, p->start,
                   "object cannot have type or constructor parameters");
    }
    bind_name(p, &p->getters, n);
  }
  Text named_values = "";
  Text constructor_names = "";
  Text copy_names = "", copy_params = "", copy_values = "", comparison = "";
  Text encode_fields = "", decode_fields = "", checks = "";
  int portable = data && !outer_class_label && !*generic;
  int component = 0;
  if (is_enum) {
    /* Keep the read-only fields on the constructor declaration when the
     * package binder merges separately parsed Kotlin source files. */
    params = "readonly name:string,readonly ordinal:number";
    bind_name(p, &p->fields, "name");
    bind_name(p, &p->fields, "ordinal");
    p->fields->numeric = INTEGER;
  }
  if (take(p, "(")) {
    while (!take(p, ")")) {
      int key = 0;
      Text sql_default = "";
      while (entity && take(p, "@")) {
        Text annotation = name(p);
        if (room_symbol(p, annotation, "PrimaryKey") && !key && !primary) {
          key = 1;
        } else if (room_symbol(p, annotation, "ColumnInfo") && !*sql_default) {
          sql_default = room_default(p);
        } else {
          source_error(p->src, p->start, "unsupported or duplicate Room annotation %s",
                       annotation);
        }
      }
      take(p, "private");
      int property = take(p, "val") || take(p, "var");
      Text field = name(p);
      constructor_names = fmt(p, "%s%s,", constructor_names, field);
      need(p, ":");
      Numeric kind = numeric_type(p->token);
      Text field_type = p->token;
      Text affinity = entity ? room_affinity(p, p->token) : NULL;
      Text t = type(p);
      if (entity) {
        room_identifier(p, field);
        if (!property || (key && strstr(t, "|null"))) {
          source_error(p->src, p->start, "invalid Room column %s", field);
        }
        if (key) {
          primary = field;
        }
        Text comma = *column_names ? "," : "";
        column_names = fmt(p, "%s%s`%s`", column_names, comma, field);
        markers = fmt(p, "%s%s?", markers, comma);
        if (!key) {
          assignments = fmt(p, "%s%s`%s`=excluded.`%s`", assignments,
                            *assignments ? "," : "", field, field);
        }
        read_args = fmt(p, "%s%s%s$row.%s", read_args, comma,
                        !strcmp(t, "boolean") ? "!!" : "", field);
        write_args = fmt(p, "%s%s$row.%s", write_args, comma, field);
        columns = fmt(p, "%s%s`%s` %s%s%s", columns, *columns ? ", " : "", field,
                      affinity, strstr(t, "|null") ? "" : " NOT NULL", sql_default);
      }
      Text def = take(p, "=") ? fmt(p, "=%s", expr(p, 0)) : "";
      params = fmt(p, "%s%s%s:%s%s", params, *params ? "," : "", field, t, def);
      if (property) {
        bind_name(p, &p->property_keys, fmt(p, "%s.%s", n, field));
        bind_name(p, &p->fields, field);
        p->fields->numeric = kind;
        bind_name(p, &p->properties, fmt(p, "%s.%s", n, field));
        p->properties->numeric = kind;
        p->properties->declared_type = field_type;
        p->fields->declared_type = field_type;
        fields = fmt(p, "%s%s:%s;", fields, field, t);
        init = fmt(p, "%sthis.%s=%s;", init, field, field);
        if (data) {
          Text comma = component ? "," : "";
          comparison =
              fmt(p, "%s&&$kEquals(this.%s,$other.%s)", comparison, field, field);
          if (portable) {
            Text item = fmt(p, "v[%d]", component);
            Text check = NULL;
            if (!strcmp(field_type, "Long") || !strcmp(field_type, "Int")) {
              check = fmt(p, "Number.isSafeInteger(%s)", item);
              if (!strcmp(field_type, "Int")) {
                check =
                    fmt(p, "%s&&%s>=-2147483648&&%s<=2147483647", check, item, item);
              }
            } else if (!strcmp(field_type, "String") ||
                       !strcmp(field_type, "Boolean")) {
              check = fmt(p, "typeof %s==='%s'", item,
                          !strcmp(field_type, "String") ? "string" : "boolean");
            }
            if (!check) {
              portable = 0;
            } else {
              if (strstr(t, "|null")) {
                check = fmt(p, "%s===null||(%s)", item, check);
              }
              checks = fmt(p, "%s&&(%s)", checks, check);
              encode_fields = fmt(p, "%s%sthis.%s", encode_fields, comma, field);
              decode_fields = fmt(p, "%s%s%s", decode_fields, comma, item);
            }
          }
          named_values = fmt(p, "%s%s$fields.%s", named_values, comma, field);
          copy_names = fmt(p, "%s%s,", copy_names, field);
          copy_params = fmt(p, "%s%s$%s?:%s", copy_params, comma, field, t);
          copy_values = fmt(p, "%s%s$%s===undefined?this.%s:$%s", copy_values, comma,
                            field, field, field);
          methods =
              fmt(p, "%scomponent%d(){return this.%s;}", methods, ++component, field);
          bind_name(p, &p->properties, fmt(p, "%s.component%d", n, component));
          p->properties->numeric = kind;
          p->properties->declared_type = field_type;
        }
      }
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (*constructor_names && !data) {
    associate(p, &p->method_params, n, constructor_names);
  }
  if (data && component) {
    p->equality_used = 1;
    methods =
        fmt(p, "%s$kotlinEquals($other:any):boolean{return $other instanceof %s%s;}",
            methods, n, comparison);
    associate(p, &p->data_fields, n, copy_names);
    bind_name(p, &p->fields, "copy");
    methods =
        fmt(p, "%scopy(%s){return new %s(%s);}", methods, copy_params, n, copy_values);
    methods = fmt(p, "%s$copyNamed($fields:any){return this.copy(%s);}", methods,
                  named_values);
  }
  if (entity) {
    if (!primary) {
      source_error(p->src, p->start, "Room entity %s requires a primary key", table);
    }
    methods = fmt(p,
                  "%s static readonly $roomCreate=\"CREATE TABLE IF NOT EXISTS `%s` "
                  "(%s, PRIMARY KEY(`%s`))\";",
                  methods, table, columns, primary);
  }
  if (entity) {
    methods = fmt(p,
                  "%s static $roomRead($row:any){return new %s(%s);}"
                  "static $roomSave($db:any,$row:%s){$db.run(\"INSERT INTO `%s` (%s) "
                  "VALUES (%s) ON CONFLICT(`%s`) DO %s\",[%s]);}"
                  "static $roomRemove($db:any,$row:%s){$db.run(\"DELETE FROM `%s` "
                  "WHERE `%s`=?\",[$row.%s]);}",
                  methods, n, read_args, n, table, column_names, markers, primary,
                  *assignments ? fmt(p, "UPDATE SET %s", assignments) : "NOTHING",
                  write_args, n, table, primary, primary);
  }
  if (take(p, ":")) {
    do {
      annotations(p);
      Text parent = type(p);
      while (take(p, ".")) {
        parent = fmt(p, "%s.%s", parent, name(p));
      }
      if (!strcmp(parent, "ActivityResultContracts.OpenDocument") &&
          drawing_symbol(p, "ActivityResultContracts",
                         "androidx.activity.result.contract.",
                         "ActivityResultContracts")) {
        p->activity_result_used = p->android_context = p->intent_used = p->map_used = 1;
        parent = "$KOpenDocument";
      }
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
          Text imported = lookup(p->type_imports, parent);
          if (!lookup(p->source_types, parent) &&
              ((imported && !strcmp(imported, "androidx.activity.ComponentActivity")) ||
               (!imported && !strcmp(parent, "ComponentActivity") &&
                has(p->wildcards, "androidx.activity.")) ||
               !strcmp(parent, "androidx.activity.ComponentActivity"))) {
            if (outer_class_label || singleton || *generic || *params) {
              source_error(p->src, p->start,
                           "expected a top-level no-argument Android activity");
            }
            Text full = *p->package_name
                            ? fmt(p, "%s.%s", p->package_name, p->class_label)
                            : p->class_label;
            associate(p, &p->android_activities, full, n);
            p->activity_receiver = p->android_context = p->intent_used = p->map_used =
                p->compose_used = 1;
            parent = "$KComponentActivity";
          }
          /* A superclass must be initialized before the derived class even
           * when its name appears only in the heritage clause. */
          if (p->file_id && !has(p->references, parent)) {
            bind_name(p, &p->references, parent);
          }
          base = fmt(p, " extends %s", parent);
          super = fmt(p, "super(%s);", arguments(p));
        }
      } else {
        if (!strcmp(parent, "$KSerializable")) {
          fields = fmt(p, "%sreadonly $serializable:boolean=true;", fields);
          if (portable && component) {
            Text full = *p->package_name
                            ? fmt(p, "%s.%s", p->package_name, p->class_label)
                            : p->class_label;
            methods = fmt(p, "%s$intentData(){return {className:'%s',values:[%s]};}",
                          methods, full, encode_fields);
            associate(
                p, &p->intent_data_classes, full,
                fmt(p, "if(name==='%s'&&v.length===%d%s)return decode?new %s(%s):null;",
                    full, component, checks, n, decode_fields));
          }
        }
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
      if (!strcmp(parent, "$KTextureView")) {
        bind_name(p, &p->fields, "surfaceTextureListener");
        bind_name(p, &p->fields, "post");
      }
      if (!strcmp(parent, "$KZLuminanceSource")) {
        bind_name(p, &p->fields, "width");
        p->fields->numeric = INTEGER;
        bind_name(p, &p->fields, "height");
        p->fields->numeric = INTEGER;
      }
      if (!strcmp(parent, "$KComponentActivity")) {
        bind_android_receiver(p, "$KContext", &p->fields, "this");
        static const char *const members[] = {"intent",    "application", "finish",
                                              "setIntent", "isFinishing", "window",
                                              NULL};
        for (int i = 0; members[i]; ++i) {
          bind_name(p, &p->fields, members[i]);
          p->fields->access = fmt(p, "this.%s", members[i]);
        }
      }
      if (!strcmp(parent, "$KService") || !strcmp(parent, "$KJobService")) {
        if (!strcmp(parent, "$KJobService")) {
          bind_name(p, &p->fields, "jobFinished");
        }
        if (outer_class_label || singleton || *generic || *params) {
          source_error(p->src, p->start,
                       "expected a top-level no-argument Android service");
        }
        Text full = *p->package_name ? fmt(p, "%s.%s", p->package_name, p->class_label)
                                     : p->class_label;
        associate(p, &p->android_services, full, n);
        super = fmt(p, "super('%s');", full);
        bind_android_receiver(p, "$KContext", &p->fields, "this");
        bind_name(p, &p->fields, "$androidService");
        p->fields->declared_type = "$KService";
        static Text const methods[] = {"stopSelf",        "stopSelfResult",
                                       "startForeground", "application",
                                       "javaClass",       NULL};
        for (int i = 0; methods[i]; i++) {
          bind_name(p, &p->fields, methods[i]);
        }
        static Text const flags[] = {"START_STICKY",
                                     "START_NOT_STICKY",
                                     "START_REDELIVER_INTENT",
                                     "START_STICKY_COMPATIBILITY",
                                     "START_FLAG_REDELIVERY",
                                     "START_FLAG_RETRY",
                                     NULL};
        for (int i = 0; flags[i]; i++) {
          bind_name(p, &p->fields, flags[i]);
          p->fields->access =
              java_sdk_constant(p->src->arena, p->compiler_root,
                                fmt(p, "android.app.Service#%s", flags[i]));
          p->fields->numeric = INTEGER;
        }
      }
      if (!strcmp(parent, "$KBroadcastReceiver") ||
          !strcmp(parent, "$KAppWidgetProvider")) {
        if (outer_class_label || singleton || *generic || *params) {
          source_error(p->src, p->start,
                       "expected a top-level no-argument Android receiver");
        }
        Text full = *p->package_name ? fmt(p, "%s.%s", p->package_name, p->class_label)
                                     : p->class_label;
        associate(p, &p->android_receivers, full, n);
        bind_name(p, &p->fields, "goAsync");
      }
      if (!strcmp(parent, "$KApplication")) {
        if (p->android_application && strcmp(p->android_application, n)) {
          p->android_application = "";
        } else {
          p->android_application = n;
          p->android_application_name =
              *p->package_name ? fmt(p, "%s.%s", p->package_name, p->class_label)
                               : p->class_label;
        }
        bind_android_receiver(p, parent, &p->fields, "this");
      }
    } while (take(p, ","));
  }
  if (take(p, "{")) {
    /* Initializers may call methods declared later in the class. */
    Parser members = *p;
    int level = 1, member_suspend = 0;
    Name *seen_methods = NULL, *overloads = NULL;
    while (level && *members.token) {
      if (take(&members, "{")) {
        level++;
        continue;
      }
      if (take(&members, "}")) {
        level--;
        continue;
      }
      if (level == 1 && take(&members, "companion")) {
        companion_names(p, members, n);
        continue;
      }
      if (level == 1 && take(&members, "class") && letter(*members.token)) {
        Text type_name = members.token;
        associate(p, &p->private_names, type_name, fmt(p, "%s$%s", n, type_name));
        continue;
      }
      if (level == 1 && take(&members, "suspend")) {
        member_suspend = at(&members, "fun");
        continue;
      }
      if (level == 1 && take(&members, "fun")) {
        if (letter(*members.token)) {
          /* A receiver type in fun Scope.method() is not a class method named Scope. */
          Parser receiver = members;
          Text owner = next(&receiver);
          if (take(&receiver, ".")) {
            if (coroutine_symbol(p, owner, lookup(p->type_imports, owner),
                                 "CoroutineScope")) {
              bind_name(p, &p->fields, receiver.token);
              p->fields->access = fmt(p, "this.$extension_%s", receiver.token);
              p->fields->suspends = member_suspend;
            }
            member_suspend = 0;
            continue;
          }
          if (has(seen_methods, members.token) && !has(overloads, members.token)) {
            bind_name(p, &overloads, members.token);
            overloads->slots = "";
          }
          bind_name(p, &seen_methods, members.token);
          bind_name(p, &p->fields, members.token);
          p->fields->suspends = member_suspend;
          Parser signature = members;
          next(&signature);
          Text names = "";
          p->fields->slots = signature_slots(signature, &names);
          associate(p, &p->method_params,
                    fmt(p, singleton ? "%s().%s" : "%s.%s", n, members.token),
                    has(overloads, members.token) ? "" : names);
          if (member_suspend || strpbrk(p->fields->slots, "fsFS")) {
            bind_name(p, &p->properties, fmt(p, "%s.%s", n, members.token));
            p->properties->suspends = member_suspend;
            p->properties->slots = p->fields->slots;
          }
        }
        member_suspend = 0;
        continue;
      }
      next(&members);
    }
    if (is_enum) {
      p->enum_owner = n;
      methods = enum_entries(p, n);
      associate(p, &p->enum_classes,
                *p->package_name ? fmt(p, "%s.%s", p->package_name, n) : n, n);
    }
    while (!take(p, "}")) {
      annotations(p);
      int private_member = 0;
      while (at(p, "override") || at(p, "open") || at(p, "private") ||
             at(p, "public") || at(p, "internal")) {
        private_member |= at(p, "private");
        next(p);
        annotations(p);
      }
      if (take(p, ";")) {
        continue;
      }
      if (singleton && take(p, "const") && !at(p, "val")) {
        source_error(p->src, p->start, "const requires val");
      }
      int nested_enum = take(p, "enum");
      int nested_data = !nested_enum && take(p, "data");
      if (nested_data || nested_enum || at(p, "class")) {
        need(p, "class");
        Text outer_enum = p->enum_owner;
        Name *owner_fields = p->fields;
        size_t position = p->private_position;
        p->private_position = p->start;
        p->fields = NULL;
        for (Name *f = singleton ? owner_fields : NULL; f; f = f->next) {
          if (has(p->fields, f->name)) {
            continue;
          }
          bind_name(p, &p->fields, f->name);
          p->fields->numeric = f->numeric;
          p->fields->access = fmt(p, "%s().%s", n, f->name);
        }
        enter(p);
        Text child = klass(p, nested_data, nested_enum, 0);
        p->enum_owner = outer_enum;
        p->depth--;
        nested = fmt(p, "%s%s\n", nested, child);
        p->private_position = position;
        p->fields = owner_fields;
      } else if (take(p, "init")) {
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
        methods = fmt(p, "%s%s", methods, companion(p, n));
      } else if (at(p, "val") || at(p, "var")) {
        fields = fmt(p, "%s%s", fields, property(p, &init));
        bind_name(p, &p->property_keys, fmt(p, "%s.%s", n, p->fields->name));
        if (!private_member) {
          /* Extension receivers see properties declared in the class body too. */
          bind_name(p, &p->properties, fmt(p, "%s.%s", n, p->fields->name));
          p->properties->numeric = p->fields->numeric;
          p->properties->declared_type = p->fields->declared_type;
          p->properties->element_type = p->fields->element_type;
          p->properties->callback_result = p->fields->callback_result;
          /* Singleton references call the generated getter before reading a field. */
          if (singleton && p->fields->declared_type &&
              !strcmp(p->fields->declared_type, "$KMapFlow")) {
            bind_name(p, &p->properties, fmt(p, "%s().%s", n, p->fields->name));
            p->properties->declared_type = "$KMapFlow";
          }
        }
      } else {
        if (take(p, "operator")) {
          Parser look = *p;
          need(&look, "fun");
          if (!at(&look, "getValue") && !at(&look, "setValue") && !at(&look, "get") &&
              !at(&look, "set")) {
            source_error(p->src, p->start, "unsupported Kotlin operator");
          }
        }
        p->suspend_modifier = take(p, "suspend");
        need(p, "fun");
        Name *overload = find_name(overloads, p->token);
        Text method = function(p, METHOD);
        if (overload) {
          /* Keep the public entry point for host callbacks. Dispatch by
           * parameter count only when the signatures are unambiguous. */
          Text name = overload->name;
          unsigned count = p->method_arity;
          Text guard = fmt(p, "if($args.length===%u)", count);
          if (strstr(overload->slots, guard) || strncmp(method, name, strlen(name))) {
            source_error(p->src, p->start, "unsupported method overload: %s", name);
          }
          Text target = fmt(p, "%s$arity%u", name, count);
          method = fmt(p, "%s%s", target, method + strlen(name));
          Text args = "";
          for (unsigned i = 0; i < count; i++) {
            args = fmt(p, "%s%s$args[%u]", args, i ? "," : "", i);
          }
          overload->slots =
              fmt(p, "%s%sreturn this.%s(%s);", overload->slots, guard, target, args);
        }
        methods = fmt(p, "%s%s", methods, method);
      }
    }
    for (Name *overload = overloads; overload; overload = overload->next) {
      methods = fmt(
          p,
          "%s%s(...$args:any[]):any{%sthrow new Error('No matching overload for %s');}",
          methods, overload->name, overload->slots, overload->name);
    }
  }
  for (Name *field = p->fields; field; field = field->next) {
    if (field->pending_init) {
      source_error(p->src, p->start, "property must be initialized: %s", field->name);
    }
  }
  p->fields = NULL;
  p->enum_owner = NULL;
  p->private_names = outer_names;
  p->class_outer_locals = outer_locals;
  p->class_label = outer_class_label;
  p->activity_receiver = outer_activity;
  if (singleton) {
    return fmt(p,
               "%sclass $object_%s%s%s{%s constructor(){%s%s}%s}"
               "let $instance_%s:$object_%s;function %s():$object_%s{"
               "if(!$instance_%s)$instance_%s=new $object_%s();return $instance_%s;}",
               nested, n, base, interfaces, fields, super, init, methods, n, n, n, n, n,
               n, n, n);
  }
  return fmt(p, "%sclass %s%s%s%s{%s constructor(%s){%s%s}%s}", nested, n, generic,
             base, interfaces, fields, params, super, init, methods);
}
