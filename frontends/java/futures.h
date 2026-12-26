/* Completion stages retain dependencies until they settle. Async continuations
 * are queued on Java's cooperative scheduler, including explicit executor use. */
static int future_type(const char *name) {
  if (!name || strncmp(name, "java.util.concurrent.", 21)) {
    return 0;
  }
  name += 21;
  size_t n = strcspn(name, "<");
  return (n == 17 && !strncmp(name, "CompletableFuture", n)) ||
         (n == 15 && !strncmp(name, "CompletionStage", n)) ||
         (n == 6 && !strncmp(name, "Future", n));
}

static const char *future_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer look;
  const char *cf = "java.util.concurrent.CompletableFuture";
  const char *name = sdk_call(j, cf, &look);
  if (!name) {
    return NULL;
  }
  static const char *ops[] = {"completedFuture", "failedFuture", "completedStage",
                              "failedStage",     "allOf",        "anyOf",
                              "runAsync",        "supplyAsync",  NULL};
  int i = 0;
  while (ops[i] && strcmp(name, ops[i])) {
    i++;
  }
  if (!ops[i]) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->threads = j->futures = 1;
  write_word(j, "$future");
  pipeline_args(j, "", format(j, "'%s'", name), NULL);
  return cf;
}

static const char *future_method(Java *j, const char *kind, const char *name) {
  if (!strcmp(name, "state")) {
    const char *owner = "java.util.concurrent.Future.State";
    expect(j, "(");
    expect(j, ")");
    write_word(j, format(j, ".state(%s)", sdk_enum_member(j, owner, "valueOf")));
    return owner;
  }
  static const char *ops[] = {"thenApply",     "thenAccept",     "thenRun",
                              "thenCombine",   "thenAcceptBoth", "runAfterBoth",
                              "applyToEither", "acceptEither",   "runAfterEither",
                              "thenCompose",   "exceptionally",  "exceptionallyCompose",
                              "whenComplete",  "handle",         NULL};
  for (int i = 0; ops[i]; i++) {
    size_t n = strlen(ops[i]);
    if (!strncmp(ops[i], name, n) && (!name[n] || !strcmp(name + n, "Async"))) {
      write_word(j, ".chain");
      pipeline_args(j, "", format(j, "'%s',%s", ops[i], name[n] ? "true" : "false"),
                    NULL);
      return kind;
    }
  }
  write_word(j, format(j, ".%s", name));
  pipeline_args(j, "", NULL, NULL);
  return !strcmp(name, "toCompletableFuture") || !strcmp(name, "copy") ||
                 !strcmp(name, "minimalCompletionStage") ||
                 !strcmp(name, "completeAsync") || !strcmp(name, "newIncompleteFuture")
             ? kind
             : "";
}

