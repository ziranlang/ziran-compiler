/* TextUtils operates on Java UTF-16 offsets. Keep the String fast path and
 * the generic CharSequence path together so both observe the same ranges. */
static const char text_utils_owner[] = "android.text.TextUtils";

enum {
  TEXT_CORE = 1,
  TEXT_JOIN = 2,
  TEXT_SPLIT = 4,
  TEXT_CLASSIFY = 8,
  TEXT_OFFSETS = 16,
  TEXT_SPLITTER = 32
};

static const char simple_splitter[] = "android.text.TextUtils.SimpleStringSplitter";

static void text_nested_types(Java *j, Name **types) {
  const char *name = simple_splitter + sizeof text_utils_owner;
  if (!lookup(*types, name)) {
    declare(j, types, name, simple_splitter, 0);
  }
}

static int splitter_type(const char *owner) {
  return owner && !strcmp(owner, simple_splitter) && java_profile() != JAVA_JDK;
}

static int sdk_string_iterator(Java *j, const char *type) {
  if (strcmp(type, "Iterator<string>")) {
    return 0;
  }
  Name *import = lookup(j->android_types, "Iterator");
  return import && !strcmp(import->type, "java.util.Iterator");
}

static const char *enable_splitter(Java *j) {
  j->text_utils |= TEXT_SPLITTER;
  j->throwables = 1;
  return "$SimpleStringSplitter";
}

static const struct {
  const char *name, *result;
  int min_args, max_args, feature;
} text_methods[] = {
    {"isEmpty", "boolean", 1, 1, TEXT_CORE},
    {"equals", "boolean", 2, 2, TEXT_CORE},
    {"getTrimmedLength", "int", 1, 1, TEXT_CORE},
    {"getChars", "void", 5, 5, TEXT_CORE},
    {"substring", "string", 3, 3, TEXT_CORE},
    {"htmlEncode", "string", 1, 1, TEXT_CORE},
    {"regionMatches", "boolean", 5, 5, TEXT_CORE},
    {"indexOf", "int", 2, 4, TEXT_CORE},
    {"lastIndexOf", "int", 2, 4, TEXT_CORE},
    {"join", "String", 2, 2, TEXT_JOIN},
    {"split", "String[]", 2, 2, TEXT_SPLIT},
    {"getOffsetBefore", "int", 2, 2, TEXT_OFFSETS},
    {"getOffsetAfter", "int", 2, 2, TEXT_OFFSETS},
    {"isGraphic", "boolean", 1, 1, TEXT_CLASSIFY},
    {"isDigitsOnly", "boolean", 1, 1, TEXT_CLASSIFY},
    {"getCapsMode", "int", 3, 3, TEXT_CLASSIFY},
};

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
    j->text_utils |= text_methods[i].feature;
    switch (text_methods[i].feature) {
    case TEXT_JOIN:
      j->builders = 1;
      break;
    case TEXT_SPLIT:
      j->scan = 1;
      break;
    case TEXT_OFFSETS:
      j->char_sequences = 1;
      break;
    case TEXT_CLASSIFY:
      j->character_data = 1;
      break;
    }
    return text_methods[i].result;
  }
  return NULL;
}

static const char text_access_support[] =
    "function $textLength(s:any):number{if(s===null)throw new "
    "Error('NullPointerException');"
    "return typeof s==='string'?s.length:s.length();}"
    "function $textChar(s:any,i:number):number{return typeof "
    "s==='string'?s.charCodeAt(i):s.charAt(i);}";

static const char text_utils_support[] =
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

/* The iterator is the splitter itself. Android next() searches even after
 * exhaustion, so position == length and position > length behave differently.
 * On a null reset the old length survives but the string and cursor change. */
static const char text_splitter_support[] =
    "class $SimpleStringSplitter{"
    "  '[[java:android.text.TextUtils.SimpleStringSplitter]]'=true;"
    "  '[[java:android.text.TextUtils.StringSplitter]]'=true;"
    "  '[[java:java.util.Iterator]]'=true;"
    "  private delimiter:string;private text:string|null=null;"
    "  private position:number=0;private length:number=0;"
    "  constructor(c:number){this.delimiter=String.fromCharCode(c);}"
    "  setString(s:string|null):void{this.text=s;this.position=0;"
    "    if(s===null)throw new "
    "$JavaThrowable('java.lang.NullPointerException',null,null);"
    "    this.length=s.length;}"
    "  iterator():$SimpleStringSplitter{return this;}"
    "  *[Symbol.iterator]():Generator<string,void,unknown>{while(this.hasNext())yield "
    "this.next();}"
    "  hasNext():boolean{return this.position<this.length;}"
    "  next():string{const s=this.text;"
    "    if(s===null)throw new "
    "$JavaThrowable('java.lang.NullPointerException',null,null);"
    "    const start=this.position;"
    "    if(start>this.length)throw new "
    "$JavaThrowable('java.lang.StringIndexOutOfBoundsException',null,null);"
    "    let end=s.indexOf(this.delimiter,start);if(end<0)end=this.length;"
    "    this.position=end+1;return s.substring(start,end);}"
    "  remove():void{throw new "
    "$JavaThrowable('java.lang.UnsupportedOperationException',null,null);}"
    "}";

