/* TextUtils operates on Java UTF-16 offsets. Keep the String fast path and
 * the generic CharSequence path together so both observe the same ranges. */
static const char text_utils_owner[] = "android.text.TextUtils";

enum { TEXT_CORE = 1, TEXT_JOIN = 2, TEXT_SPLIT = 4 };

static const struct {
  const char *name, *result;
  int min_args, max_args;
} text_methods[] = {{"isEmpty", "boolean", 1, 1},       {"equals", "boolean", 2, 2},
                    {"getTrimmedLength", "int", 1, 1},  {"getChars", "void", 5, 5},
                    {"substring", "string", 3, 3},      {"htmlEncode", "string", 1, 1},
                    {"regionMatches", "boolean", 5, 5}, {"indexOf", "int", 2, 4},
                    {"lastIndexOf", "int", 2, 4},       {"join", "String", 2, 2},
                    {"split", "String[]", 2, 2}};

static const char *text_utils_member(Java *j, const char *member, Lexer look) {
  if (!token_is(&look, "(")) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof text_methods / sizeof *text_methods; i++) {
    if (strcmp(member, text_methods[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "$text_%s", member));
    int count = argument_list(j, NULL);
    if (count < text_methods[i].min_args || count > text_methods[i].max_args) {
      error(j, "wrong number of TextUtils arguments");
    }
    if (!strcmp(member, "join")) {
      j->builders = 1;
      j->text_utils |= TEXT_JOIN;
    } else if (!strcmp(member, "split")) {
      j->scan = 1;
      j->text_utils |= TEXT_SPLIT;
    } else {
      j->text_utils |= TEXT_CORE;
    }
    return text_methods[i].result;
  }
  return NULL;
}

