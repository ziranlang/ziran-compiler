/* Stateful java.util text consumers. Matcher offsets and scanner positions use UTF-16
 * units. */
static const char *scan_type(const char *owner) {
  if (!strcmp(owner, "java.util.StringJoiner")) {
    return "$StringJoiner";
  }
  if (!strcmp(owner, "java.util.StringTokenizer")) {
    return "$Tokens";
  }
  if (!strcmp(owner, "java.util.regex.Pattern")) {
    return "$Pattern";
  }
  if (!strcmp(owner, "java.util.regex.Matcher") ||
      !strcmp(owner, "java.util.regex.MatchResult")) {
    return "$Matcher";
  }
  return NULL;
}

static const char *scan_call(Java *j) {
  if (j->l.token.kind != TOK_NAME || (strcmp(j->l.token.text, "java") &&
                                      !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer l;
  const char *owner = "java.util.regex.Pattern", *m = sdk_call(j, owner, &l);
  const char *fn = NULL;
  if (m) {
    if (!strcmp(m, "compile")) {
      fn = "new $Pattern";
    } else if (!strcmp(m, "matches")) {
      fn = "$rxMatches";
    } else if (!strcmp(m, "quote")) {
      fn = "$rxQuote";
    }
  } else {
    m = sdk_call(j, "java.util.regex.Matcher", &l);
    if (m && !strcmp(m, "quoteReplacement")) {
      fn = "$rxReplacement";
    }
  }
  if (!fn) {
    return NULL;
  }
  while (j->l.token.start < l.token.start) {
    next(j);
  }
  j->scan = 1;
  write_word(j, fn);
  arguments(j);
  return !strcmp(m, "compile") ? owner : !strcmp(m, "matches") ? "boolean" : "String";
}

static const char scan_support[] =
    "class $StringJoiner { "
    "parts:string[]=[];d:string;p:string;s:string;empty:string; "
    "constructor(d:string,p:string='',s:string=''){if(d===null||p===null||s===null)"
    "throw new "
    "Error('NullPointerException');this.d=d;this.p=p;this.s=s;this.empty=p+s;} "
    "setEmptyValue(v:string){if(v===null)throw new "
    "Error('NullPointerException');this.empty=v;return this;} "
    "add(v:any){this.parts.push(String(v));return "
    "this;}merge(o:$StringJoiner){if(o.parts.length)this.add(o.parts.join(o.d));return "
    "this;} "
    "toString(){return "
    "this.parts.length?this.p+this.parts.join(this.d)+this.s:this.empty;}length(){"
    "return this.toString().length;}} "
    "class $Tokens { "
    "s:string;d:string;keep:boolean;pos=0; "
    "constructor(s:string,d:string=' "
    "\\t\\n\\r\\f',keep:boolean=false){if(s===null)throw new "
    "Error('NullPointerException');this.s=s;this.d=d;this.keep=keep;} "
    "width(i:number){return "
    "this.s.codePointAt(i)>65535?2:1;}isDelimiter(i:number){if(this.d===null)throw new "
    "Error('NullPointerException');return "
    "this.d.indexOf(this.s.substring(i,i+this.width(i)))>=0;} "
    "start(i:number){if(!this.keep)while(i<this.s.length&&this.isDelimiter(i))i+=this."
    "width(i);return i;} "
    "end(i:number){if(this.keep&&this.isDelimiter(i))return "
    "i+this.width(i);while(i<this.s.length&&!this.isDelimiter(i))i+=this.width(i);"
    "return i;} "
    "hasMoreTokens(){return "
    "this.start(this.pos)<this.s.length;}hasMoreElements(){return "
    "this.hasMoreTokens();} "
    "nextToken(d:string=this.d){this.d=d;const "
    "i=this.start(this.pos);if(i>=this.s.length)throw new "
    "Error('NoSuchElementException');this.pos=this.end(i);return "
    "this.s.substring(i,this.pos);}nextElement(){return this.nextToken();} "
    "countTokens(){let n=0;for(let "
    "i=this.start(this.pos);i<this.s.length;i=this.start(this.end(i)))n++;return n;}} "
    "function $rxLiteral(s:string):string{let out='';for(let i=0;i<s.length;i++){const "
    "c=s.charAt(i);if('\\\\^$.*+?()[]{}|'.indexOf(c)>=0)out+='\\\\';out+=c;}return "
    "out;} "
    "function $rxQuote(s:string){return "
    "'\\\\Q'+s.split('\\\\E').join('\\\\E\\\\\\\\E\\\\Q')+'\\\\E';} "
    "function $rxReplacement(s:string){return "
    "s.split('\\\\').join('\\\\\\\\').split('$').join('\\\\$');} "
    "class $Pattern { "
    "source:string;flagsValue:number;expr:string;opts:string;count=0;names=new "
    "Map<string,number>(); "
    "constructor(s:string,f:number=0){if(s===null)throw new "
    "Error('NullPointerException');this.source=s;this.flagsValue=f;this.opts=(f&2?'i':'"
    "')+(f&8?'m':'')+(f&32?'s':'');let "
    "out='',inSet=false;if(f&16)out=$rxLiteral(s);else for(let "
    "i=0;i<s.length;i++){const "
    "c=s.charAt(i);if(c==='\\\\'){if(s.charAt(i+1)==='Q'){const "
    "end=s.indexOf('\\\\E',i+2);out+=$rxLiteral(s.substring(i+2,end<0?s.length:end));i="
    "end<0?s.length:end+1;}else{out+=c+s.charAt(i+1);i++;}continue;}if(c==='[')inSet="
    "true;if(c===']')inSet=false;if(!inSet&&c==='('){if(s.charAt(i+1)!=='?')this.count+"
    "+;else "
    "if(s.substring(i+1,i+3)==='?<'&&s.charAt(i+3)!=='='&&s.charAt(i+3)!=='!'){const "
    "j=s.indexOf('>',i+3);if(j<0)throw new "
    "Error('PatternSyntaxException');this.names.set(s.substring(i+3,j),++this.count);i="
    "j;}}out+=c;}this.expr=out;new RegExp(out,this.opts);} "
    "pattern(){return this.source;}flags(){return this.flagsValue;}toString(){return "
    "this.source;}matcher(s:string){return new $Matcher(this,s);} "
    "split(s:string,limit:number=0){return "
    "this.parts(s,limit,false);}splitWithDelimiters(s:string,limit:number){return "
    "this.parts(s,limit,true);} "
    "parts(s:string,limit:number,keep:boolean){const m=this.matcher(s);let "
    "i=0,k=1;const "
    "a:string[]=[];while((limit<=0||k<limit)&&m.find()){if(m.end()===0)continue;a.push("
    "s.substring(i,m.start()));if(keep)a.push(m.group());i=m.end();k++;}if(!i)return "
    "[s];a.push(s.substring(i));if(!limit)while(a.length&&a[a.length-1]==='')a.pop();"
    "return a;}} "
    "function $rxMatches(p:string,s:string){return new "
    "$Pattern(p).matcher(s).matches();} "
    "class $Matcher { "
    "p:$Pattern;s:string;lo=0;hi:number;at=0;last=0;hit:any=null;index=-1;anchor=true;"
    "transparent=false; "
    "constructor(p:$Pattern,s:string){this.p=p;this.s=s;this.hi=s.length;} "
    "pattern(){return this.p;}usePattern(p:$Pattern){this.p=p;this.hit=null;return "
    "this;} "
    "reset(s:string=this.s){this.s=s;this.lo=this.at=this.last=0;this.hi=s.length;this."
    "hit=null;return this;} "
    "region(a:number,b:number){if(a<0||b<a||b>this.s.length)throw new "
    "Error('IndexOutOfBoundsException');this.reset();this.lo=this.at=a;this.hi=b;"
    "return this;}regionStart(){return this.lo;}regionEnd(){return this.hi;} "
    "hasAnchoringBounds(){return "
    "this.anchor;}useAnchoringBounds(v:boolean){this.anchor=v;return "
    "this;}hasTransparentBounds(){return "
    "this.transparent;}useTransparentBounds(v:boolean){this.transparent=v;return "
    "this;} "
    "run(i:number,mode:number){this.hit=null;if(i>this.hi)return false;const "
    "expr=mode===2?'^(?:'+this.p.expr+')$':mode===1?'^(?:'+this.p.expr+')':this.p.expr;"
    "const r=new RegExp(expr,this.p.opts+'g');const "
    "base=this.transparent||!this.anchor?0:this.lo;r.lastIndex=i-base;const "
    "m=r.exec(this.s.substring(base,this.transparent?this.s.length:this.hi));if(m==="
    "null||m.index+base+m[0].length>this.hi)return "
    "false;this.hit=m;this.index=base+m.index;this.at=this.index+m[0].length+(m[0]."
    "length?0:1);return true;} "
    "find(i:number=-1){if(i!==-1){if(i<0||i>this.s.length)throw new "
    "Error('IndexOutOfBoundsException');this.reset();this.at=i;}return "
    "this.run(this.at,0);}matches(){return this.run(this.lo,2);}lookingAt(){return "
    "this.run(this.lo,1);} "
    "hasMatch(){return this.hit!==null;}groupCount(){return "
    "this.p.count;}group(i:any=0):any{if(this.hit===null)throw new "
    "Error('IllegalStateException');const n=typeof "
    "i==='string'?this.p.names.get(i):i;if(n===undefined||n<0||n>this.p.count)throw "
    "new Error('IndexOutOfBoundsException');return "
    "this.hit[n]===undefined?null:this.hit[n];} "
    "start(){this.group();return this.index;}end(){return "
    "this.index+this.group().length;} "
    "toMatchResult(){const m=new "
    "$Matcher(this.p,this.s);m.index=this.index;m.hit=this.hit;return m;} "
    "expand(s:string):string{let out='';for(let i=0;i<s.length;i++){const "
    "c=s.charAt(i);if(c==='\\\\'){if(++i>=s.length)throw new "
    "Error('IllegalArgumentException');out+=s.charAt(i);}else if(c==='$'){let "
    "k:any;if(s.charAt(i+1)==='{'){const j=s.indexOf('}',i+2);if(j<0)throw new "
    "Error('IllegalArgumentException');k=s.substring(i+2,j);i=j;}else{k=Number(s."
    "charAt(++i));if(!(k>=0&&k<=9)||i>=s.length)throw new "
    "Error('IllegalArgumentException');while(i+1<s.length&&s.charAt(i+1)>='0'&&s."
    "charAt(i+1)<='9'&&k*10+Number(s.charAt(i+1))<=this.p.count)k=k*10+Number(s.charAt("
    "++i));}out+=this.group(k)||'';}else out+=c;}return out;} "
    "appendReplacement(b:any,v:string){b.append(this.s.substring(this.last,this.start()"
    ")+this.expand(v));this.last=this.end();return this;}appendTail(b:any){return "
    "b.append(this.s.substring(this.last));} "
    "replaceAll(v:string){return this.replace(v,false);}replaceFirst(v:string){return "
    "this.replace(v,true);}replace(v:string,once:boolean){this.reset();let "
    "out='';while(this.find()){out+=this.s.substring(this.last,this.start())+this."
    "expand(v);this.last=this.end();if(once)break;}return "
    "out+this.s.substring(this.last);}} ";
