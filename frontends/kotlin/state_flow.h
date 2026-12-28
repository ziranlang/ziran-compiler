/* A ZX isolate runs one continuation at a time. A collector has no queue:
 * after its action returns it compares the last delivery with the current
 * value. A slow collector can therefore miss intermediate writes, including
 * a round trip back to the value it last saw. */
static const char state_flow_support[] =
    "type $KFlow<T>={collect:(emit:(value:T)=>void)=>()=>void};\n"
    "class $KStateFlow<T>{"
    "current:T;observers=new Set<any>();notifying=false;dirty=false;"
    "constructor(initial:T){this.current=initial;}"
    "get value():T{return this.current;}"
    "set value(next:T){"
    "if($kEquals(this.current,next))return;this.current=next;this.dirty=true;"
    "if(this.notifying)return;this.notifying=true;"
    "try{while(this.dirty){this.dirty=false;"
    "for(const notify of [...this.observers])if(this.observers.has(notify))notify();"
    "}}finally{this.notifying=false;}}"
    "compareAndSet(expect:T,update:T):boolean{"
    "if(!$kEquals(this.current,expect))return false;this.value=update;return true;}"
    "update(transform:any){while(true){const old=this.current;"
    "if(this.compareAndSet(old,transform(old)))return;}}"
    "tryEmit(next:T):boolean{this.value=next;return true;}"
    "asStateFlow(){return this;}"
    /* Synchronous observers use the same subscription contract as DataStore. */
    "collect(emit:any){let last:any=this.current;"
    "const "
    "notify=()=>{if(!$kEquals(last,this.current)){last=this.current;emit(last);}};"
    "this.observers.add(notify);try{emit(last);}catch(e){this.observers.delete(notify);"
    "throw e;}return ()=>this.observers.delete(notify);}"
    "*$collect(action:any):Generator<any,any,any>{"
    /* Keep each slot in subscription order even while its action suspends.
     * Clear the waiter before resuming because the callback can write again. */
    "let waiting:any=null;const wake=()=>{if(waiting===null)return;"
    "const continuation=waiting;waiting=null;continuation.resume(undefined);};"
    "this.observers.add(wake);try{while(true){"
    "const last=this.current;yield* action(last);"
    "while($kEquals(last,this.current)){"
    "yield (continuation:any)=>{waiting=continuation;};}"
    "}}finally{this.observers.delete(wake);}}"
    "}\n";

static int state_flow_symbol(Parser *p, Text n, Text owner, Text symbol) {
  const char prefix[] = "kotlinx.coroutines.flow.";
  Text path = owner ? owner : n;
  if (!strncmp(path, prefix, sizeof(prefix) - 1)) {
    return !strcmp(path + sizeof(prefix) - 1, symbol);
  }
  return !owner && !strcmp(n, symbol) && has(p->wildcards, prefix);
}

static Text state_flow_type(Parser *p, Text n, Text item) {
  Text owner = lookup(p->type_imports, n);
  if (lookup(p->source_types, n) ||
      (!state_flow_symbol(p, n, owner, "MutableStateFlow") &&
       !state_flow_symbol(p, n, owner, "StateFlow"))) {
    return NULL;
  }
  p->state_flow_used = 1;
  return fmt(p, "$KStateFlow<%s>", item);
}

static int map_flow_type(Text type) {
  const char prefix[] = "$KStateFlow<$KMap<";
  return !strncmp(*type == ':' ? type + 1 : type, prefix, sizeof(prefix) - 1);
}

static Text state_flow_primary(Parser *p, Text n, Text owner) {
  if (has(p->results, n) || (!at(p, "(") && !at(p, "<")) ||
      !state_flow_symbol(p, n, owner, "MutableStateFlow")) {
    return NULL;
  }
  p->state_flow_used = 1;
  Text generic = "";
  Numeric held = NON_NUMERIC;
  if (take(p, "<")) {
    held = numeric_type(p->token);
    generic = fmt(p, "<%s>", type(p));
    need(p, ">");
  }
  need(p, "(");
  Parser look = *p;
  if (take(&look, "value") && take(&look, "=")) {
    *p = look;
  }
  Numeric kind;
  Text initial = typed_expr(p, 0, &kind);
  take(p, ",");
  need(p, ")");
  Text result = fmt(p, "new $KStateFlow%s(%s)", generic, initial);
  hold_number(p, result, held ? held : kind);
  if (!strncmp(generic, "<$KMap<", 7) || (!*generic && map_receiver(p, initial))) {
    collection_result(p, &p->map_flows, result);
  }
  if (!strcmp(generic, "<string|null>") || !strcmp(generic, "<string>")) {
    collection_result(p, &p->text_flows, result);
  }
  return result;
}

static Text state_flow_member(Parser *p, Text x, Text dot, Text n) {
  if (strcmp(dot, ".") || has(p->extensions, n)) {
    return NULL;
  }
  Text imported = lookup(p->type_imports, n);
  if (at(p, "{") && state_flow_symbol(p, n, imported, "update")) {
    return fmt(p, "%s.update(%s)", x, named_lambda(p, 0, "update"));
  }
  if (strcmp(n, "collect") || !at(p, "{")) {
    return NULL;
  }
  Text t = receiver_type(p, x);
  Text owner = t ? lookup(p->type_imports, t) : NULL;
  if (!t || lookup(p->source_types, t) ||
      (strcmp(t, "$KStateFlow") && strcmp(t, "$KMapFlow") &&
       !state_flow_symbol(p, t, owner, "StateFlow") &&
       !state_flow_symbol(p, t, owner, "MutableStateFlow"))) {
    return NULL;
  }
  if (!p->in_suspend && !p->collecting) {
    source_error(p->src, p->start, "StateFlow.collect requires a suspend context");
  }
  return fmt(p, "(yield* %s.$collect(%s))", x, named_lambda(p, SUSPEND_LAMBDA, n));
}

/* The normalized update parameter is erased. Dispatch Map +/- on its runtime
 * class, evaluating both operands once and preserving the old map snapshot. */
static Text state_flow_binary(Parser *p, Text x, Text op, Text y) {
  if (!p->state_flow_used || !p->map_used || !p->lambda_label ||
      strcmp(p->lambda_label, "update") || (strcmp(op, "+") && strcmp(op, "-")) ||
      !has(p->locals, x)) {
    return NULL;
  }
  return fmt(p,
             "(($old:any,$arg:any)=>{if(!($old instanceof $KMap))return $old%s$arg;"
             "const $copy=$old.toMap();$copy.%s;return $copy;})(%s,%s)",
             op, !strcmp(op, "+") ? "put($arg.first,$arg.second)" : "remove($arg)", x,
             y);
}
