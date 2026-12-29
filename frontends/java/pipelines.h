/* Each stream stage pulls only as much as the downstream terminal requests.
 * Keep primitive stream element kinds when lowering implicit lambda parameters. */
static const char *pipe_owners[] = {
    "java.util.stream.IntStream",    "java.util.stream.LongStream",
    "java.util.stream.DoubleStream", "java.util.stream.Stream",
    "java.util.OptionalInt",         "java.util.OptionalLong",
    "java.util.OptionalDouble",      "java.util.Optional"};

static const char *pipeline_kind(const char *owner) {
  static const char *kinds[] = {"Int", "Long", "Double", ""};
  if (!strcmp(owner, "$SplitCursor") || !strcmp(owner, "$PipeIterator")) {
    return "";
  }
  if (!strcmp(owner, "$BoxedDoubles") || !strcmp(owner, "$BoxedDoubleOptional") ||
      !strcmp(owner, "$DoubleIterator") || !strcmp(owner, "$DoubleStatistics")) {
    return "Double";
  }
  for (int i = 0; i < 8; i++) {
    if (!strcmp(owner, pipe_owners[i])) {
      return kinds[i % 4];
    }
  }
  return NULL;
}

static int pipe_lambda(Java *j) {
  if (j->l.token.kind == TOK_NAME) {
    return after(j, "->");
  }
  if (!token_is(&j->l, "(")) {
    return 0;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (!token_is(&look, ")")) {
    do {
      if (look.token.kind != TOK_NAME) {
        return 0;
      }
      lex_next(&look);
      if (look.token.kind == TOK_NAME) {
        lex_next(&look);
      }
    } while (token_take(&look, ","));
  }
  return token_take(&look, ")") && token_is(&look, "->");
}

static int pipeline_args(Java *j, const char *kind, const char *prefix,
                         const char **result) {
  int count = 0;
  expect(j, "(");
  write_word(j, "(");
  if (prefix) {
    write_word(j, prefix);
  }
  int comma = prefix != NULL;
  if (!token_is(&j->l, ")")) {
    do {
      count++;
      if (comma) {
        write_word(j, ",");
      }
      comma = 1;
      if (!pipe_lambda(j)) {
        expression(j, NULL);
        continue;
      }
      Name *scope = j->locals;
      int parens = take(j, "(");
      write_word(j, "(");
      if (!parens || !token_is(&j->l, ")")) {
        int i = 0;
        do {
          const char *name = identifier(j);
          if (j->l.token.kind == TOK_NAME) {
            kind = !strcmp(name, "int")      ? "Int"
                   : !strcmp(name, "double") ? "Double"
                                             : "Long";
            name = identifier(j);
          }
          if (i++) {
            write_word(j, ",");
          }
          declare(j, &j->locals, name,
                  !strcmp(kind, "String") && count <= 2 ? "String"
                  : !strcmp(kind, "Double")             ? "double"
                  : !strcmp(kind, "Int")                ? "int"
                                                        : "",
                  0);
          write_word(j, name);
          write_word(j, ":any");
        } while (parens && take(j, ","));
      }
      if (parens) {
        expect(j, ")");
      }
      expect(j, "->");
      write_word(j, ")=>");
      if (token_is(&j->l, "{")) {
        block(j);
      } else {
        const char *value = operation(j, 2);
        if (result) {
          *result = value;
        }
      }
      j->locals = scope;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  return count;
}

static const char *pipeline_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer look;
  const char *op = sdk_call(j, "java.util.Arrays", &look);
  if (op && (!strcmp(op, "stream") || !strcmp(op, "spliterator"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    expect(j, "(");
    size_t start = j->length;
    const char *type = operation(j, 2);
    const char *k = !strcmp(type, "int[]")      ? "Int"
                    : !strcmp(type, "long[]")   ? "Long"
                    : !strcmp(type, "double[]") ? "Double"
                                                : "";
    wrap(j, start, format(j, "$arrayPipe('%s','%s',", k, op), "");
    while (take(j, ",")) {
      write_word(j, ",");
      expression(j, "int");
    }
    expect(j, ")");
    write_word(j, ")");
    return !strcmp(op, "stream") ? format(j, "java.util.stream.%sStream", k)
                                 : "$SplitCursor";
  }
  op = sdk_call(j, "java.util.Spliterators", &look);
  if (op &&
      (!strcmp(op, "iterator") || !strcmp(op, "spliterator") ||
       !strcmp(op, "spliteratorUnknownSize") || !strcmp(op, "emptySpliterator") ||
       !strcmp(op, "emptyIntSpliterator") || !strcmp(op, "emptyLongSpliterator") ||
       !strcmp(op, "emptyDoubleSpliterator"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    write_word(j, "$splitFactory");
    argument_list(j, format(j, "'%s'", op));
    return !strcmp(op, "iterator") ? "$PipeIterator" : "$SplitCursor";
  }
  op = sdk_call(j, "java.util.stream.StreamSupport", &look);
  if (op && (!strcmp(op, "stream") || !strcmp(op, "intStream") ||
             !strcmp(op, "longStream") || !strcmp(op, "doubleStream"))) {
    const char *k = *op == 'i'   ? "Int"
                    : *op == 'l' ? "Long"
                    : *op == 'd' ? "Double"
                                 : "";
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    write_word(j, "$fromSplit");
    pipeline_args(j, k, format(j, "'%s'", k), NULL);
    return format(j, "java.util.stream.%sStream", k);
  }
  for (int i = 0; i < 8; i++) {
    Lexer look;
    const char *method = sdk_call(j, pipe_owners[i], &look);
    if (!method) {
      continue;
    }
    int basic = !strcmp(method, "of") || !strcmp(method, "empty") ||
                !strcmp(method, "ofNullable");
    if (!basic &&
        (i >= 4 || (strcmp(method, "concat") && strcmp(method, "builder") &&
                    strcmp(method, "iterate") && strcmp(method, "generate") &&
                    strcmp(method, "range") && strcmp(method, "rangeClosed")))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->pipelines = 1;
    const char *k = pipeline_kind(pipe_owners[i]);
    write_word(j, i < 4 ? "$pipeFactory" : "$optionalFactory");
    pipeline_args(j, k, format(j, "'%s','%s'", k, method), NULL);
    return pipe_owners[i];
  }
  return NULL;
}

static const char *pipeline_method(Java *j, const char *owner, const char *name) {
  const char *k = pipeline_kind(owner);
  write_word(j, format(j, ".%s", name));
  const char *value = "";
  int count = pipeline_args(j, k, NULL, &value);
  if (!strcmp(owner, "$DoubleStatistics") &&
      (!strcmp(name, "getMax") || !strcmp(name, "getMin") || !strcmp(name, "getSum") ||
       !strcmp(name, "getAverage"))) {
    return "double";
  }
  if (!strcmp(owner, "$DoubleIterator") &&
      (!strcmp(name, "next") || !strcmp(name, "nextDouble"))) {
    return "double";
  }
  if (!strcmp(owner, "$BoxedDoubleOptional") && !strcmp(name, "get")) {
    return "double";
  }
  if (!strcmp(owner, "$BoxedDoubles") &&
      (!strcmp(name, "findAny") || !strcmp(name, "findFirst"))) {
    return "$BoxedDoubleOptional";
  }
  if (!strcmp(owner, "java.util.OptionalDouble") &&
      (!strcmp(name, "orElse") || !strcmp(name, "orElseGet") ||
       !strcmp(name, "orElseThrow"))) {
    return "double";
  }
  if (!strcmp(name, "mapToObj") && !strcmp(value, "double")) {
    return "$BoxedDoubles";
  }
  if (!strcmp(owner, "java.util.stream.DoubleStream")) {
    if (!strcmp(name, "toArray")) {
      return "double[]";
    }
    if (!strcmp(name, "boxed")) {
      return "$BoxedDoubles";
    }
    if (!strcmp(name, "iterator")) {
      return "$DoubleIterator";
    }
    if (!strcmp(name, "summaryStatistics")) {
      return "$DoubleStatistics";
    }
    if (!strcmp(name, "reduce")) {
      return count == 1 ? "java.util.OptionalDouble" : "double";
    }
  }

  if (!strcmp(name, "spliterator") || !strcmp(name, "trySplit")) {
    return "$SplitCursor";
  }
  if (!strcmp(name, "iterator")) {
    return "$PipeIterator";
  }
  if (!strcmp(name, "onClose")) {
    return owner;
  }
  if (!strcmp(name, "toArray") && (!strcmp(k, "Int") || !strcmp(k, "Long"))) {
    return !strcmp(k, "Int") ? "int[]" : "long[]";
  }
  if (!strcmp(name, "boxed") || !strcmp(name, "mapToObj")) {
    return "java.util.stream.Stream";
  }
  if (!strncmp(name, "mapTo", 5)) {
    return format(j, "java.util.stream.%sStream", name + 5);
  }
  if (!strncmp(name, "flatMapTo", 9)) {
    return format(j, "java.util.stream.%sStream", name + 9);
  }
  if (!strcmp(name, "asDoubleStream") || !strcmp(name, "asLongStream")) {
    return format(j, "java.util.stream.%s", name + 2);
  }
  if (!strcmp(name, "stream")) {
    return format(j, "java.util.stream.%sStream", k);
  }
  if (!strcmp(name, "average")) {
    return "java.util.OptionalDouble";
  }
  if (!strcmp(name, "findAny") || !strcmp(name, "findFirst") || !strcmp(name, "min") ||
      !strcmp(name, "max")) {
    return format(j, "java.util.Optional%s", k);
  }
  if (!strcmp(name, "toString")) {
    return "String";
  }
  if (!strcmp(name, "getAsDouble") || (!strcmp(name, "sum") && !strcmp(k, "Double"))) {
    return "double";
  }
  if (!strcmp(name, "getAsInt") || (!strcmp(name, "sum") && !strcmp(k, "Int"))) {
    return "int";
  }
  if (!strcmp(name, "peek") || !strcmp(name, "filter") || !strcmp(name, "map") ||
      !strcmp(name, "flatMap") || !strcmp(name, "or") || !strcmp(name, "sorted") ||
      !strcmp(name, "limit") || !strcmp(name, "skip") || !strcmp(name, "takeWhile") ||
      !strcmp(name, "dropWhile") || !strcmp(name, "distinct") ||
      !strcmp(name, "build") || !strcmp(name, "add")) {
    return owner;
  }
  return "";
}

static const char pipeline_support[] =
    "class $Statistics{ "
    "kind:string;n:number;lo:number;hi:number;total:number;comp:number=0;simple:number;"
    " "
    "constructor(kind:string,n:number=0,lo:number=0,hi:number=0,total:number=0){if(n<0|"
    "|n>0&&lo>hi)throw new "
    "Error('IllegalArgumentException');this.kind=kind;this.n=n;this.total=n===0?0:"
    "total;this.simple=this.total;this.lo=n>0?lo:kind==='Int'?2147483647:kind==='"
    "Double'?Infinity:9223372036854775807;this.hi=n>0?hi:kind==='Int'?-2147483648:kind="
    "=='Double'?-Infinity:-9223372036854775808;} "
    "add(v:number){if(this.kind==='Double'){const a=v-this.comp;const "
    "t=this.total+a;this.comp=(t-this.total)-a;this.total=t;}else this.total+=v;} "
    "accept(v:number){this.n++;if(v<this.lo||v!==v)this.lo=v;if(v>this.hi||v!==v)this."
    "hi=v;this.simple+=v;this.add(v);} "
    "combine(b:$Statistics){this.n+=b.n;if(b.lo<this.lo||b.lo!==b.lo)this.lo=b.lo;if(b."
    "hi>this.hi||b.hi!==b.hi)this.hi=b.hi;this.simple+=b.simple;this.add(b.total);this."
    "add(-b.comp);} "
    "getCount():number{return this.n;}getSum():number{const "
    "v=this.total-this.comp;return "
    "v!==v&&(this.simple===Infinity||this.simple===-Infinity)?this.simple:v;}"
    "getAverage():number{return "
    "this.n===0?0:this.getSum()/this.n;}getMax():number{return "
    "this.hi;}getMin():number{return this.lo;}} "
    "class $OptionalValue{ "
    "kind:string;v:any;constructor(kind:string,v:any){this.kind=kind;this.v=v;} "
    "isEmpty():boolean{return this.v===null;}isPresent():boolean{return "
    "this.v!==null;} "
    "get():any{if(this.isEmpty())throw new Error('NoSuchElementException');return "
    "this.v;} "
    "getAsInt():number{return this.get();}getAsLong():number{return "
    "this.get();}getAsDouble():number{return this.get();} "
    "orElseThrow(f?:any):any{if(this.isEmpty()&&f!==undefined)throw f();return "
    "this.get();}orElse(other:any):any{return "
    "this.isEmpty()?other:this.v;}orElseGet(f:any):any{return "
    "this.isEmpty()?f():this.v;} "
    "ifPresent(f:any){if(this.isPresent())f(this.v);}ifPresentOrElse(f:any,g:any){if("
    "this.isPresent())f(this.v);else g();} "
    "filter(f:any):$OptionalValue{return this.isEmpty()||f(this.v)?this:new "
    "$OptionalValue(this.kind,null);}map(f:any):$OptionalValue{return "
    "this.isEmpty()?this:new "
    "$OptionalValue('',f(this.v));}flatMap(f:any):$OptionalValue{if(this.isEmpty())"
    "return this;const r=f(this.v);if(r===null)throw new "
    "Error('NullPointerException');return r;} "
    "or(f:any):$OptionalValue{if(this.isPresent())return this;const "
    "r=f();if(r===null)throw new Error('NullPointerException');return r;} "
    "equals(o:any):boolean{if(!(o instanceof "
    "$OptionalValue)||o.kind!==this.kind)return "
    "false;if(this.kind==='Double'&&this.v!==null&&o.v!==null){if(this.v===0&&o.v===0)"
    "return 1/this.v===1/o.v;if(this.v!==this.v)return o.v!==o.v;}return "
    "this.v===o.v;} "
    "toString():string{let "
    "s=String(this.v);if(this.kind==='Double'&&s.indexOf('.')<0&&s.indexOf('e')<0&&"
    "this.v!==Infinity&&this.v!==-Infinity&&this.v===this.v)s+='.0';return "
    "'Optional'+this.kind+(this.isEmpty()?'.empty':'['+s+']');} "
    "stream():$Pipeline{return new "
    "$Pipeline(this.kind,'of',this.isEmpty()?[]:[this.v]);}} "
    "class "
    "$PipeBuilder{kind:string;data:any[]=[];built:boolean=false;constructor(k:string){"
    "this.kind=k;}accept(v:any){if(this.built)throw new "
    "Error('IllegalStateException');this.data.push(v);}add(v:any):$PipeBuilder{this."
    "accept(v);return this;}build():$Pipeline{if(this.built)throw new "
    "Error('IllegalStateException');this.built=true;return new "
    "$Pipeline(this.kind,'of',this.data);}} "
    "class "
    "$PipeIterator{p:any;pending:boolean=false;done:boolean=false;constructor(p:any){"
    "this.p=p;}hasNext():boolean{if(!this.pending&&!this.done){this.pending=this.p."
    "advance();this.done=!this.pending;}return "
    "this.pending;}next():any{if(!this.hasNext())throw new "
    "Error('NoSuchElementException');this.pending=false;return "
    "this.p.current;}forEachRemaining(f:any){while(this.hasNext())f(this.next());}"
    "nextInt():number{return this.next();}nextDouble():number{return "
    "this.next();}nextLong():number{return this.next();}} "
    "class "
    "$PipeList{items:any[];constructor(a:any[]){this.items=a;}size():number{return "
    "this.items.length;}get(i:number):any{if(i<0||i>=this.items.length)throw new "
    "Error('IndexOutOfBoundsException');return this.items[i];}isEmpty():boolean{return "
    "this.items.length===0;}toArray():any[]{return this.items.slice();}} "
    "class $Pipeline{ "
    "handlers:any[]=[];closed:boolean=false;kind:string;op:string;args:any[];source:"
    "any;used:boolean=false;current:any=null;index:number=0;buffer:any[]=[];inner:any="
    "null;finished:boolean=false; "
    "constructor(k:string,op:string,args:any[],source:any=null){this.kind=k;this.op=op;"
    "this.args=args;this.source=source;if(source!==null)this.handlers=source.handlers;}"
    " "
    "isParallel():boolean{return false;}onClose(f:any):$Pipeline{if(this.used)throw "
    "new Error('IllegalStateException');if(f===null)throw new "
    "Error('NullPointerException');this.handlers.push(f);return this;} "
    "close(){if(this.closed)return;this.closed=true;this.used=true;let "
    "err:any=null;while(this.handlers.length){const "
    "cb=this.handlers.shift();try{cb();}catch(e){if(err===null)err=e;}}if(err!==null)"
    "throw err;} "
    "spliterator():$SplitCursor{this.claim();if(this.op==='of')return new "
    "$SplitCursor(this.args,0,this.args.length,this.args.length===0?16448:17488);if("
    "this.op==='split'){if(typeof "
    "this.args[0]==='function')this.args[0]=this.args[0]();return this.args[0];}return "
    "new $SplitCursor(null,0,9223372036854775807,16,new $PipeIterator(this));} "
    "claim(){if(this.used)throw new Error('IllegalStateException');this.used=true;} "
    "link(op:string,f:any,k:string=this.kind):$Pipeline{this.claim();return new "
    "$Pipeline(k,op,[f],this);} "
    "advance():boolean{if(this.finished)return false;const "
    "ok=this.pull();if(!ok)this.finished=true;return ok;} "
    "pull():boolean{const a=this.args,op=this.op,p=this.source,f=a[0]; "
    "if(op==='split'){if(typeof f==='function')a[0]=f();if(!a[0].advance())return "
    "false;this.current=a[0].current;return true;} "
    "if(op==='of'){if(this.index>=a.length)return "
    "false;this.current=a[this.index++];return true;} "
    "if(op==='range'||op==='rangeClosed'){const v=f+this.index++;this.current=v;return "
    "op==='range'?v<a[1]:v<=a[1];} "
    "if(op==='generate'){this.current=f();return true;} "
    "if(op==='iterate'){this.current=this.index++===0?f:a[a.length-1](this.current);"
    "return a.length===2||a[1](this.current);} "
    "if(op==='concat'){while(this.index<2){const "
    "q=a[this.index];if(q.advance()){this.current=q.current;return "
    "true;}this.index++;}return false;} "
    "if(op==='sorted'){if(this.index===0){while(p.advance())this.buffer.push(p.current)"
    ";this.buffer.sort((x:any,y:any)=>f===undefined?(x<y?-1:x>y?1:0):f(x,y));}if(this."
    "index>=this.buffer.length)return "
    "false;this.current=this.buffer[this.index++];return true;} "
    "if(op==='limit'&&this.index>=f)return false; "
    "for(;;){if(this.inner!==null){if(this.inner.advance()){this.current=this.inner."
    "current;return true;}this.inner=null;} "
    "if(!p.advance())return false;const x=p.current;this.current=x; "
    "if(op==='flatMap'){this.inner=f(x);if(this.inner!==null)this.inner.claim();"
    "continue;} "
    "if(op==='filter'&&!f(x))continue;if(op==='map')this.current=f(x);if(op==='peek')f("
    "x); "
    "if(op==='skip'&&this.index++<f)continue;if(op==='limit')this.index++; "
    "if(op==='takeWhile'&&!f(x))return "
    "false;if(op==='dropWhile'&&this.index===0){if(f(x))continue;this.index++;} "
    "if(op==='distinct'){if(this.buffer.includes(x))continue;this.buffer.push(x);}"
    "return true;}} "
    "limit(n:number):$Pipeline{if(n<0)throw new "
    "Error('IllegalArgumentException');return "
    "this.link('limit',n);}skip(n:number):$Pipeline{if(n<0)throw new "
    "Error('IllegalArgumentException');return this.link('skip',n);} "
    "filter(f:any):$Pipeline{return "
    "this.link('filter',f);}peek(f:any):$Pipeline{return "
    "this.link('peek',f);}distinct():$Pipeline{return "
    "this.link('distinct',null);}sorted(f?:any):$Pipeline{return "
    "this.link('sorted',f);}dropWhile(f:any):$Pipeline{return "
    "this.link('dropWhile',f);}takeWhile(f:any):$Pipeline{return "
    "this.link('takeWhile',f);} "
    "map(f:any):$Pipeline{return this.link('map',f);}flatMap(f:any):$Pipeline{return "
    "this.link('flatMap',f);} "
    "mapToInt(f:any):$Pipeline{return this.link('map',f,'Int');} "
    "flatMapToInt(f:any):$Pipeline{return this.link('flatMap',f,'Int');} "
    "mapToLong(f:any):$Pipeline{return this.link('map',f,'Long');} "
    "flatMapToLong(f:any):$Pipeline{return this.link('flatMap',f,'Long');} "
    "mapToDouble(f:any):$Pipeline{return this.link('map',f,'Double');} "
    "flatMapToDouble(f:any):$Pipeline{return this.link('flatMap',f,'Double');} "
    "mapToObj(f:any):$Pipeline{return this.link('map',f,'');} "
    "flatMapToObj(f:any):$Pipeline{return this.link('flatMap',f,'');} "
    "boxed():$Pipeline{return "
    "this.link('identity',null,'');}asLongStream():$Pipeline{return "
    "this.link('identity',null,'Long');}asDoubleStream():$Pipeline{return "
    "this.link('identity',null,'Double');} "
    "iterator():$PipeIterator{this.claim();return new "
    "$PipeIterator(this);}toArray():any[]{this.claim();const "
    "a:any[]=[];while(this.advance())a.push(this.current);return "
    "a;}toList():$PipeList{return new $PipeList(this.toArray());} "
    "count():number{this.claim();let n=0;while(this.advance())n++;return n;} "
    "forEach(f:any){this.claim();while(this.advance())f(this.current);}forEachOrdered("
    "f:any){this.forEach(f);} "
    "findFirst():$OptionalValue{this.claim();if(!this.advance())return new "
    "$OptionalValue(this.kind,null);if(this.current===null)throw new "
    "Error('NullPointerException');return new "
    "$OptionalValue(this.kind,this.current);}findAny():$OptionalValue{return "
    "this.findFirst();} "
    "anyMatch(f:any):boolean{this.claim();while(this.advance())if(f(this.current))"
    "return true;return "
    "false;}allMatch(f:any):boolean{this.claim();while(this.advance())if(!f(this."
    "current))return false;return true;}noneMatch(f:any):boolean{return "
    "!this.anyMatch(f);} "
    "summaryStatistics():$Statistics{this.claim();const s=new "
    "$Statistics(this.kind);while(this.advance())s.accept(this.current);return s;} "
    "sum():number{const v=this.summaryStatistics().getSum();return "
    "this.kind==='Int'?v|0:v;} "
    "average():$OptionalValue{const s=this.summaryStatistics();return new "
    "$OptionalValue('Double',s.n===0?null:s.getAverage());} "
    "min():$OptionalValue{const s=this.summaryStatistics();return new "
    "$OptionalValue(this.kind,s.n===0?null:s.lo);}max():$OptionalValue{const "
    "s=this.summaryStatistics();return new "
    "$OptionalValue(this.kind,s.n===0?null:s.hi);} "
    "reduce(...a:any[]):any{this.claim();let "
    "v=a[0];if(a.length===1){if(!this.advance())return new "
    "$OptionalValue(this.kind,null);v=this.current;}const "
    "f=a.length===1?a[0]:a[1];while(this.advance())v=f(v,this.current);return "
    "a.length===1?new $OptionalValue(this.kind,v):v;}} "
    "function $pipeFactory(k:string,op:string,...a:any[]):any{if(op==='builder')return "
    "new "
    "$PipeBuilder(k);if(op==='concat'){a[0].claim();a[1].claim();}if(op==='empty')"
    "return new $Pipeline(k,'of',[]);if(op==='ofNullable')return new "
    "$Pipeline(k,'of',a[0]===null?[]:a);return new "
    "$Pipeline(k,op,op==='of'&&a.length===1&&Array.isArray(a[0])?a[0]:a);} "
    "function "
    "$optionalFactory(k:string,op:string,v:any=null):$OptionalValue{if(op==='of'&&v==="
    "null)throw new Error('NullPointerException');return new $OptionalValue(k,v);} "
    " "
    /* DISTINCT plus each set implementation's ordering, sizing and mutability. */
    "function $setSplit(s:any):any{const a=s.toArray();const "
    "flags=s.t==='TreeSet'?1|4|16|64:"
    "s.t==='ConcurrentSkipListSet'?1|4|16|256|4096:s.t==='LinkedHashSet'?1|16|64|16384:"
    "s.t==='CopyOnWriteArraySet'?1|64|1024|16384:s.t==='ConcurrentKeySet'?1|256|4096:1|"
    "64;"
    "return new $SplitCursor(a,0,a.length,flags,null,s.comparator());}"
    "class $SplitCursor{order:any; "
    "array:any;index:number;end:number;flags:number;iter:any;current:any=null; "
    "constructor(a:any,start:number,end:number,flags:number,it:any=null,order:any=null)"
    "{this.order=order;if(a!==null&&("
    "start<0||end<start||end>a.length))throw new "
    "Error('ArrayIndexOutOfBoundsException');this.array=a;this.index=start;this.end="
    "end;this.flags=flags;this.iter=it;} "
    "characteristics():number{return "
    "this.flags;}hasCharacteristics(bits:number):boolean{return "
    "(this.flags&bits)===bits;}estimateSize():number{return "
    "this.end-this.index;}getExactSizeIfKnown():number{return "
    "this.hasCharacteristics(64)?this.estimateSize():-1;} "
    "getComparator():any{if(!this.hasCharacteristics(4))throw new "
    "Error('IllegalStateException');return this.order;} "
    "advance():boolean{if(this.iter!==null){if(!this.iter.hasNext())return "
    "false;this.current=this.iter.next();return true;}if(this.index>=this.end)return "
    "false;this.current=this.array[this.index++];return true;} "
    "tryAdvance(f:any):boolean{if(f===null)throw new "
    "Error('NullPointerException');if(!this.advance())return "
    "false;f(this.current);return true;} "
    "forEachRemaining(f:any){while(this.tryAdvance(f)){}} "
    "trySplit():any{if(this.iter!==null){const "
    "q:any[]=[];while(q.length<1024&&this.advance())q.push(this.current);if(q.length==="
    "0)return null;if(this.hasCharacteristics(64))this.end-=q.length;return new "
    "$SplitCursor(q,0,q.length,this.flags|16448);} "
    "const start=this.index,mid=(start+this.end)>>>1;if(mid<=start)return "
    "null;this.index=mid;return new "
    "$SplitCursor(this.array,start,mid,this.flags,null,this.order);}} "
    "function $splitFactory(op:string,...a:any[]):any{if(op==='iterator')return new "
    "$PipeIterator(a[0]);if(op.startsWith('empty'))return new "
    "$SplitCursor([],0,0,16448);const "
    "src=a[0],flags=a[a.length-1];if(op==='spliteratorUnknownSize')return new "
    "$SplitCursor(null,0,9223372036854775807,flags&~16448,src);if(!Array.isArray(src))"
    "return new "
    "$SplitCursor(null,0,a[1],(flags&4096)!==0?flags:flags|16448,src);return new "
    "$SplitCursor(src,a.length===4?a[1]:0,a.length===4?a[2]:src.length,flags|16448);} "
    "function "
    "$arrayPipe(k:string,op:string,a:any[],start:number=0,end:number=a.length):any{"
    "const s=new $SplitCursor(a,start,end,17488);return op==='stream'?new "
    "$Pipeline(k,'split',[s]):s;} "
    "function $fromSplit(k:string,...a:any[]):$Pipeline{if(a[a.length-1])throw new "
    "Error('UnsupportedOperationException');return new $Pipeline(k,'split',[a[0]]);} ";
