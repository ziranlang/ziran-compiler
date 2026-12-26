/* Recognize qualified and explicitly imported SDK calls before ordinary member
 * lookup. Keep application classes and shadowing variables on the normal path. */
static const char *sdk_member(Java *j, const char *owner, Lexer *look) {
  *look = j->l;
  if (look->token.kind != TOK_NAME || lookup(j->locals, look->token.text) ||
      lookup(j->members, look->token.text)) {
    return NULL;
  }
  Name *import = lookup(j->declared_types, look->token.text);
  if (import) {
    if (!import->type || strcmp(import->type, owner)) {
      return NULL;
    }
    lex_next(look);
  } else {
    while (*owner) {
      size_t n = strcspn(owner, ".");
      if (look->token.kind != TOK_NAME || strlen(look->token.text) != n ||
          strncmp(look->token.text, owner, n)) {
        return NULL;
      }
      lex_next(look);
      owner += n;
      if (!*owner) {
        break;
      }
      if (!token_take(look, ".")) {
        return NULL;
      }
      owner++;
    }
  }
  if (!token_take(look, ".") || look->token.kind != TOK_NAME) {
    return NULL;
  }
  const char *method = look->token.text;
  lex_next(look);
  return method;
}

static const char *sdk_call(Java *j, const char *owner, Lexer *look) {
  const char *name = sdk_member(j, owner, look);
  return name && token_is(look, "(") ? name : NULL;
}

static const char *array_call(Java *j) {
  Lexer look;
  const char *method = sdk_call(j, "java.util.Arrays", &look);
  if (!method) {
    return NULL;
  }
  const char *names[] = {"equals", "compare",     "compareUnsigned", "mismatch",
                         "fill",   "sort",        "parallelSort",    "binarySearch",
                         "copyOf", "copyOfRange", "hashCode",        "toString",
                         NULL};
  int i = 0;
  while (names[i] && strcmp(method, names[i])) {
    i++;
  }
  if (!names[i]) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  size_t start = j->length;
  const char *type = operation(j, 2);
  size_t n = strcspn(type, "[");
  if (strcmp(type + n, "[]")) {
    error(j, "expected a one-dimensional array");
  }
  const char *element = source_text(j->l.source->arena, type, n);
  int argc = 1;
  while (take(j, ",")) {
    write_word(j, ",");
    expression(j, NULL);
    argc++;
  }
  expect(j, ")");
  if ((i <= 3 && argc != 2 && argc != 6) ||
      ((i == 4 || i == 7) && argc != 2 && argc != 4) ||
      ((i == 5 || i == 6) && argc != 1 && argc != 3) || (i == 8 && argc != 2) ||
      (i == 9 && argc != 3) || (i >= 10 && argc != 1)) {
    error(j, "unsupported Arrays overload");
  }
  if ((i == 11) && (!strcmp(element, "double") || !strcmp(element, "float"))) {
    error(j, "unsupported floating array conversion");
  }
  if (strcmp(element, "boolean") && strcmp(element, "char") &&
      strcmp(element, "byte") && strcmp(element, "short") && strcmp(element, "int") &&
      strcmp(element, "double") && strcmp(element, "float") &&
      strcmp(element, "long") && strcmp(element, "String")) {
    error(j, "unsupported Arrays element type");
  }
  j->arrays = 1;
  wrap(j, start, format(j, "$arrays('%s','%s',[", method, element), "])");
  return i == 0             ? "boolean"
         : i >= 4 && i <= 6 ? "void"
         : i == 8 || i == 9 ? type
         : i == 11          ? "String"
                            : "int";
}

/* Array arguments are evaluated once, in source order. All range endpoints
 * are exclusive. Comparator ordering includes NaN and signed zero. */