static const char text_utils_support[] =
    "function $textLength(s:any):number{if(s===null)throw new "
    "Error('NullPointerException');"
    "return typeof s==='string'?s.length:s.length();}"
    "function $textChar(s:any,i:number):number{return typeof "
    "s==='string'?s.charCodeAt(i):s.charAt(i);}"
    "function $textRange(s:any,a:number,b:number):void{const n=$textLength(s);"
    "if(a<0||a>b||b>n)throw new Error('StringIndexOutOfBoundsException');}"
    "function $text_isEmpty(s:any):boolean{return s===null||$textLength(s)===0;}"
    "function $text_getTrimmedLength(s:any):number{let i=0;let end=$textLength(s);"
    "while(i<end&&$textChar(s,i)<=32)i++;while(end>i&&$textChar(s,end-1)<=32)end--;"
    "return end-i;}"
    "function $text_getChars(s:any,a:number,b:number,d:number[],off:number):void{"
    "$textRange(s,a,b);if(d===null)throw new Error('NullPointerException');"
    "if(off<0||off+b-a>d.length)throw new Error('StringIndexOutOfBoundsException');"
    "for(let i=a;i<b;i++)d[off++]=$textChar(s,i);}"
    "function $text_substring(s:any,a:number,b:number):string{$textRange(s,a,b);"
    "if(typeof s==='string')return s.substring(a,b);let out='';"
    "for(let i=a;i<b;i++)out+=String.fromCharCode(s.charAt(i));return out;}"
    "function $text_regionMatches(a:any,i:number,b:any,j:number,n:number):boolean{"
    "if(n<0||n>1073741823)throw new Error('IndexOutOfBoundsException');"
    "$textRange(a,i,i+n);$textRange(b,j,j+n);"
    "for(let k=0;k<n;k++)if($textChar(a,i+k)!==$textChar(b,j+k))return false;return "
    "true;}"
    "function $text_equals(a:any,b:any):boolean{if(a===b)return "
    "true;if(a===null||b===null)return false;"
    "const n=$textLength(a);return n===$textLength(b)&&$text_regionMatches(a,0,b,0,n);}"
    /* The char overload takes an exclusive end. Empty sequences return the
     * supplied start verbatim, even if it lies outside the source. */
    "function $text_indexOf(s:any,q:any,start:number=0,end?:number):number{"
    "if(typeof q!=='number'&&end!==undefined&&$textLength(q)===0)return start;"
    "const size=$textLength(s);const stop=end===undefined?size:end;"
    "if(typeof q==='number'){if(start>=stop)return -1;"
    "if(end===undefined&&typeof s==='string')start=Math.max(0,start);"
    "if(start<0)throw new Error('StringIndexOutOfBoundsException');"
    /* Android validates each 500-unit block before searching it. A match in
     * an earlier complete block can still precede an invalid trailing range. */
    "const limit=stop<=size?stop:start+500*Math.max(0,Math.floor((size-start)/500));"
    "if(typeof s==='string'){const k=s.indexOf(String.fromCharCode(q),start);"
    "if(k>=0&&k<limit)return k;}else{"
    "for(let i=start;i<limit;i++)if($textChar(s,i)===q)return i;}"
    "if(stop>size)throw new Error('StringIndexOutOfBoundsException');return -1;}"
    "const n=$textLength(q);if(n===0)return start;"
    "if(typeof s==='string'&&typeof q==='string'&&stop<=size){"
    "const k=s.indexOf(q,Math.max(0,start));return k<=stop-n?k:-1;}"
    "if(start<0&&typeof s!=='string')throw new "
    "Error('StringIndexOutOfBoundsException');"
    "for(let i=Math.max(0,start);i<=stop-n&&i<size;i++)"
    "if($textChar(s,i)===$textChar(q,0)&&$text_regionMatches(s,i,q,0,n))return "
    "i;return -1;}"
    /* Reverse search includes the last index and validates blocks from the end. */
    "function $text_lastIndexOf(s:any,c:number,a?:number,b?:number):number{"
    "if(b!==undefined&&b<0)return -1;"
    "const n=$textLength(s);const start=b===undefined||a===undefined?0:a;"
    "const last=Math.min(n-1,b===undefined?(a===undefined?n-1:a):b);"
    "if(last<start)return -1;"
    "const limit=start>=0?start:(last+1)%500;"
    "if(typeof s==='string'){const k=s.lastIndexOf(String.fromCharCode(c),last);"
    "if(k>=limit)return k;}else{"
    "for(let i=last;i>=limit;i--)if($textChar(s,i)===c)return i;}"
    "if(start<0)throw new Error('StringIndexOutOfBoundsException');return -1;}"
    "function $text_htmlEncode(s:string):string{let result='';const n=$textLength(s);"
    "for(let i=0;i<n;i++){const c=s.charCodeAt(i);result+=c===60?'&lt;':c===62?'&gt;':"
    "c===38?'&amp;':c===39?'&#39;':c===34?'&quot;':s.charAt(i);}return result;}";

/* An Iterable need not be a Collection. Consume its iterator exactly once. */
static const char text_join_support[] =
    "function $text_join(delimiter:any,tokens:any):string{"
    "  if(tokens===null)throw new Error('NullPointerException');"
    "  const parts:string[]=[];"
    "  if(Array.isArray(tokens)){"
    "    for(let i=0;i<tokens.length;i++)parts.push($builderText(tokens[i]));"
    "  }else{"
    "    const it=tokens.iterator();"
    "    while(it.hasNext())parts.push($builderText(it.next()));"
    "  }"
    "  return parts.join($builderText(delimiter));"
    "}";

/* Android checks empty input before evaluating the pattern. A negative
 * limit preserves every trailing field in both overloads. */
static const char text_split_support[] =
    "function $text_split(text:string,pattern:any):string[]{"
    "  if(text===null)throw new Error('NullPointerException');"
    "  if(text.length===0)return [];"
    "  if(pattern===null)throw new Error('NullPointerException');"
    "  const regex=typeof pattern==='string'?new $Pattern(pattern):pattern;"
    "  return regex.split(text,-1);"
    "}";

static void emit_text_utils(Java *j) {
  if (j->text_utils & TEXT_CORE) {
    wrap(j, 0, text_utils_support, "");
  }
  if (j->text_utils & TEXT_JOIN) {
    wrap(j, 0, text_join_support, "");
  }
  if (j->text_utils & TEXT_SPLIT) {
    wrap(j, 0, text_split_support, "");
  }
}
