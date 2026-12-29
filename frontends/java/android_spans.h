/* The two SDK strings differ in whether their spans can be edited. Both
 * preserve UTF-16 offsets and tag identity when slicing or taking snapshots. */
enum { SPAN_MUTABLE = 1, SPAN_IMMUTABLE, SPAN_SELECTION, SPAN_UTILS };

static const char *const span_owners[] = {NULL, "android.text.SpannableString",
                                          "android.text.SpannedString",
                                          "android.text.Selection", text_utils_owner};

static int span_kind(const char *owner) {
  if (owner && java_profile() != JAVA_JDK) {
    for (int i = 1; i <= SPAN_UTILS; i++) {
      if (!strcmp(owner, span_owners[i])) {
        return i;
      }
    }
  }
  return 0;
}

static const char *span_type(Java *j, int kind) {
  j->spans = j->objects = j->throwables = j->char_sequences = 1;
  return kind == SPAN_MUTABLE     ? "$SpannableString"
         : kind == SPAN_IMMUTABLE ? "$SpannedString"
                                  : "$Selection";
}

static const struct {
  int owner;
  const char *name, *result;
  int arity;
} span_statics[] = {{SPAN_MUTABLE, "valueOf", "android.text.SpannableString", 1},
                    {SPAN_IMMUTABLE, "valueOf", "android.text.SpannedString", 1},
                    {SPAN_SELECTION, "SELECTION_START", "Object", -1},
                    {SPAN_SELECTION, "SELECTION_END", "Object", -1},
                    {SPAN_SELECTION, "getSelectionStart", "int", 1},
                    {SPAN_SELECTION, "getSelectionEnd", "int", 1},
                    {SPAN_SELECTION, "setSelection", "void", 2},
                    {SPAN_SELECTION, "selectAll", "void", 1},
                    {SPAN_SELECTION, "removeSelection", "void", 1},
                    {SPAN_SELECTION, "extendSelection", "void", 2},
                    {SPAN_SELECTION, "extendToParagraphStart", "boolean", 1},
                    {SPAN_SELECTION, "extendToParagraphEnd", "boolean", 1},
                    {SPAN_UTILS, "stringOrSpannedString", "CharSequence", 1},
                    {SPAN_UTILS, "copySpansFrom", "void", 6}};

static const char *span_member(Java *j, int kind, const char *member, Lexer look) {
  for (size_t i = 0; i < sizeof span_statics / sizeof *span_statics; i++) {
    if (kind != span_statics[i].owner || strcmp(member, span_statics[i].name)) {
      continue;
    }
    int arity = span_statics[i].arity;
    if ((arity >= 0) != token_is(&look, "(")) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    write_word(j, format(j, "%s.%s", span_type(j, kind), member));
    if (arity >= 0) {
      int count = argument_list(j, NULL);
      if (count != arity && (count != 3 || strcmp(member, "setSelection"))) {
        error(j, "wrong number of Android span arguments");
      }
    }
    return span_statics[i].result;
  }
  return NULL;
}

/* Preserve Java result types through chained operations, especially charAt
 * and String.length(), whose representation differs in the shared IR. */
static const char *span_instance(Java *j, int span, const char *name) {
  static const struct {
    const char *name, *result;
    int arity;
  } methods[] = {{"charAt", "char", 1},
                 {"length", "int", 0},
                 {"getChars", "void", 4},
                 {"toString", "String", 0},
                 {"subSequence", "CharSequence", 2},
                 {"equals", "boolean", 1},
                 {"hashCode", "int", 0},
                 {"getSpanStart", "int", 1},
                 {"getSpanEnd", "int", 1},
                 {"getSpanFlags", "int", 1},
                 {"getSpans", "Object[]", 3},
                 {"nextSpanTransition", "int", 3},
                 {"setSpan", "void", 4},
                 {"removeSpan", "void", 1}};

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (!strcmp(name, methods[i].name)) {
      if (span == SPAN_IMMUTABLE &&
          (!strcmp(name, "setSpan") || !strcmp(name, "removeSpan"))) {
        error(j, "cannot change spans on SpannedString");
      }
      write_word(j, format(j, ".%s", name));
      if (argument_list(j, NULL) != methods[i].arity) {
        error(j, "wrong number of Android span arguments");
      }
      return methods[i].result;
    }
  }
  return NULL;
}

