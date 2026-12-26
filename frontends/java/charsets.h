/* The Java charset APIs use their canonical names and object identity across
 * constructors, static fields and factory lookups within a compilation unit. */
static const char *charset_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }

  static const struct {
    const char *owner, *fields[7];
  } types[] = {
      {"java.nio.charset.StandardCharsets",
       {"UTF_8", "US_ASCII", "ISO_8859_1", "UTF_16", "UTF_16BE", "UTF_16LE", NULL}},
      {"java.nio.charset.CodingErrorAction", {"REPORT", "REPLACE", "IGNORE", NULL}},
      {"java.nio.charset.CoderResult", {"UNDERFLOW", "OVERFLOW", NULL}},
      {"java.nio.charset.Charset", {NULL}},
      {NULL, {NULL}}};

  for (int i = 0; types[i].owner; i++) {
    Lexer look;
    const char *member = sdk_member(j, types[i].owner, &look);
    if (!member) {
      continue;
    }
    int k = 0;
    while (types[i].fields[k] && strcmp(member, types[i].fields[k])) {
      k++;
    }
    int method = !types[i].fields[k];
    if (method && (!token_is(&look, "(") ||
                   !((i == 2 && (!strcmp(member, "malformedForLength") ||
                                 !strcmp(member, "unmappableForLength"))) ||
                     (i == 3 && (!strcmp(member, "defaultCharset") ||
                                 !strcmp(member, "isSupported") ||
                                 !strcmp(member, "forName")))))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->charsets = j->buffers = j->java_text = j->pipelines = j->builders = 1;
    if (method) {
      write_word(j, "$charsetCall");
      argument_list(j, format(j, "'%s'", member));
    } else {
      write_word(j, format(j, "$%s[%d]",
                           i == 0   ? "charsets"
                           : i == 1 ? "codingActions"
                                    : "codingResults",
                           k));
    }
    if (!strcmp(member, "isSupported")) {
      return "boolean";
    }
    return i ? types[i].owner : types[3].owner;
  }
  return NULL;
}

