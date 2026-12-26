/* UTF-16 cursor limits and field/parse positions follow java.text's half-open ranges.
 */
static const char *text_format_type(const char *owner) {
  if (strncmp(owner, "java.text.", 10)) {
    return NULL;
  }
  const char *name = owner + 10;
  if (!strcmp(name, "CharacterIterator") || !strcmp(name, "StringCharacterIterator")) {
    return "$StringCursor";
  }
  if (!strcmp(name, "FieldPosition")) {
    return "$FieldPos";
  }
  if (!strcmp(name, "ParsePosition")) {
    return "$ParsePos";
  }
  if (!strcmp(name, "DecimalFormatSymbols")) {
    return "$NumberSymbols";
  }
  return NULL;
}

static const char *text_format_call(Java *j) {
  Lexer look;
  const char *owner = "java.text.DecimalFormatSymbols";
  const char *method = sdk_call(j, owner, &look);
  if (!method || strcmp(method, "getInstance")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->text_format = 1;
  write_word(j, "new $NumberSymbols");
  arguments(j);
  return owner;
}

static const char text_format_support[] =
    "class $StringCursor { "
    "s:string;lo:number;hi:number;i:number; "
    "constructor(s:string,...a:number[]){this.s=s;this.lo=a.length===3?a[0]:0;this.hi="
    "a.length===3?a[1]:s.length;if(this.lo<0||this.lo>this.hi||this.hi>s.length)throw "
    "new "
    "Error('IllegalArgumentException');this.i=this.lo;this.setIndex(a.length?a[a."
    "length-1]:this.lo);} "
    "getBeginIndex(){return this.lo;}getEndIndex(){return this.hi;}getIndex(){return "
    "this.i;} "
    "current(){return "
    "this.i===this.hi?65535:this.s.charCodeAt(this.i);}first(){this.i=this.lo;return "
    "this.current();}last(){this.i=this.hi>this.lo?this.hi-1:this.lo;return "
    "this.current();} "
    "next(){if(this.i<this.hi)this.i++;return "
    "this.current();}previous(){if(this.i<=this.lo)return 65535;this.i--;return "
    "this.current();} "
    "setIndex(i:number){if(i<this.lo||i>this.hi)throw new "
    "Error('IllegalArgumentException');this.i=i;return this.current();} "
    "setText(s:string){if(s===null)throw new "
    "Error('NullPointerException');this.s=s;this.lo=this.i=0;this.hi=s.length;} "
    "clone(){return new "
    "$StringCursor(this.s,this.lo,this.hi,this.i);}equals(o:any){return o instanceof "
    "$StringCursor&&this.s===o.s&&this.i===o.i&&this.lo===o.lo&&this.hi===o.hi;} "
    "hashCode(){let h=0;for(let "
    "i=0;i<this.s.length;i++)h=(h*31+this.s.charCodeAt(i))|0;return "
    "h^this.i^this.lo^this.hi;}} "
    "class $ParsePos "
    "{i:number;error=-1;constructor(i:number){this.i=i;}getIndex(){return "
    "this.i;}getErrorIndex(){return "
    "this.error;}setIndex(i:number){this.i=i;}setErrorIndex(i:number){this.error=i;}"
    "hashCode(){return this.error<<16|this.i;}equals(o:any){return o instanceof "
    "$ParsePos&&o.i===this.i&&o.error===this.error;}toString(){return "
    "'java.text.ParsePosition[index='+this.i+',errorIndex='+this.error+']';}} "
    "class $FieldPos "
    "{n:number;attr:any;start=0;end=0;constructor(a:any,n:number=-1){this.attr=typeof "
    "a==='number'?null:a;this.n=typeof a==='number'?a:n;} "
    "getField(){return this.n;}getFieldAttribute(){return "
    "this.attr;}getBeginIndex(){return this.start;}getEndIndex(){return "
    "this.end;}setBeginIndex(i:number){this.start=i;}setEndIndex(i:number){this.end=i;}"
    " "
    "hashCode(){return this.n<<24|this.start<<16|this.end;}equals(o:any){return o "
    "instanceof "
    "$FieldPos&&o.attr===this.attr&&o.n===this.n&&o.start===this.start&&o.end===this."
    "end;}toString(){return "
    "'java.text.FieldPosition[field='+this.n+',attribute='+(this.attr===null?'null':"
    "this.attr.toString())+',beginIndex='+this.start+',endIndex='+this.end+']';}} "
    "class $NumberSymbols { "
    "locale:any;symbols:any[]=[48,44,46,8240,37,35,59,45,46,44,'∞','NaN','E','$','USD']"
    "; "
    "constructor(locale:any=null){this.locale=locale;const "
    "lang=locale===null?'en':locale.getLanguage();const "
    "country=locale===null?'US':locale.getCountry();const "
    "s=this.symbols;if(lang==='fr'||lang==='de'||lang==='it'){s[1]=s[9]=lang==='fr'?"
    "8239:46;s[2]=s[8]=44;}if(country==='FR'||country==='DE'||country==='IT'){s[13]='€'"
    ";s[14]='EUR';}else if(country==='GB'){s[13]='£';s[14]='GBP';}else "
    "if(country==='JP'){s[13]='￥';s[14]='JPY';}else "
    "if(country==='CA'){s[14]='CAD';if(lang==='fr')s[1]=s[9]=160;}else "
    "if(country===''){s[13]='¤';s[14]='XXX';}} "
    "clone(){const o=new "
    "$NumberSymbols(this.locale);o.symbols=this.symbols.slice();return "
    "o;}equals(o:any){if(!(o instanceof $NumberSymbols)||o.locale!==this.locale)return "
    "false;for(let "
    "i=0;i<this.symbols.length;i++)if(o.symbols[i]!==this.symbols[i])return "
    "false;return true;} "
    "getZeroDigit():any{return "
    "this.symbols[0];}setZeroDigit(v:any){this.symbols[0]=v;} "
    "getGroupingSeparator():any{return "
    "this.symbols[1];}setGroupingSeparator(v:any){this.symbols[1]=v;} "
    "getDecimalSeparator():any{return "
    "this.symbols[2];}setDecimalSeparator(v:any){this.symbols[2]=v;} "
    "getPerMill():any{return this.symbols[3];}setPerMill(v:any){this.symbols[3]=v;} "
    "getPercent():any{return this.symbols[4];}setPercent(v:any){this.symbols[4]=v;} "
    "getDigit():any{return this.symbols[5];}setDigit(v:any){this.symbols[5]=v;} "
    "getPatternSeparator():any{return "
    "this.symbols[6];}setPatternSeparator(v:any){this.symbols[6]=v;} "
    "getMinusSign():any{return "
    "this.symbols[7];}setMinusSign(v:any){this.symbols[7]=v;} "
    "getMonetaryDecimalSeparator():any{return "
    "this.symbols[8];}setMonetaryDecimalSeparator(v:any){this.symbols[8]=v;} "
    "getMonetaryGroupingSeparator():any{return "
    "this.symbols[9];}setMonetaryGroupingSeparator(v:any){this.symbols[9]=v;} "
    "getInfinity():any{return "
    "this.symbols[10];}setInfinity(v:any){this.symbols[10]=v;} "
    "getNaN():any{return this.symbols[11];}setNaN(v:any){this.symbols[11]=v;} "
    "getExponentSeparator():any{return "
    "this.symbols[12];}setExponentSeparator(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.symbols[12]=v;} "
    "getCurrencySymbol():any{return "
    "this.symbols[13];}setCurrencySymbol(v:any){this.symbols[13]=v;} "
    "getInternationalCurrencySymbol():any{return "
    "this.symbols[14];}setInternationalCurrencySymbol(v:any){this.symbols[14]=v;} "
    "} ";
