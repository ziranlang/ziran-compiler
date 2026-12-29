/* Standalone address tokens and the tokenizer used by Android's multi-entry
 * text widget. Resolve explicit imports before the package wildcard. */
enum { RFC_TOKEN = 1, RFC_TOKENIZER = 2 };

static int rfc822_kind(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strchr(owner, '.')) {
    Name *declared = lookup(j->declared_types, owner);
    if (declared) {
      owner = declared->type;
      if (!owner) {
        return 0;
      }
    } else if (!lookup(j->imports, "android.text.util")) {
      return 0;
    }
  }
  if (strchr(owner, '.')) {
    if (strncmp(owner, "android.text.util.", 18)) {
      return 0;
    }
    owner += 18;
  }
  if (!strcmp(owner, "Rfc822Token")) {
    return RFC_TOKEN;
  }
  return !strcmp(owner, "Rfc822Tokenizer") ? RFC_TOKENIZER : 0;
}

static const char *rfc822_type(Java *j, int kind) {
  j->rfc822 |= kind;
  j->objects = 1;
  if (kind == RFC_TOKENIZER) {
    j->char_sequences = 1;
    return "$Rfc822Tokenizer";
  }
  return "$Rfc822Token";
}

static const struct {
  int kind;
  const char *name;
} rfc822_statics[] = {{RFC_TOKEN, "quoteName"},
                      {RFC_TOKEN, "quoteComment"},
                      {RFC_TOKEN, "quoteNameIfNecessary"},
                      {RFC_TOKENIZER, "tokenize"}};

