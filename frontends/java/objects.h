/* The null checks preserve eager argument evaluation but defer supplier calls. */
static const char *objects_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;
  const char *op = sdk_call(j, "java.util.Objects", &look);
  if (!op) {
    return NULL;
  }
  static const char *methods[] = {"isNull",
                                  "nonNull",
                                  "equals",
                                  "deepEquals",
                                  "compare",
                                  "hashCode",
                                  "hash",
                                  "checkIndex",
                                  "checkFromToIndex",
                                  "checkFromIndexSize",
                                  "toString",
                                  "requireNonNull",
                                  "requireNonNullElse",
                                  "requireNonNullElseGet",
                                  NULL};
  int i = 0;
  while (methods[i] && strcmp(op, methods[i])) {
    i++;
  }
  if (!methods[i]) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->objects = 1;
  write_word(j, "$objectStatic");
  argument_list(j, format(j, "'%s'", op));
  return i < 4 ? "boolean" : i < 10 ? "int" : i == 10 ? "String" : "";
}

static const char objects_support[] =
    "function $objectEqual(a:any,b:any,deep:boolean):boolean{if(a===b)return "
    "true;if(a===null||b===null)return "
    "false;if(deep&&Array.isArray(a)&&Array.isArray(b)){if(a.length!==b.length)return "
    "false;for(let i=0;i<a.length;i++)if(!$objectEqual(a[i],b[i],true))return "
    "false;return true;}return typeof a.equals==='function'&&a.equals(b);} "
    "function $objectHash(a:any):number{if(a===null)return 0;if(typeof "
    "a==='boolean')return a?1231:1237;if(typeof a==='number')return a|0;if(typeof "
    "a==='string'){let h=0;for(let "
    "i=0;i<a.length;i++)h=(31*h+a.charCodeAt(i))|0;return h;}return a.hashCode();} "
    "function $objectStatic(op:string,...args:any[]):any{const x=args[0];const "
    "y=args[1];const z=args[2];if(op==='isNull')return "
    "x===null;if(op==='nonNull')return x!==null; "
    "if(op==='equals'||op==='deepEquals')return "
    "$objectEqual(x,y,op==='deepEquals');if(op==='compare')return "
    "x===y?0:z.compare(x,y); "
    "if(op==='hashCode')return $objectHash(x);if(op==='hash'){const "
    "a=args.length===1&&Array.isArray(x)?x:args;let h=1;for(let "
    "i=0;i<a.length;i++)h=(31*h+$objectHash(a[i]))|0;return h;} "
    "if(op==='toString')return x===null?args.length===2?y:'null':x.toString(); "
    "if(op==='requireNonNull'){if(x===null)throw new "
    "Error('NullPointerException'+(args.length===1||y===null?'':': '+(typeof "
    "y==='string'?y:y.get())));return x;} "
    "if(op==='requireNonNullElse'||op==='requireNonNullElseGet'){if(x!==null)return "
    "x;if(y===null)throw new Error('NullPointerException');const "
    "result=op==='requireNonNullElse'?y:y.get();if(result===null)throw new "
    "Error('NullPointerException');return result;} "
    "if(op==='checkIndex'?x<0||x>=y:op==='checkFromToIndex'?x<0||x>y||y>z:x<0||y<0||x>"
    "z-y)throw new Error('IndexOutOfBoundsException');return x;} ";