/* Queries include zero-length spans at either endpoint. Priority changes
 * query order only. Copying and hashing use the original insertion order.
 * Keep an identity index for repeated lookups while selection moves.
 * Count watchers before dispatch, including the newly inserted watcher.
 * With none installed, mutations can skip the sorted callback snapshot. */
static const char span_support[] =
    "const "
    "$spanWatchers={isInstance:(v:any)=>v!=null&&v['[[java:android.text.SpanWatcher]]']"
    "===true};"
    "function $spanRange(a:number,b:number,x:number,y:number):boolean{"
    "return x<=b&&y>=a&&(x===y||a===b||x!==b&&y!==a);}"
    "function $isSpanned(s:any):boolean{return s!=null&&typeof s==='object'&&typeof "
    "s.getSpans==='function';}"
    "function $spanRequired(s:any):any{if(s==null)throw new "
    "$JavaThrowable('java.lang.NullPointerException',null,null);return s;}"
    "class $SpanText{"
    "'[[java:android.text.Spanned]]'=true;'[[java:android.text.GetChars]]'=true;'[["
    "java:CharSequence]]'=true;"
    "text:string;spans:any[]=[];byTag=new Map<any,any>();watchers=0;"
    "append(t:any):void{this.spans.push(t);this.byTag.set(t.tag,t);"
    "if($spanWatchers.isInstance(t.tag))this.watchers++;}"
    "constructor(source:any,a:number=0,end?:number){"
    "const text=$spanRequired(source).toString();const "
    "b=end===undefined?text.length:end;"
    "if(a<0||a>b||b>text.length)throw new "
    "$JavaThrowable('java.lang.StringIndexOutOfBoundsException',null,null);"
    "this.text=text.substring(a,b);"
    "if(source instanceof $SpanText){for(const t of source.spans){"
    "if(!$spanRange(a,b,t.start,t.end))continue;"
    "this.append({tag:t.tag,start:Math.max(t."
    "start,a)-a,end:Math.min(t.end,b)-a,flags:t.flags});}}"
    "else if($isSpanned(source)){for(const tag of source.getSpans(a,b,$allTags)){"
    "this.append({tag:tag,start:Math.max(a,source.getSpanStart(tag))-a,end:Math."
    "min(b,source.getSpanEnd(tag))-a,flags:source.getSpanFlags(tag)});}}}"
    "toString():string{return this.text;}length():number{return this.text.length;}"
    "charAt(i:number):number{if(i<0||i>=this.text.length)throw new "
    "$JavaThrowable('java.lang.StringIndexOutOfBoundsException',null,null);return "
    "this.text.charCodeAt(i);}"
    "getChars(a:number,b:number,d:any,o:number):void{"
    "if(a<0||b<a||b>this.text.length)throw new "
    "$JavaThrowable('java.lang.StringIndexOutOfBoundsException',null,null);"
    "if(d==null)throw new $JavaThrowable('java.lang.NullPointerException',null,null);"
    "if(o<0||o+b-a>d.length)throw new "
    "$JavaThrowable('java.lang.StringIndexOutOfBoundsException',null,null);"
    "for(let i=a;i<b;i++)d[o+i-a]=this.text.charCodeAt(i);}"
    "getSpanStart(tag:any):number{const t=this.byTag.get(tag);return t?t.start:-1;}"
    "getSpanEnd(tag:any):number{const t=this.byTag.get(tag);return t?t.end:-1;}"
    "getSpanFlags(tag:any):number{const t=this.byTag.get(tag);return t?t.flags:0;}"
    "getSpans(a:number,b:number,kind:any):any[]{"
    "if(kind==null)throw new "
    "$JavaThrowable('java.lang.NullPointerException',null,null);"
    "const out:any[]=[];const priorities:number[]=[];"
    "for(const t of "
    "this.spans){if(!$spanRange(a,b,t.start,t.end)||(kind!==$allTags&&kind.name!=='"
    "java.lang.Object'&&!kind.isInstance(t.tag)))continue;"
    "const p=t.flags&16711680;let i=out.length;"
    "while(i>0&&priorities[i-1]<p)i--;"
    "out.splice(i,0,t.tag);priorities.splice(i,0,p);}return out;}"
    "nextSpanTransition(a:number,b:number,kind:any):number{for(const t of this.spans){"
    "if(kind==null?t.tag==null:!kind.isInstance(t.tag))continue;"
    "if(t.start>a&&t.start<b)b=t.start;if(t.end>a&&t.end<b)b=t.end;}return b;}";