static const char future_support[] =
    "class $FuturePool{execute(work:any):void{const thread=new "
    "$JavaThread({next:()=>{work();return {done:true};}});thread.start();}} "
    "const $pool=new $FuturePool(); "
    "class $Future{ "
    "finished:boolean=false;cancelled:boolean=false;value:any=null;error:any=null;"
    "callbacks:any[]=[]; "
    "subscribe(callback:any):void{if(this.finished)callback();else "
    "this.callbacks.push(callback);} "
    "settle(v:any,e:any,c:boolean=false,force:boolean=false):boolean{if(this.finished&&"
    "!force)return "
    "false;this.finished=true;this.value=v;this.error=e;this.cancelled=c;const "
    "list=this.callbacks;this.callbacks=[];for(let "
    "i=list.length-1;i>=0;i--)list[i]();return true;} "
    "complete(v:any):boolean{return "
    "this.settle(v,null);}completeExceptionally(e:any):boolean{if(e===null)throw new "
    "Error('NullPointerException');return this.settle(null,e);} "
    "cancel(interrupt:boolean):boolean{return this.cancelled||this.settle(null,new "
    "Error('CancellationException'),true);} "
    "isDone():boolean{return this.finished;}isCancelled():boolean{return "
    "this.cancelled;}isCompletedExceptionally():boolean{return this.error!==null;} "
    "state(valueOf:any):any{const "
    "s=!this.finished?'RUNNING':this.cancelled?'CANCELLED':this.error!==null?'FAILED':'"
    "SUCCESS';return valueOf(s);} "
    "getNumberOfDependents():number{return this.callbacks.length;} "
    "resultNow():any{if(!this.finished||this.error!==null)throw new "
    "Error('IllegalStateException');return this.value;} "
    "exceptionNow():any{if(this.cancelled||this.error===null)throw new "
    "Error('IllegalStateException');return this.error;} "
    "getNow(other:any):any{return this.finished?this.join():other;} "
    "join():any{while(!this.finished)$schedule();if(this.cancelled)throw "
    "this.error;if(this.error!==null)throw new Error('CompletionException');return "
    "this.value;} "
    "get(...args:any[]):any{while(!this.finished){if($interrupted())throw new "
    "Error('InterruptedException');if(args.length&&args[0]<=0)throw new "
    "Error('TimeoutException');$schedule();}if(this.cancelled)throw "
    "this.error;if(this.error!==null)throw new Error('ExecutionException');return "
    "this.value;} "
    "obtrudeValue(v:any):void{this.settle(v,null,false,true);}obtrudeException(e:any):"
    "void{if(e===null)throw new "
    "Error('NullPointerException');this.settle(null,e,false,true);} "
    "defaultExecutor():any{return $pool;}newIncompleteFuture():any{return new "
    "$Future();}toCompletableFuture():any{return this;} "
    "relay(to:any):void{const "
    "source=this;this.subscribe(()=>{to.settle(source.value,source.error);});} "
    "copy():any{const result=new $Future();this.relay(result);return "
    "result;}minimalCompletionStage():any{return this.copy();} "
    "completeAsync(task:any,executor:any=$pool):any{if(task===null||executor===null)"
    "throw new Error('NullPointerException');const "
    "target=this;executor.execute(()=>{if(target.finished)return;try{target.complete("
    "task());}catch(e){target.completeExceptionally(e);}});return this;} "
    "chain(op:string,queued:boolean,...args:any[]):any{ "
    "const "
    "either=op==='applyToEither'||op==='acceptEither'||op==='runAfterEither';const "
    "pair=either||op==='thenCombine'||op==='thenAcceptBoth'||op==='runAfterBoth'; "
    "const other=pair?args[0]:null;const action=args[pair?1:0];const "
    "executor=args.length>(pair?2:1)?args[pair?2:1]:$pool; "
    "if((pair&&other===null)||action===null||executor===null)throw new "
    "Error('NullPointerException'); "
    "const source=this;const target=new $Future();let claimed=false; "
    "const "
    "ready=()=>{if(claimed||target.finished)return;if(pair&&!either&&(!source.finished|"
    "|!other.finished))return;claimed=true;const "
    "first=either&&!source.finished?other:source; "
    "const work=()=>{if(target.finished)return;const v=first.value;const "
    "err=first.error!==null?first.error:pair&&!either?other.error:null; "
    "try{if(op==='whenComplete'){action(v,err);target.settle(v,err);return;} "
    "if(op==='handle'){target.complete(action(v,err));return;} "
    "if(op==='exceptionally'||op==='exceptionallyCompose'){if(err===null)target."
    "complete(v);else if(op==='exceptionally')target.complete(action(err));else "
    "action(err).relay(target);return;} "
    "if(err!==null){target.completeExceptionally(err);return;} "
    "if(op==='thenCompose'){action(v).relay(target);return;} "
    "if(op==='thenApply'||op==='applyToEither'){target.complete(action(v));return;} "
    "if(op==='thenCombine'){target.complete(action(v,other.value));return;} "
    "if(op==='thenAcceptBoth')action(v,other.value);else "
    "if(op==='thenAccept'||op==='acceptEither')action(v);else "
    "action();target.complete(null); "
    "}catch(e){target.completeExceptionally(op==='whenComplete'&&err!==null?err:e);}}; "
    "if(queued)executor.execute(work);else work();}; "
    "source.subscribe(ready);if(pair&&!claimed)other.subscribe(ready);return target;}} "
    "function $future(op:string,...args:any[]):any{const result=new $Future();const "
    "a=args[0];if(op==='allOf'||op==='anyOf'){const "
    "values=args.length===1&&Array.isArray(a)?a:args;const all=op==='allOf';let "
    "remaining=values.length;if(all&&remaining===0)result.complete(null);for(let "
    "i=0;i<values.length;i++){const f=values[i];if(f===null)throw new "
    "Error('NullPointerException');if(!all){if(!result.finished)f.relay(result);}else "
    "f.subscribe(()=>{remaining--;if(remaining===0){for(let "
    "k=0;k<values.length;k++)if(values[k].error!==null){result.completeExceptionally("
    "values[k].error);return;}result.complete(null);}});}return result;} "
    "if(op==='runAsync'||op==='supplyAsync'){if(a===null)throw new "
    "Error('NullPointerException');return result.completeAsync(()=>{const x=a();return "
    "op==='runAsync'?null:x;},args.length>1?args[1]:$pool);} "
    "if(op==='failedStage'||op==='failedFuture')result.completeExceptionally(a);else "
    "result.complete(a);return result;} ";
