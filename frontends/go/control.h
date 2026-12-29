/* Capture arguments at the call site. Both defer and go must observe
 * the values before later assignments, even when the call runs later. */
static void schedule(Parser *p, int deferred) {
  Text callee;
  int arity = -1;
  GoImport *pkg = imported(p, p->tok->text);
  if (p->printer && take(p, p->printer)) {
    need(p, ".");
    need(p, "Println");
    p->printed = 1;
    callee = "$print";
  } else if (pkg) {
    pkg->used = 1;
    pop(p);
    need(p, ".");
    Text member = name(p);
    size_t index = bind_adapter(p, pkg->path, member);
    if (index == LIB_COUNT) {
      fail(p, "unsupported scheduled package function");
    }
    arity = library[index].arity;
    callee = format(p, "$lib%zu", index);
  } else {
    callee = id(p);
  }
  need(p, "(");
  Text args = "";
  emit(p, "{");
  unsigned i = 0;
  while (!at(p, ")")) {
    Text arg = expression(p, 1);
    emit(p, format(p, "const $arg%u=%s;", i, arg));
    args = format(p, "%s%s$arg%u", args, i ? "," : "", i);
    i++;
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, ")");
  if (arity >= 0 && (unsigned)arity != i) {
    fail(p, "invalid scheduled argument count");
  }
  if (pkg && arity < 0 && !same(callee, "$print")) {
    args = format(p, "[%s]", args);
  }
  emit(p, format(p, "%s.push(()=>{%s(%s);});}", deferred ? "$deferred" : "$ready",
                 callee, args));
  if (!deferred) {
    p->channels = 1;
  }
}

static void clause_body(Parser *p) {
  while (!at(p, "case") && !at(p, "default") && !at(p, "}")) {
    if (take(p, ";")) {
      continue;
    }
    statement(p);
    if (!at(p, "}")) {
      need(p, ";");
    }
  }
}

static void type_switch(Parser *p) {
  Text binding = id(p);
  need(p, ":=");
  Text value = id(p);
  need(p, ".");
  need(p, "(");
  need(p, "type");
  need(p, ")");
  need(p, "{");
  emit(p, format(p, "{const $value:any=%s;switch(typeof $value){", value));
  p->switches++;
  while (!take(p, "}")) {
    if (take(p, "default")) {
      emit(p, "default:{");
    } else {
      need(p, "case");
      Text kind = type(p);
      emit(p, format(p, "case '%s':{", kind));
    }
    need(p, ":");
    emit(p, format(p, "const %s:any=$value;", binding));
    clause_body(p);
    emit(p, "break;}");
  }
  p->switches--;
  emit(p, "}}");
}

static int type_guard(GoToken *t) {
  return t->next && same(t->next->text, ":=") && (t = t->next->next)->next &&
         same(t->next->text, ".") && (t = t->next->next)->next && same(t->text, "(") &&
         same(t->next->text, "type");
}

/* Buffered channel operations yield to queued goroutines when blocked. */
static void select_receive(Parser *p) {
  need(p, "{");
  need(p, "case");
  Text target = id(p);
  need(p, ":=");
  need(p, "<-");
  Text channel = expression(p, 1);
  need(p, ":");
  emit(p, format(p,
                 "{const $channel=%s;if($channel.closed||$channel.values.length){const "
                 "%s=$recv($channel);",
                 channel, target));
  clause_body(p);
  need(p, "default");
  need(p, ":");
  emit(p, "}else{");
  clause_body(p);
  need(p, "}");
  emit(p, "}}");
  p->channels = 1;
}

static void channel_helpers(Parser *p) {
  if (p->frames) {
    if ((p->libraries & PROFILING) == PROFILING) {
      emit(p, "function $yield(mutex:boolean=false):void{const "
              "start=$mono();if($ready.length)$dispatch();else "
              "$advance();$blocked(start,false);if(mutex)$blocked(start,true);}");
    } else {
      emit(p,
           "function "
           "$yield(mutex:boolean=false):void{if($ready.length){$dispatch();return;}");
      emit(p, (p->libraries & CLOCK) == CLOCK ? "$advance();}"
                                              : "throw 'all goroutines are asleep';}");
    }
  } else if ((p->libraries & CLOCK) == CLOCK) {
    emit(p,
         "function "
         "$yield(mutex:boolean=false):void{if(!$ready.length){$advance();return;}const "
         "f=$ready[0];$ready.shift();f();}");
  } else {
    emit(p, "function $yield(mutex:boolean=false):void{if(!$ready.length)throw 'all "
            "goroutines are "
            "asleep';const f=$ready[0];$ready.shift();f();}");
  }
  emit(
      p,
      "const $ready:(()=>void)[]=[];"
      "function $make(cap:number):any{if(cap<1)throw 'expected buffered "
      "channel';return {cap:cap,values:[]};}"
      "function "
      "$send(c:any,v:any):void{while(c.values.length>=c.cap)$yield();c.values.push(v);}"
      "function $recv(c:any):any{while(!c.values.length){if(c.closed)return "
      "c.zero;$yield();}return "
      "c.values.shift();}");
}
