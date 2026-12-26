/* Java threads switch at cooperative suspension points. The operations below
 * never yield between reading and updating storage, so every access is ordered
 * even when the Java API admits weaker ordering or spurious CAS failure. */
static const char *atomic_constructor(Java *j) {
  if (!token_is(&j->l, "new")) {
    return NULL;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *owner = look.token.text;
  Name *import = lookup(j->declared_types, owner);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    owner = import->type;
  } else if (strcmp(owner, "java")) {
    return NULL;
  }
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    owner = format(j, "%s.%s", owner, look.token.text);
    lex_next(&look);
  }
  const char *package = "java.util.concurrent.atomic.";
  if (strncmp(owner, package, strlen(package))) {
    return NULL;
  }
  const char *kind = owner + strlen(package);
  const char *types[] = {"AtomicInteger",
                         "AtomicIntegerArray",
                         "AtomicBoolean",
                         "AtomicLong",
                         "AtomicLongArray",
                         "AtomicReference",
                         "AtomicReferenceArray",
                         "AtomicMarkableReference",
                         "AtomicStampedReference",
                         "LongAdder",
                         "DoubleAdder",
                         NULL};
  for (int i = 0; types[i]; i++) {
    if (strcmp(kind, types[i])) {
      continue;
    }
    if (strstr(kind, "Reference") && token_take(&look, "<")) {
      if (look.token.kind == TOK_NAME) {
        lex_next(&look);
      }
      if (!token_take(&look, ">")) {
        return NULL;
      }
    }
    if (!token_is(&look, "(")) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->atomics = 1;
    j->numeric |= 3;
    write_word(j, "new $Atomic");
    argument_list(j, format(j, "'%s'", kind));
    return owner;
  }
  return NULL;
}

static const char atomic_support[] =
    "class $Atomic { "
    "k:string;data:any[];array:boolean;pair:boolean;flag:any; "
    "constructor(k:string,...a:any[]){this.k=k;this.data=[];this.array=k.endsWith('"
    "Array');this.pair=k==='AtomicMarkableReference'||k==='AtomicStampedReference';"
    "this.flag=this.pair?a[1]:null; "
    "const empty=k==='AtomicBoolean'?false:k.indexOf('Reference')>=0?null:0; "
    "if(this.array){const size=typeof a[0]==='number';const "
    "n=size?a[0]:a[0].length;if(n<0)throw new "
    "Error('NegativeArraySizeException');for(let "
    "i=0;i<n;i++)this.data.push(size?empty:a[0][i]);}else "
    "this.data.push(a.length?a[0]:empty);} "
    "index(a:any[]):number{const i=this.array?a[0]:0;if(i<0||i>=this.data.length)throw "
    "new Error('IndexOutOfBoundsException');return i;} "
    "length():number{return this.data.length;} "
    "get(...a:any[]):any{if(this.pair){if(a[0].length===0)throw new "
    "Error('ArrayIndexOutOfBoundsException');a[0][0]=this.flag;}return "
    "this.data[this.index(a)];} "
    "getReference():any{return this.data[0];}isMarked():boolean{return "
    "this.flag;}getStamp():number{return this.flag;} "
    "attemptStamp(expected:any,stamp:any):boolean{if(this.data[0]!==expected)return "
    "false;this.flag=stamp;return true;} "
    "attemptMark(expected:any,mark:any):boolean{return "
    "this.attemptStamp(expected,mark);} "
    "exchange(a:any[]):any{const i=this.index(a);const "
    "old=this.data[i];this.data[i]=a[this.array?1:0];if(this.pair)this.flag=a[1];"
    "return old;} "
    "getAndSet(...a:any[]):any{return this.exchange(a);} "
    "cas(a:any[],witness:boolean):any{const i=this.index(a);const "
    "p=this.array?1:0;const old=this.data[i];const "
    "hit=old===a[p]&&(!this.pair||a[2]===this.flag);if(hit){this.data[i]=a[p+1];if("
    "this.pair)this.flag=a[3];}return witness?old:hit;} "
    "update(a:any[],delta:number,prior:boolean):number{const i=this.index(a);const "
    "old=this.data[i];const sum=old+delta;const "
    "v=this.k==='AtomicInteger'||this.k==='AtomicIntegerArray'?sum|0:sum;this.data[i]="
    "v;return prior?old:v;} "
    "add(v:number):void{this.update([],v,false);}increment():void{this.add(1);}"
    "decrement():void{this.add(-1);} "
    "reset():void{this.data[0]=0;}sum():number{return "
    "this.data[0];}sumThenReset():number{const v=this.sum();this.reset();return v;} "
    "intValue():number{return "
    "this.k==='DoubleAdder'?$javaI32(this.sum()):this.sum()|0;}floatValue():number{"
    "return $javaF32(this.sum());}doubleValue():number{return "
    "this.sum();}longValue():number{const v=this.sum();return v-v%1;} "
    "toString():string{if(this.array)return "
    "'['+this.data.map((v:any)=>String(v)).join(', ')+']';const v=this.data[0];return "
    "this.k==='DoubleAdder'&&v%1===0?String(v)+'.0':String(v);} "
    "getPlain(...a:any[]):any{return this.data[this.index(a)];} "
    "getOpaque(...a:any[]):any{return this.data[this.index(a)];} "
    "getAcquire(...a:any[]):any{return this.data[this.index(a)];} "
    "set(...a:any[]):any{this.exchange(a);} "
    "setPlain(...a:any[]):any{this.exchange(a);} "
    "setOpaque(...a:any[]):any{this.exchange(a);} "
    "lazySet(...a:any[]):any{this.exchange(a);} "
    "setRelease(...a:any[]):any{this.exchange(a);} "
    "compareAndSet(...a:any[]):any{return this.cas(a,false);} "
    "weakCompareAndSet(...a:any[]):any{return this.cas(a,false);} "
    "weakCompareAndSetPlain(...a:any[]):any{return this.cas(a,false);} "
    "weakCompareAndSetAcquire(...a:any[]):any{return this.cas(a,false);} "
    "weakCompareAndSetRelease(...a:any[]):any{return this.cas(a,false);} "
    "weakCompareAndSetVolatile(...a:any[]):any{return this.cas(a,false);} "
    "compareAndExchange(...a:any[]):any{return this.cas(a,true);} "
    "compareAndExchangeAcquire(...a:any[]):any{return this.cas(a,true);} "
    "compareAndExchangeRelease(...a:any[]):any{return this.cas(a,true);} "
    "getAndAdd(...a:any[]):number{return this.update(a,a[this.array?1:0],true);} "
    "addAndGet(...a:any[]):number{return this.update(a,a[this.array?1:0],false);} "
    "getAndIncrement(...a:any[]):number{return this.update(a,1,true);} "
    "incrementAndGet(...a:any[]):number{return this.update(a,1,false);} "
    "getAndDecrement(...a:any[]):number{return this.update(a,-1,true);} "
    "decrementAndGet(...a:any[]):number{return this.update(a,-1,false);} "
    "} ";