static const char span_mutation[] =
    "equals(other:any):boolean{"
    "if(!$isSpanned(other)||other.toString()!==this.text)return false;"
    "const left=this.getSpans(0,this.length(),$allTags);const "
    "right=other.getSpans(0,this.length(),$allTags);"
    "if(left.length!==right.length)return false;"
    "for(let i=0;i<left.length;i++){const a=left[i];const b=right[i];"
    "if((a===this?b!==other:!$objectEqual(a,b,false))||this.getSpanStart(a)!==other."
    "getSpanStart(b)||this.getSpanEnd(a)!==other.getSpanEnd(b)||this.getSpanFlags(a)!=="
    "other.getSpanFlags(b))return false;}return true;}"
    "hashCode():number{let h=($objectHash(this.text)*31+this.spans.length)|0;"
    "for(const t of this.spans){if(t.tag!==this)h=(31*h+$spanHash(t.tag))|0;"
    "h=(31*h+t.start)|0;h=(31*h+t.end)|0;h=(31*h+t.flags)|0;}return h;}}"
    "const $spanIds=new WeakMap<object,number>();let $nextSpanId=1;"
    "function $spanHash(tag:any):number{if(tag==null||typeof tag!=='object'||typeof "
    "tag.hashCode==='function')return $objectHash(tag);"
    "if(!$spanIds.has(tag))$spanIds.set(tag,$nextSpanId++);return $spanIds.get(tag)!;}"
    "class $SpannedString extends $SpanText{"
    "constructor(s:any,a:number=0,b?:number){super(s,a,b);}"
    "'[[java:android.text.SpannedString]]'=true;"
    "static valueOf(s:any):$SpannedString{return s instanceof $SpannedString?s:new "
    "$SpannedString(s);}"
    "subSequence(a:number,b:number):$SpannedString{return new "
    "$SpannedString(this,a,b);}}"
    "class $SpannableString extends $SpanText{"
    "constructor(s:any,a:number=0,b?:number){super(s,a,b);}"
    "'[[java:android.text.SpannableString]]'=true;'[[java:android.text.Spannable]]'="
    "true;"
    "static valueOf(s:any):$SpannableString{return s instanceof $SpannableString?s:new "
    "$SpannableString(s);}"
    "subSequence(a:number,b:number):$SpannableString{return new "
    "$SpannableString(this,a,b);}"
    "checkParagraph(i:number,side:string):void{if(i>0&&i<this.length()&&this.charAt(i-"
    "1)!==10)"
    "throw new $JavaThrowable('java.lang.RuntimeException','PARAGRAPH span must "
    "'+side+' at paragraph boundary ('+i+' follows '+this.text.charAt(i-1)+')',null);}"
    "setSpan(tag:any,a:number,b:number,flags:number):void{"
    "if(a<0||b<a||b>this.text.length)throw new "
    "$JavaThrowable('java.lang.IndexOutOfBoundsException','setSpan ('+a+' ... '+b+') "
    "'+(b<a?'has end before start':b>this.length()?'ends beyond length "
    "'+this.length():'starts before 0'),null);"
    "if((flags&51)===51){this.checkParagraph(a,'start');this.checkParagraph(b,'end');}"
    "const t=this.byTag.get(tag);if(t){const x=t.start;const "
    "y=t.end;t.start=a;t.end=b;t.flags=flags;"
    "if(this.watchers)for(const w of "
    "this.getSpans(Math.min(x,a),Math.max(y,b),$spanWatchers))w.onSpanChanged(this,tag,"
    "x,y,a,b);}"
    "else{this.append({tag:tag,start:a,end:b,flags:flags});"
    "if(this.watchers)for(const w of "
    "this.getSpans(a,b,$spanWatchers))w.onSpanAdded(this,tag,a,b);}}"
    "removeSpan(tag:any,flags:number=0):void{for(let "
    "i=this.spans.length-1;i>=0;i--){const t=this.spans[i];"
    "if(t.tag===tag){this.spans.splice(i,1);this.byTag.delete(tag);"
    "if(this.watchers&&$spanWatchers.isInstance(tag))this.watchers--;"
    "if(this.watchers&&!(flags&512))for(const w of "
    "this.getSpans(t.start,t.end,$spanWatchers))w.onSpanRemoved(this,tag,t.start,t.end)"
    ";return;}}}}";

