/* Turn Room's named SQL parameters into positional SQLite bindings. Keep
 * repeated references and never substitute text inside SQL strings. */
static Text room_query(Parser *p, Text token, Name *params, Text *args) {
  Text sql = "";
  size_t begin = 0;
  char quote = 0;
  for (size_t i = 0; token[i]; i++) {
    char c = token[i];
    if (quote) {
      if (c == quote) {
        if (token[i + 1] == quote) {
          i++;
        } else {
          quote = 0;
        }
      }
      continue;
    }
    if (c == '\'' || c == '`' || c == '[') {
      quote = c == '[' ? ']' : c;
      continue;
    }
    if (c == '$' || c == '?' || c == '@' || (c == '-' && token[i + 1] == '-') ||
        (c == '/' && token[i + 1] == '*')) {
      source_error(p->src, p->start, "unsupported Room SQL token");
    }
    if (c != ':' || !letter(token[i + 1])) {
      continue;
    }
    size_t end = i + 1;
    while (letter(token[end]) || isdigit((unsigned char)token[end])) {
      end++;
    }
    Text key = source_text(p->src->arena, token + i + 1, end - i - 1);
    Name *param = find_name(params, key);
    if (!param) {
      source_error(p->src, p->start, "unknown Room query parameter %s", key);
    }
    param->access = key;
    sql = fmt(p, "%s%.*s?", sql, (int)(i - begin), token + begin);
    *args = fmt(p, "%s%s%s", *args, **args ? "," : "", key);
    begin = end;
    i = end - 1;
  }
  if (quote) {
    source_error(p->src, p->start, "unterminated Room SQL string");
  }
  for (Name *param = params; param; param = param->next) {
    if (!param->access) {
      source_error(p->src, p->start, "unused Room query parameter %s", param->name);
    }
  }
  return literal(p, fmt(p, "%s%s", sql, token + begin));
}