static const char arrays_support[] =
    "function $acmp(t:string,x:any,y:any,u:boolean):number {"
    " if(x===y){if((t==='float'||t==='double')&&x===0){if(1/x<1/y)return "
    "-1;if(1/x>1/y)return 1;}return 0;}"
    " if(t==='String'){let k=0;while(k<x.length&&k<y.length){const "
    "d=x.charCodeAt(k)-y.charCodeAt(k);if(d!==0)return d;k++;}return "
    "x.length-y.length;}"
    " if(t==='byte')return u?(x&255)-(y&255):x-y; if(t==='short')return "
    "u?(x&65535)-(y&65535):x-y; if(t==='char')return x-y;"
    " if(u&&t==='long')return (x<0)!==(y<0)?(x<0?1:-1):x<y?-1:1;"
    " if(u)return (x>>>0)<(y>>>0)?-1:1; if(x!==x)return y!==y?0:1; if(y!==y)return -1; "
    "return x<y?-1:1;} "
    "function $arange(a:any,l:number,h:number):void {if(l>h)throw new "
    "Error('IllegalArgumentException');if(l<0||h>a.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');} "
    "function $arrays(m:string,t:string,p:any[]):any {const a=p[0];const n=p.length;"
    " if(m==='hashCode'){if(a===null)return 0;let h=1;for(let "
    "k=0;k<a.length;k++){const v=a[k];let x=0;if(t==='String'){if(v!==null)for(let "
    "i=0;i<v.length;i++)x=(31*x+v.charCodeAt(i))|0;}else "
    "if(t==='float'||t==='double'){const d=new DataView(new ArrayBuffer(8));"
    "if(t==='float'){d.setFloat32(0,v);x=v!==v?2143289344:d.getInt32(0);}"
    "else{d.setFloat64(0,v);x=v!==v?2146959360:d.getInt32(0)^d.getInt32(4);}}else "
    "x=t==='long'?(v^Math.floor(v/"
    "4294967296)):t==='boolean'?(v?1231:1237):v;h=(31*h+x)|0;}return h;}"
    " if(m==='toString'){if(a===null)return 'null';let s='[';for(let "
    "k=0;k<a.length;k++){if(k>0)s+=', "
    "';s+=t==='char'?String.fromCharCode(a[k]):String(a[k]);}return s+']';}"
    " if(m==='copyOf'||m==='copyOfRange'){const l=n===2?0:p[1];const "
    "h=p[n-1];if(h<l)throw new "
    "Error(n===2?'NegativeArraySizeException':'IllegalArgumentException');if(l<0||l>a."
    "length)throw new Error('ArrayIndexOutOfBoundsException');const "
    "result:any[]=[];for(let "
    "k=l;k<h;k++)result.push(k<a.length?a[k]:t==='String'?null:t==='boolean'?false:0);"
    "return result;}"
    " if(m==='equals'||m==='mismatch'||m==='compare'||m==='compareUnsigned'){const "
    "b=p[n===2?1:3];if(n===2&&m!=='mismatch'){if(a===b)return "
    "m==='equals'?true:0;if(a===null||b===null)return "
    "m==='equals'?false:a===null?-1:1;}"
    " const l=n===2?0:p[1];const h=n===2?a.length:p[2];const r=n===2?0:p[4];const "
    "e=n===2?b.length:p[5];$arange(a,l,h);$arange(b,r,e);let k=0;"
    " while(l+k<h&&r+k<e){const x=a[l+k];const y=b[r+k];const "
    "d=t==='String'&&(x===null||y===null)?(x===y?0:x===null?-1:1):$acmp(t,x,y,m==='"
    "compareUnsigned');if(d!==0)return "
    "m==='equals'?false:m==='mismatch'?k:d;k++;}const diff=(h-l)-(e-r);return "
    "m==='equals'?diff===0:m==='mismatch'?(diff===0?-1:k):diff;}"
    " let lo=n>2?p[1]:0;let hi=n>2?p[2]:a.length;$arange(a,lo,hi);const key=p[n-1];"
    " if(m==='fill'){for(let i=lo;i<hi;i++)a[i]=key;return;}"
    " if(m==='binarySearch'){while(lo<hi){const mid=(lo+hi-1)>>>1;const "
    "d=$acmp(t,a[mid],key,false);if(d===0)return mid;if(d<0)lo=mid+1;else "
    "hi=mid;}return -lo-1;}"
    /* Stable bottom-up merge, with one reusable workspace. */
    " const tmp:any[]=[];for(let w=1;w<hi-lo;w*=2){for(let "
    "base=lo;base+w<hi;base+=w*2){const mid=base+w;const end=mid+w<hi?mid+w:hi;let "
    "i=base;let j=mid;for(let "
    "k=base;k<end;k++){if(j===end||(i<mid&&$acmp(t,a[i],a[j],false)<=0)){tmp[k-base]=a["
    "i];i++;}else{tmp[k-base]=a[j];j++;}}for(let "
    "k=base;k<end;k++)a[k]=tmp[k-base];}}} ";