/* Plain CharSequence offsets step over surrogate pairs, even within a
 * grapheme cluster. Before short-circuits without calling length(). */
static const char text_offset_support[] =
    "function $text_getOffsetBefore(s:$JavaCharSequence|null,i:number):number{"
    "  if(i===0||i===1)return 0;"
    /* Only a pair beginning two units back can end at i. A single string
     * operation avoids reclassifying the receiver for each UTF-16 unit. */
    "  if(typeof s==='string'){"
    "    if(i<0||i>s.length)throw new Error('StringIndexOutOfBoundsException');"
    "    return (s.codePointAt(i-2) as number)>65535?i-2:i-1;"
    "  }"
    "  if(s===null)throw new Error('NullPointerException');"
    "  return $javaPrevious(s,0,i);"
    "}"
    "function $text_getOffsetAfter(s:$JavaCharSequence|null,i:number):number{"
    "  if(typeof s==='string'){"
    "    const n=s.length;"
    "    if(i===n||i===n-1)return n;"
    "    if(i<0||i>n)throw new Error('StringIndexOutOfBoundsException');"
    "    return i+((s.codePointAt(i) as number)>65535?2:1);"
    "  }"
    "  const n=$textLength(s);"
    "  if(i===n||i===n-1)return n;"
    "  return i+($javaPoint(s,i,n)>65535?2:1);"
    "}";

/* Use the same Unicode categories as java.lang.Character. Character's
 * getType operation is 21, decimal digits have category 9. */
static const char text_classify_support[] =
    "function $textCategory(c:number):number{return $javaCharacter(21,c);}"
    /* Exclude unassigned, separators, controls, formats and surrogates.
     * Private-use characters (18) are graphic per the platform method. */
    "function $textGraphic(c:number):boolean{"
    "  const type=$textCategory(c);"
    "  return type!==0&&(type<12||type>16)&&type!==19;"
    "}"
    "function $text_isGraphic(s:any):boolean{"
    "  if(typeof s==='number')return $textGraphic(s);"
    "  const n=$textLength(s);"
    "  for(let i=0;i<n;){"
    "    const cp=$javaPoint(s,i,n);"
    "    if($textGraphic(cp))return true;"
    "    i+=cp>65535?2:1;"
    "  }"
    "  return false;"
    "}"
    "function $text_isDigitsOnly(s:any):boolean{"
    "  const n=$textLength(s);"
    "  for(let i=0;i<n;){"
    /* Skip the Unicode range search for ASCII. Decode supplementary
     * digits as full code points on the same pass through mixed text. */
    "    const cp=$javaPoint(s,i,n);"
    "    if(cp<128?cp<48||cp>57:$textCategory(cp)!==9)return false;"
    "    i+=cp>65535?2:1;"
    "  }"
    "  return true;"
    "}"
    "function $textQuote(c:number,category:number):boolean{"
    "  return c===34||c===39||$textCategory(c)===category;"
    "}"
    "function $text_getCapsMode(s:any,off:number,requested:number):number{"
    "  if(off<0)return 0;"
    "  const words=8192,sentences=16384,mode=requested&4096;"
    "  if(!(requested&(words|sentences)))return mode;"
    "  if(off===0)return mode|words;"
    "  if(off>$textLength(s))throw new Error('StringIndexOutOfBoundsException');"
    "  let i=off;"
    "  while(i>0&&$textQuote($textChar(s,i-1),21))i--;"
    "  let j=i;"
    "  while(j>0&&($textChar(s,j-1)===32||$textChar(s,j-1)===9))j--;"
    "  if(j===0||$textChar(s,j-1)===10)return mode|words;"
    "  if(i===j)return mode;"
    "  if(!(requested&sentences))return mode|words;"
    "  while(j>0&&$textQuote($textChar(s,j-1),22))j--;"
    "  if(j===0)return mode;"
    "  const end=$textChar(s,j-1);"
    "  if(end===33||end===63)return mode|sentences;"
    "  if(end!==46)return mode;"
    /* A previous period in the same word marks an abbreviation. */
    "  for(let k=j-2;k>=0;k--){"
    "    const c=$textChar(s,k);"
    "    if(c===46)return mode;"
    "    const type=$textCategory(c);"
    "    if(type<1||type>5)break;"
    "  }"
    "  return mode|sentences;"
    "}";

static void emit_text_utils(Java *j) {
  if ((j->text_utils & (TEXT_CORE | TEXT_CLASSIFY | TEXT_OFFSETS)) ||
      (j->rfc822 & RFC_TOKENIZER)) {
    wrap(j, 0, text_access_support, "");
  }
  if (j->text_utils & TEXT_SPLITTER) {
    wrap(j, 0, text_splitter_support, "");
  }
  if (j->text_utils & TEXT_OFFSETS) {
    wrap(j, 0, text_offset_support, "");
  }
  if (j->text_utils & TEXT_CLASSIFY) {
    wrap(j, 0, text_classify_support, "");
  }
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