static const char charset_support[] =
    "class "
    "$CodingAction{key:string;constructor(key:string){this.key=key;}toString():string{"
    "return this.key;}} "
    "const $codingActions= [new $CodingAction('REPORT'),new "
    "$CodingAction('REPLACE'),new $CodingAction('IGNORE')]; "
    "class "
    "$CodingResult{kind:string;n:number;constructor(k:string,n:number=0){this.kind=k;"
    "this.n=n;} "
    "isError():boolean{return this.n>0;}isOverflow():boolean{return "
    "this.kind==='OVERFLOW';}isUnderflow():boolean{return "
    "this.kind==='UNDERFLOW';}isMalformed():boolean{return "
    "this.kind==='MALFORMED';}isUnmappable():boolean{return "
    "this.kind==='UNMAPPABLE';}length():number{if(!this.n)throw new "
    "Error('UnsupportedOperationException');return this.n;} "
    "toString():string{return "
    "this.n?this.kind+'['+this.n+']':this.kind;}throwException():void{throw new "
    "Error(this.isUnderflow()?'BufferUnderflowException':this.isOverflow()?'"
    "BufferOverflowException':this.isMalformed()?'MalformedInputException':'"
    "UnmappableCharacterException');}} "
    "const $codingResults=[new $CodingResult('UNDERFLOW'),new "
    "$CodingResult('OVERFLOW')]; "
    "class "
    "$JavaCharset{key:string;mode:number;constructor(name:string,mode:number){this.key="
    "name;this.mode=mode;} "
    "name():string{return this.key;}displayName(...locale:any[]):string{return "
    "this.key;}toString():string{return this.key;}canEncode():boolean{return "
    "true;}isRegistered():boolean{return !this.key.startsWith('X-');} "
    "hashCode():number{let h=0;for(let "
    "i=0;i<this.key.length;i++)h=(31*h+this.key.charCodeAt(i))|0;return h;} "
    "compareTo(c:$JavaCharset):number{return new "
    "$Builder(this.key.toLowerCase()).compareTo(new "
    "$Builder(c.key.toLowerCase()));}equals(c:any):boolean{return c instanceof "
    "$JavaCharset&&this.key===c.key;} "
    "contains(c:$JavaCharset):boolean{return "
    "this.mode===c.mode||c.mode===7||this.mode!==1&&this.mode!==7;} "
    "encode(v:any):any{const text=typeof v==='string'?v:v.toString();const "
    "bytes=$encodeString(text,this.mode);if(typeof "
    "v!=='string')v.position(v.limit());return $heapBuffer('Byte',false,[bytes]);} "
    "decode(v:any):any{const "
    "a:number[]=[];while(v.hasRemaining())a.push(v.get());const "
    "text=$decodeString(a,0,a.length,this.mode);const data:number[]=[];for(let "
    "i=0;i<text.length;i++)data.push(text.charCodeAt(i));return "
    "$heapBuffer('Char',false,[data]);} "
    "newEncoder():any{return new $CharsetCodec(this,true);}newDecoder():any{return new "
    "$CharsetCodec(this,false);}} "
    "const $charsets=[new $JavaCharset('UTF-8',8),new $JavaCharset('US-ASCII',7),new "
    "$JavaCharset('ISO-8859-1',1),new $JavaCharset('UTF-16',16),new "
    "$JavaCharset('UTF-16BE',17),new $JavaCharset('UTF-16LE',18)]; "
    "function "
    "$charsetCall(op:string,...args:any[]):any{if(op==='defaultCharset')return "
    "$charsets[0];const "
    "x=args[0];if(op==='malformedForLength'||op==='unmappableForLength'){if(x<1)throw "
    "new Error('IllegalArgumentException');return new "
    "$CodingResult(op==='malformedForLength'?'MALFORMED':'UNMAPPABLE',x);} "
    "const key=x.toUpperCase();let c:any=null;for(let "
    "i=0;i<$charsets.length;i++)if($charsets[i].key===key)c=$charsets[i];if(key==='"
    "UTF8')c=$charsets[0];if(key==='ASCII')c=$charsets[1];if(key==='ISO8859_1'||key==='"
    "ISO8859-1'||key==='LATIN1')c=$charsets[2];if(key==='UTF16')c=$charsets[3];if(op==="
    "'isSupported')return c!==null;if(c!==null)return c;if(args.length>1)return "
    "args[1];throw new Error('UnsupportedCharsetException');} "
    "class "
    "$CharsetCodec{cs:$JavaCharset;writing:boolean;bad:any;unmapped:any;repl:any;state:"
    "number=0; "
    "constructor(cs:$JavaCharset,write:boolean){this.cs=cs;this.writing=write;this.bad="
    "$codingActions[0];this.unmapped=$codingActions[0];this.repl=write?cs.mode===18?[-"
    "3,-1]:cs.mode>=16?[-1,-3]:[63]:'\ufffd';} "
    "charset():$JavaCharset{return this.cs;}isAutoDetecting():boolean{return false;} "
    "malformedInputAction():any{return "
    "this.bad;}unmappableCharacterAction():any{return "
    "this.unmapped;}onMalformedInput(x:any):any{if(x===null)throw new "
    "Error('IllegalArgumentException');this.bad=x;return "
    "this;}onUnmappableCharacter(x:any):any{if(x===null)throw new "
    "Error('IllegalArgumentException');this.unmapped=x;return this;} "
    "replacement():any{return "
    "this.writing?this.repl.slice():this.repl;}replaceWith(x:any):any{if(x===null||!x."
    "length||x.length>(this.writing?this.maxBytesPerChar():this.maxCharsPerByte()))"
    "throw new "
    "Error('IllegalArgumentException');this.repl=this.writing?x.slice():x;return "
    "this;} "
    "reset():any{this.state=0;return this;}averageBytesPerChar():number{return "
    "this.cs.mode===8?1.1:this.cs.mode>=16?2:1;}maxBytesPerChar():number{return "
    "this.cs.mode===8?3:this.cs.mode===16?4:this.cs.mode>16?2:1;}averageCharsPerByte():"
    "number{return this.cs.mode>=16?0.5:1;}maxCharsPerByte():number{return 1;} "
    "canEncode(v:any):boolean{const s=typeof "
    "v==='number'?String.fromCharCode(v):v.toString();for(let "
    "i=0;i<s.length;i++){const "
    "cp=$javaPoint(s,i,s.length);if(cp>=55296&&cp<57344||this.cs.mode===1&&cp>255||"
    "this.cs.mode===7&&cp>127)return false;if(cp>=65536)i++;}return true;}} ";
