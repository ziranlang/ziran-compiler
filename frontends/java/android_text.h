/* TextUtils operates on Java UTF-16 offsets. Keep the String fast path and
 * the generic CharSequence path together so both observe the same ranges. */
static const char text_utils_owner[] = "android.text.TextUtils";

static const struct {
  const char *name, *result;
  int min_args, max_args;
} text_methods[] = {{"isEmpty", "boolean", 1, 1},       {"equals", "boolean", 2, 2},
                    {"getTrimmedLength", "int", 1, 1},  {"getChars", "void", 5, 5},
                    {"substring", "string", 3, 3},      {"htmlEncode", "string", 1, 1},
                    {"regionMatches", "boolean", 5, 5}, {"indexOf", "int", 2, 4},
                    {"lastIndexOf", "int", 2, 4}};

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
    j->text_utils = 1;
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
    "const size=$textLength(s);const stop=end===undefined?size:end;"
    "if(typeof q==='number'){if(start>=stop)return -1;"
    "if(end===undefined&&typeof s==='string')start=Math.max(0,start);"
    "if(start<0)throw new Error('StringIndexOutOfBoundsException');"
    "for(let i=start;i<stop;i++){if(i>=size)throw new "
    "Error('StringIndexOutOfBoundsException');"
    "if($textChar(s,i)===q)return i;}return -1;}"
    "const n=$textLength(q);if(n===0)return start;"
    "for(let i=Math.max(0,start);i<=stop-n&&i<size;i++)"
    "if($textChar(s,i)===$textChar(q,0)&&$text_regionMatches(s,i,q,0,n))return "
    "i;return -1;}"
    /* The three-argument reverse search takes a last index. The fourth
     * argument, when present, is inclusive. */
    "function $text_lastIndexOf(s:any,c:number,a?:number,b?:number):number{"
    "const n=$textLength(s);const start=b===undefined?0:a;"
    "const last=b===undefined?(a===undefined?n-1:a):b;"
    "for(let i=Math.min(n-1,last);i>=start;i--){if(i<0)throw new "
    "Error('StringIndexOutOfBoundsException');"
    "if($textChar(s,i)===c)return i;}return -1;}"
    "function $text_htmlEncode(s:string):string{let result='';const n=$textLength(s);"
    "for(let i=0;i<n;i++){const c=s.charCodeAt(i);result+=c===60?'&lt;':c===62?'&gt;':"
    "c===38?'&amp;':c===39?'&#39;':c===34?'&quot;':s.charAt(i);}return result;}";