static Text room_dao(Parser *p) {
  Text owner = name(p), methods = "";
  Name *outer = p->fields, *writers = NULL;
  p->fields = NULL;
  need(p, "{");
  while (!take(p, "}")) {
    need(p, "@");
    Text annotation = name(p), sql = NULL;
    int upsert = room_symbol(p, annotation, "Upsert"),
        remove = room_symbol(p, annotation, "Delete");
    if (room_symbol(p, annotation, "Query")) {
      need(p, "(");
      if (*p->token != '"') {
        source_error(p->src, p->start, "expected literal Room query");
      }
      sql = next(p);
      need(p, ")");
    } else if (room_symbol(p, annotation, "Transaction")) {
      need(p, "suspend");
      need(p, "fun");
      p->suspend_modifier = 1;
      Text method = function(p, METHOD);
      bind_name(p, &p->properties, fmt(p, "%s.%s", owner, p->fields->name));
      p->properties->suspends = 1;
      Text begin = strchr(method, '{');
      if (!begin) {
        source_error(p->src, p->start, "missing Room transaction body");
      }
      methods =
          fmt(p,
              "%s%.*s{this.$db.exec('BEGIN IMMEDIATE');let $ok=true;try%s "
              "catch($error:any){$ok=false;throw "
              "$error;}finally{try{if($ok)this.$db.exec('COMMIT');}finally{if(!this.$"
              "db.autocommit()){this.$dirty.clear();this.$db.exec('ROLLBACK');}else "
              "if(!$ok)this.$dirty.clear();}if($ok)this.$flush();}}",
              methods, (int)(begin - method), method, begin);
      continue;
    } else if (!upsert && !remove) {
      source_error(p->src, p->start, "unsupported Room operation %s", annotation);
    }
    int suspend = take(p, "suspend");
    need(p, "fun");
    Text method = name(p);
    Name *params = NULL;
    Text signature = "", actual = "";
    need(p, "(");
    while (!take(p, ")")) {
      Text key = name(p);
      need(p, ":");
      Text t = type(p);
      bind_name(p, &params, key);
      params->declared_type = t;
      signature = fmt(p, "%s%s%s:%s", signature, *signature ? "," : "", key, t);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
    Text ret = take(p, ":") ? type(p) : "void";
    bind_name(p, &p->fields, method);
    p->fields->suspends = suspend;
    if (suspend) {
      bind_name(p, &p->properties, fmt(p, "%s.%s", owner, method));
      p->properties->suspends = 1;
    }
    Text body = "";
    if (sql) {
      Text query = room_query(p, sql, params, &actual);
      Text raw = sql + (!strncmp(sql, "\"\"\"", 3) ? 3 : 1);
      if (!strncmp(raw, "SELECT ", 7)) {
        size_t flow = !strncmp(ret, "$KFlow<", 7) ? 7
                      : !strncmp(ret, "Flow<", 5) ? 5
                                                  : 0;
        if (flow) {
          ret = source_text(p->src->arena, ret + flow, strlen(ret) - flow - 1);
        }
        size_t len = strlen(ret);
        int list = len > 2 && !strcmp(ret + len - 2, "[]"),
            nullable = len > 5 && !strcmp(ret + len - 5, "|null");
        if (!list && !nullable) {
          source_error(p->src, p->start, "expected list or nullable Room query result");
        }
        Text entity = source_text(p->src->arena, ret, len - (list ? 2 : 5));
        Text read =
            fmt(p, "this.$db.query(%s,[%s]).map(($row:any)=>%s.$roomRead($row))", query,
                actual, entity);
        if (list) {
          p->equality_used = 1;
          read = fmt(p, "$kList(%s)", read);
        } else {
          read = fmt(p, "(%s[0]??null)", read);
        }
        body = flow ? fmt(p, "return this.$observe('%s',()=>%s);", entity, read)
                    : fmt(p, "return %s;", read);
      } else {
        Text table = !strncmp(raw, "UPDATE ", 7)         ? raw + 7
                     : !strncmp(raw, "DELETE FROM ", 12) ? raw + 12
                                                         : NULL;
        if (!table || !letter(*table)) {
          source_error(p->src, p->start, "unsupported Room write query");
        }
        size_t length = 0;
        while (letter(table[length]) || digit(table[length])) {
          length++;
        }
        body = fmt(
            p, "const $count=this.$db.run(%s,[%s]);if($count)this.$changed('%.*s');%s",
            query, actual, (int)length, table,
            !strcmp(ret, "void") ? "" : "return $count;");
      }
    } else {
      if (!suspend || !params || params->next) {
        source_error(p->src, p->start, "expected one entity in suspend Room write");
      }
      Name *writer = find_name(writers, method);
      if (!writer) {
        bind_name(p, &writers, method);
        writer = writers;
        writer->access = "";
      }
      writer->access = fmt(
          p,
          "%sif($row instanceof %s){%s.%s(this.$db,$row);this.$changed('%s');return;}",
          writer->access, params->declared_type, params->declared_type,
          upsert ? "$roomSave" : "$roomRemove", params->declared_type);
      continue;
    }
    if (has(writers, method)) {
      if (!params || params->next || strcmp(params->declared_type, "number")) {
        source_error(p->src, p->start, "unsupported Room query overload");
      }
      p->fields->access = fmt(p, "if(typeof $row==='number'){const %s=$row;%s return;}",
                              params->name, body);
      continue;
    }
    methods =
        fmt(p, "%s%s%s(%s){%s}", methods, suspend ? "*" : "", method, signature, body);
  }
  for (Name *writer = writers; writer; writer = writer->next) {
    Text overload = "";
    for (Name *f = p->fields; f; f = f->next) {
      if (!strcmp(f->name, writer->name) && f->access) {
        overload = f->access;
      }
    }
    methods = fmt(p, "%s*%s($row:any){%s%s throw new Error('unknown Room entity');}",
                  methods, writer->name, writer->access, overload);
  }
  p->fields = outer;
  return fmt(p,
             "class %s{$db:any;$watchers=new Set<any>();$dirty=new "
             "Set<string>();constructor(db:any){this.$db=db;}"
             "$changed(table:string){this.$dirty.add(table);if(this.$db.autocommit())"
             "this.$flush();}"
             "$flush(){const dirty=this.$dirty;this.$dirty=new Set<string>();for(const "
             "w of this.$watchers)if(dirty.has(w.table))w.emit();}"
             "$observe(table:string,read:any){return {collect:(emit:any)=>{const "
             "w={table:table,emit:()=>emit(read())};this.$watchers.add(w);try{w.emit();"
             "}catch(e){this.$watchers.delete(w);throw e;}return "
             "()=>this.$watchers.delete(w);}};}%s}",
             owner, methods);
}