static const char *rfc822_static(Java *j, int kind, const char *name, Lexer look) {
  for (size_t i = 0; i < sizeof rfc822_statics / sizeof *rfc822_statics; i++) {
    if (kind != rfc822_statics[i].kind || strcmp(name, rfc822_statics[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    size_t start = j->length;
    int count = argument_list(j, NULL);
    const char *type = rfc822_type(j, kind);
    if (kind == RFC_TOKENIZER && count == 2) {
      wrap(j, start, "$Rfc822Tokenizer_append", "");
      return "void";
    }
    if (count != 1) {
      error(j, "invalid RFC 822 arguments");
    }
    wrap(j, start, format(j, "%s_%s", type, name), "");
    return kind == RFC_TOKEN ? "String" : "android.text.util.Rfc822Token[]";
  }
  return NULL;
}

static const char rfc822_token_support[] =
    "function $rfcEscape(s:string|null,comment:boolean):string{"
    "if(s===null)throw new Error('NullPointerException');let out='';"
    "for(let i=0;i<s.length;i++){const c=s.charCodeAt(i);"
    "if(c===92||(comment?(c===40||c===41):c===34))out+='\\\\';out+=s.charAt(i);}return "
    "out;}"
    "function $Rfc822Token_quoteName(s:string|null){return $rfcEscape(s,false);}"
    "function $Rfc822Token_quoteComment(s:string|null){return $rfcEscape(s,true);}"
    "function $Rfc822Token_quoteNameIfNecessary(s:string|null):string{"
    "if(s===null)throw new Error('NullPointerException');"
    "for(let i=0;i<s.length;i++){const c=s.charCodeAt(i);"
    "if(c!==32&&!(c>=65&&c<=90)&&!(c>=97&&c<=122)&&!(c>=48&&c<=57))"
    "return '\"'+$rfcEscape(s,false)+'\"';}return s;}"
    "class $Rfc822Token{name:string|null;address:string|null;comment:string|null;"
    "constructor(n:string|null,a:string|null,c:string|null){this.name=n;this.address=a;"
    "this.comment=c;}"
    "getName(){return this.name!;}getAddress(){return "
    "this.address!;}getComment(){return "
    "this.comment!;}"
    "setName(n:string|null){this.name=n;}setAddress(a:string|null){this.address=a;}"
    "setComment(c:string|null){this.comment=c;}"
    "equals(o:any):boolean{return o instanceof "
    "$Rfc822Token&&this.name===o.name&&this.address===o.address&&this.comment===o."
    "comment;}"
    "hashCode():number{let h=17;if(this.name!==null)h=(31*h+$objectHash(this.name))|0;"
    "if(this.address!==null)h=(31*h+$objectHash(this.address))|0;"
    "if(this.comment!==null)h=(31*h+$objectHash(this.comment))|0;return h;}"
    "toString():string{let out='';const n=this.name;const a=this.address;const "
    "c=this.comment;"
    "if(n)out+=$Rfc822Token_quoteNameIfNecessary(n)+' "
    "';if(c)out+='('+$rfcEscape(c,true)+') ';"
    "if(a)out+='<'+a+'>';return out;}}";

/* One scanner for cursor movement and both output forms. In cursor mode
 * (0) leave fields unmaterialized. Modes 1 and 2 append to the returned
 * array and caller collection respectively. Only unquoted spaces are collapsed, and
 * adjacent quoted spaces suppress the pending separator. */
static const char rfc822_tokenizer_support[] =
    "function $rfcScan(s:$JavaCharSequence|null,i:number,out:any,mode:number):number{"
    "const n=$textLength(s);if(i<0)throw new Error('StringIndexOutOfBoundsException');"
    "let name='';let address='';let comment='';let space=false;"
    "let quoted=false;let angle=false;let depth=0;"
    "while(i<n){let c=$textChar(s,i);"
    "if(angle){if(c===62)angle=false;else "
    "if(mode!==0)address+=String.fromCharCode(c);i++;continue;}"
    "if(depth>0||quoted){"
    "if(c===92){i++;if(i===n)break;c=$textChar(s,i);}"
    "else if(quoted){if(c===34){quoted=false;i++;continue;}}"
    "else if(c===40)depth++;else if(c===41){depth--;if(depth===0){i++;continue;}}"
    "if(depth>0){if(mode!==0)comment+=String.fromCharCode(c);i++;continue;}"
    "}else{if(c===44||c===59)break;"
    "if(c===60){angle=true;i++;continue;}if(c===40){depth=1;i++;continue;}"
    "if(c===34){quoted=true;i++;continue;}if(c===32)c=0;}"
    "if(mode!==0){if(c===0)space=true;else{"
    "if(space&&name.length>0&&name.charCodeAt(name.length-1)!==32&&c!==32)name+=' ';"
    "space=false;name+=String.fromCharCode(c);}}i++;}"
    "if(mode!==0&&(address.length>0||name.length>0)){"
    "const token=address.length>0?new $Rfc822Token(name,address,comment):new "
    "$Rfc822Token(null,name,comment);"
    "if(out===null)throw new "
    "Error('NullPointerException');if(mode===1)out.push(token);else "
    "out.add(token);}return i;}"
    "function $Rfc822Tokenizer_tokenize(s:$JavaCharSequence|null):$Rfc822Token[]{"
    "const out:$Rfc822Token[]=[];const n=$textLength(s);let i=0;"
    "while(i<n)i=$rfcScan(s,i,out,1)+1;return out;}"
    "function "
    "$Rfc822Tokenizer_append(s:$JavaCharSequence|null,out:{add(x:$Rfc822Token):boolean}"
    "|null):void{"
    "const n=$textLength(s);let i=0;while(i<n)i=$rfcScan(s,i,out,2)+1;}"
    "class "
    "$Rfc822Tokenizer{findTokenEnd(s:$JavaCharSequence|null,i:number):number{return "
    "$rfcScan(s,i,null,0);}"
    "findTokenStart(s:$JavaCharSequence|null,cursor:number):number{let best=0;let i=0;"
    "while(i<cursor){i=this.findTokenEnd(s,i);if(i<cursor){i++;"
    "if(i<cursor&&cursor>$textLength(s)+1)throw new "
    "Error('StringIndexOutOfBoundsException');"
    "while(i<cursor&&$textChar(s,i)===32)i++;if(i<cursor)best=i;}}return best;}"
    "terminateToken(s:$JavaCharSequence|null):string{return String(s)+', ';}}";

static void emit_rfc822(Java *j) {
  if (j->rfc822 & RFC_TOKENIZER) {
    wrap(j, 0, rfc822_tokenizer_support, "");
  }
  if (j->rfc822) {
    wrap(j, 0, rfc822_token_support, "");
  }
}