/* Selection is represented by two distinct POINT_POINT tags. Android
 * marks the start as intermediate and suppresses only its removal event. */
static const char selection_support[] =
    "class $Selection{"
    "static SELECTION_START={'[[java:android.text.NoCopySpan]]':true};"
    "static SELECTION_END={'[[java:android.text.NoCopySpan]]':true};"
    "static getSelectionStart(s:any):number{return "
    "$isSpanned(s)?s.getSpanStart($Selection.SELECTION_START):-1;}"
    "static getSelectionEnd(s:any):number{return "
    "$isSpanned(s)?s.getSpanStart($Selection.SELECTION_END):-1;}"
    "static setSelection(s:any,a:number,b:number=a):void{"
    "if($Selection.getSelectionStart(s)!==a||$Selection.getSelectionEnd(s)!==b){"
    "$spanRequired(s).setSpan($Selection.SELECTION_START,a,a,546);s.setSpan($Selection."
    "SELECTION_END,"
    "b,b,34);}}"
    "static "
    "extendSelection(s:any,i:number):void{if($spanRequired(s).getSpanStart($Selection."
    "SELECTION_END)!==i)s."
    "setSpan($Selection.SELECTION_END,i,i,34);}"
    "static "
    "selectAll(s:any):void{$Selection.setSelection(s,0,$spanRequired(s).length());}"
    "static "
    "removeSelection(s:any):void{$spanRequired(s).removeSpan($Selection.SELECTION_"
    "START,512);s."
    "removeSpan($Selection.SELECTION_END);}"
    "static paragraph(s:any,forward:boolean):boolean{"
    "const end=$Selection.getSelectionEnd($spanRequired(s));let i=end+(forward?1:-1);"
    "if(s instanceof $SpanText){"
    "i=forward?s.text.indexOf('\\n',i):i<0?-1:s.text.lastIndexOf('\\n',i);"
    "if(i<0)i=forward?s.text.length:0;}else{"
    "while(i>=0&&i<s.length()&&s.charAt(i)!==10)i+=forward?1:-1;"
    "if(i<0||i>=s.length())i=forward?s.length():0;}"
    "if(i===end)return false;$Selection.extendSelection(s,i);return true;}"
    "static extendToParagraphStart(s:any):boolean{return "
    "$Selection.paragraph(s,false);}"
    "static extendToParagraphEnd(s:any):boolean{return $Selection.paragraph(s,true);}"
    "static stringOrSpannedString(s:any):any{return s==null||s instanceof "
    "$SpannedString?s:$isSpanned(s)?new $SpannedString(s):s.toString();}"
    "static copySpansFrom(s:any,a:number,b:number,kind:any,d:any,o:number):void{"
    "for(const tag of $spanRequired(s).getSpans(a,b,kind==null?$allTags:kind)){"
    "const x=Math.max(a,s.getSpanStart(tag));const y=Math.min(b,s.getSpanEnd(tag));"
    "$spanRequired(d).setSpan(tag,x-a+o,y-a+o,s.getSpanFlags(tag));}}}";
