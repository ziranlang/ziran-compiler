/* UTF-16 cursor limits and field/parse positions follow java.text's half-open ranges.
 */
static const char *text_format_type(const char *owner) {
  if (!strcmp(owner, "java.time.format.DateTimeFormatterBuilder")) {
    return "$TimeBuilder";
  }
  if (!strcmp(owner, "java.time.format.DateTimeFormatter")) {
    return "$TimePrinter";
  }
  if (!strcmp(owner, "java.time.format.DecimalStyle")) {
    return "$Digits";
  }
  if (!strcmp(owner, "java.time.format.DateTimeParseException") ||
      !strcmp(owner, "java.text.ParseException")) {
    return "$ParseFailure";
  }
  if (strncmp(owner, "java.text.", 10)) {
    return NULL;
  }
  const char *name = owner + 10;
  if (!strcmp(name, "Annotation")) {
    return "$TextAnnotation";
  }
  if (!strcmp(name, "AttributedString")) {
    return "$AttributedText";
  }
  if (!strcmp(name, "AttributedCharacterIterator")) {
    return "$AttributedCursor";
  }
  if (!strcmp(name, "ChoiceFormat")) {
    return "$Choice";
  }
  if (!strcmp(name, "MessageFormat")) {
    return "$Message";
  }
  if (!strcmp(name, "Format")) {
    return "any";
  }
  if (!strcmp(name, "DateFormat") || !strcmp(name, "SimpleDateFormat")) {
    return "$DatePrinter";
  }
  if (!strcmp(name, "DateFormatSymbols")) {
    return "$DateSymbols";
  }

  if (!strcmp(name, "CharacterIterator") || !strcmp(name, "StringCharacterIterator")) {
    return "$StringCursor";
  }
  if (!strcmp(name, "FieldPosition")) {
    return "$FieldPos";
  }
  if (!strcmp(name, "ParsePosition")) {
    return "$ParsePos";
  }
  if (!strcmp(name, "NumberFormat") || !strcmp(name, "DecimalFormat")) {
    return "$Decimal";
  }
  if (!strcmp(name, "DecimalFormatSymbols")) {
    return "$NumberSymbols";
  }
  return NULL;
}

static int argument_list(Java *j, const char *first);

#include "time_format.h"
#include "message_format.h"
#include "date_format.h"

static const char *text_format_call(Java *j) {
  /* sdk_constructor emits the call. Request only the matching dependencies. */
  Lexer constructor = j->l;
  if (token_take(&constructor, "new") && constructor.token.kind == TOK_NAME) {
    Name *import = lookup(j->declared_types, constructor.token.text);
    Lexer kind = constructor;
    if ((import && import->type &&
         (!strncmp(import->type, "java.time.format.", 17) ||
          !strcmp(import->type, "java.text.ParseException"))) ||
        (!import && token_take(&kind, "java") && token_take(&kind, ".") &&
         ((token_take(&kind, "time") && token_take(&kind, ".") &&
           token_is(&kind, "format")) ||
          (token_take(&kind, "text") && token_take(&kind, ".") &&
           token_is(&kind, "ParseException"))))) {
      enable_time_format(j);
    }
    const char *name = NULL;
    if (import && import->type && !strncmp(import->type, "java.text.", 10)) {
      name = import->type + 10;
    } else if (!import && token_take(&constructor, "java") &&
               token_take(&constructor, ".") && token_take(&constructor, "text") &&
               token_take(&constructor, ".") && constructor.token.kind == TOK_NAME) {
      name = constructor.token.text;
    }
    if (name) {
      if (!strcmp(name, "MessageFormat") || !strcmp(name, "ChoiceFormat")) {
        enable_message_format(j);
      }
      if (!strcmp(name, "SimpleDateFormat") || !strcmp(name, "DateFormatSymbols")) {
        j->calendar |= 6;
      }
    }
    return NULL;
  }
  const char *time = time_format_call(j);
  if (time) {
    return time;
  }
  const char *message = message_format_call(j);
  if (message) {
    return message;
  }
  const char *date = date_format_call(j);
  if (date) {
    return date;
  }
  Lexer look;
  const char *owner = "java.text.DecimalFormatSymbols";
  const char *method = sdk_call(j, owner, &look);
  if (!method) {
    owner = "java.text.NumberFormat";
    method = sdk_call(j, owner, &look);
    if (!method ||
        (strcmp(method, "getInstance") && strcmp(method, "getNumberInstance") &&
         strcmp(method, "getIntegerInstance") && strcmp(method, "getPercentInstance") &&
         strcmp(method, "getCurrencyInstance"))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->text_format = 1;
    write_word(j, "$numberInstance");
    argument_list(j, format(j, "'%s'", method));
    return owner;
  }
  if (strcmp(method, "getInstance")) {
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
#include "attributed_text.h"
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
    "} "
    "class $Decimal { "
    "sym:any;minI=1;maxI=2147483647;minF=0;maxF=3;group=3;grouping=true;integer=false;"
    "always=false;scale=1;pre='';post='';neg='-';end=''; "
    "constructor(pattern:string='#,##0.###',symbols:any=new "
    "$NumberSymbols()){this.sym=symbols.clone();this.applyPattern(pattern);} "
    /* NumberFormat hashes the bounded integer digit count and its legacy
     * fraction byte. DecimalFormat contributes the positive prefix. */
    "hashCode():number{let h=0;for(let "
    "i=0;i<this.pre.length;i++)h=(31*h+this.pre.charCodeAt(i))|0;return "
    "((Math.min(309,this.maxI)*37+3)*37+h)|0;} "
    "getDecimalFormatSymbols(){return "
    "this.sym.clone();}setDecimalFormatSymbols(v:any){this.sym=v.clone();} "
    "getGroupingSize(){return "
    "this.group;}setGroupingSize(n:number){if(n<0||n>127)throw new "
    "Error('IllegalArgumentException');this.group=n;} "
    "isGroupingUsed(){return "
    "this.grouping;}setGroupingUsed(b:boolean){this.grouping=b;} "
    "isParseIntegerOnly(){return "
    "this.integer;}setParseIntegerOnly(b:boolean){this.integer=b;} "
    "isDecimalSeparatorAlwaysShown(){return "
    "this.always;}setDecimalSeparatorAlwaysShown(b:boolean){this.always=b;} "
    "getMultiplier(){return this.scale;}setMultiplier(n:number){this.scale=n;} "
    "getPositivePrefix(){return this.pre;}setPositivePrefix(s:string){this.pre=s;} "
    "getPositiveSuffix(){return this.post;}setPositiveSuffix(s:string){this.post=s;} "
    "getNegativePrefix(){return this.neg;}setNegativePrefix(s:string){this.neg=s;} "
    "getNegativeSuffix(){return this.end;}setNegativeSuffix(s:string){this.end=s;} "
    "getMinimumIntegerDigits(){return "
    "this.minI;}setMinimumIntegerDigits(n:number){this.minI=Math.max(0,n);this.maxI="
    "Math.max(this.minI,this.maxI);} "
    "getMaximumIntegerDigits(){return "
    "this.maxI;}setMaximumIntegerDigits(n:number){this.maxI=Math.max(0,n);this.minI="
    "Math.min(this.maxI,this.minI);} "
    "getMinimumFractionDigits(){return "
    "this.minF;}setMinimumFractionDigits(n:number){this.minF=Math.max(0,n);this.maxF="
    "Math.max(this.minF,this.maxF);} "
    "getMaximumFractionDigits(){return "
    "this.maxF;}setMaximumFractionDigits(n:number){this.maxF=Math.max(0,n);this.minF="
    "Math.min(this.maxF,this.minF);} "
    "affix(s:string):string{let out='',quote=false;for(let i=0;i<s.length;i++){const "
    "c=s.charAt(i);if(c===\"'\"){if(s.charAt(i+1)===\"'\"){out+=c;i++;}else "
    "quote=!quote;}else if(quote)out+=c;else "
    "if(c==='¤'){if(s.charAt(i+1)==='¤'){out+=this.sym.getInternationalCurrencySymbol()"
    ";i++;}else out+=this.sym.getCurrencySymbol();}else "
    "if(c==='%'||c==='‰'){this.scale=c==='%'?100:1000;out+=String.fromCharCode(c==='%'?"
    "this.sym.getPercent():this.sym.getPerMill());}else out+=c;}if(quote)throw new "
    "Error('IllegalArgumentException');return out;} "
    "applyPattern(pattern:string){let "
    "start=-1,stop=-1,quote=false;this.scale=1;for(let "
    "i=0;i<=pattern.length;i++){const "
    "c=pattern.charAt(i);if(!quote&&(c===';'||i===pattern.length)){if(start<0)throw "
    "new Error('IllegalArgumentException');const "
    "left=this.affix(pattern.substring(0,start)),right=this.affix(pattern.substring("
    "stop,i));if(!this.readDigits(pattern.substring(start,stop)))throw new "
    "Error('IllegalArgumentException');this.pre=left;this.post=right;this.neg='-'+left;"
    "this.end=right;if(i+1<pattern.length){const n=pattern.substring(i+1);let "
    "a=0;while(a<n.length&&n.charAt(a)!=='#'&&n.charAt(a)!=='0')a++;let "
    "b=a;while(b<n.length&&'0#.,'.indexOf(n.charAt(b))>=0)b++;this.neg=this.affix(n."
    "substring(0,a));this.end=this.affix(n.substring(b));}return;}if(c===\"'\")quote=!"
    "quote;else if(!quote&&'0#.,'.indexOf(c)>=0){if(start<0)start=i;stop=i+1;}}throw "
    "new Error('IllegalArgumentException');} "
    "readDigits(s:string):boolean{const a=s.split('.');if(a.length>2)return "
    "false;const "
    "digits=a[0],comma=digits.lastIndexOf(',');this.grouping=comma>=0;this.group=comma<"
    "0?0:digits.length-comma-1;if(comma>=0&&!this.group)return "
    "false;this.minI=0;this.maxI=2147483647;for(let i=0;i<digits.length;i++){const "
    "c=digits.charAt(i);if(c==='0')this.minI++;else "
    "if(c!==','&&(c!=='#'||this.minI))return "
    "false;}this.minF=0;this.maxF=a.length===1?0:a[1].length;this.always=a.length>1&&(!"
    "digits.length||this.maxF===0);for(let "
    "i=0;i<this.maxF;i++){if(a[1].charAt(i)==='0'&&i===this.minF)this.minF++;else "
    "if(a[1].charAt(i)!=='#')return "
    "false;}if(!this.minI&&!this.minF&&a.length>1){if(digits.length)this.minI=1;else "
    "this.minF=1;}return true;} "
    "local(s:string,rev:boolean):string{let out='',quote=false;const "
    "dot=String.fromCharCode(this.sym.getDecimalSeparator()),comma=String.fromCharCode("
    "this.sym.getGroupingSeparator());for(let i=0;i<s.length;i++){const "
    "c=s.charAt(i);if(c===\"'\")quote=!quote;out+=quote?c:c===(rev?dot:'.')?(rev?'.':"
    "dot):c===(rev?comma:',')?(rev?',':comma):c;}return out;} "
    "applyLocalizedPattern(s:string){this.applyPattern(this.local(s,true));}"
    "toLocalizedPattern(){return this.local(this.toPattern(),false);} "
    "toPattern():string{const g=this.grouping?this.group:0;let s='';for(let "
    "i=Math.max(this.minI,g)+1;i>0;i--){if(g&&i===g)s+=',';s+=i>this.minI?'#':'0';}if("
    "this.always||this.maxF)s+='.';s+='0'.repeat(this.minF)+'#'.repeat(this.maxF-this."
    "minF);return "
    "this.pre+s+this.post+(this.neg==='-'+this.pre&&this.end===this.post?'':';'+this."
    "neg+s+this.end);} "
    "clone(){const n=new "
    "$Decimal('#',this.sym);n.minI=this.minI;n.maxI=this.maxI;n.minF=this.minF;n.maxF="
    "this.maxF;n.group=this.group;n.grouping=this.grouping;n.integer=this.integer;n."
    "always=this.always;n.scale=this.scale;n.pre=this.pre;n.post=this.post;n.neg=this."
    "neg;n.end=this.end;return n;} "
    "equals(o:any){return o instanceof "
    "$Decimal&&this.sym.equals(o.sym)&&this.minI===o.minI&&this.maxI===o.maxI&&this."
    "minF===o.minF&&this.maxF===o.maxF&&this.group===o.group&&this.grouping===o."
    "grouping&&this.integer===o.integer&&this.always===o.always&&this.scale===o.scale&&"
    "this.pre===o.pre&&this.post===o.post&&this.neg===o.neg&&this.end===o.end;} "
    "format(value:any,buf:any=null,pos:any=null):any{const v=(typeof "
    "value==='number'?value:value.doubleValue())*this.scale,negative=v<0||(v===0&&1/"
    "v<0);let left=negative?this.neg:this.pre,right=negative?this.end:this.post;let "
    "whole='',frac='';const "
    "sep=String.fromCharCode(this.sym.getDecimalSeparator());if(v!==v){left=right='';"
    "whole=this.sym.getNaN();}else "
    "if(Math.abs(v)===Infinity)whole=this.sym.getInfinity();else{ "
    "const str=String(Math.abs(v)).split('e'),parts=str[0].split('.');let "
    "digits=parts.join('');let "
    "point=parts[0].length+(str.length>1?Number(str[1]):0);if(point<0){digits='0'."
    "repeat(-point)+digits;point=0;}if(point>digits.length)digits+='0'.repeat(point-"
    "digits.length); "
    "const cut=point+this.maxF;if(cut<digits.length){const "
    "next=digits.charAt(cut);const "
    "up=next>'5'||(next==='5'&&(Number(digits.substring(cut+1))>0||(cut>0&&Number("
    "digits.charAt(cut-1))%2===1)));digits=digits.substring(0,cut);if(up){let "
    "i=cut-1;while(i>=0&&digits.charAt(i)==='9')i--;if(i<0){digits='1'+'0'.repeat(cut);"
    "point++;}else "
    "digits=digits.substring(0,i)+String(Number(digits.charAt(i))+1)+'0'.repeat(cut-i-"
    "1);}} "
    "let "
    "a=digits.substring(0,point);frac=digits.substring(point);while(frac.length>this."
    "minF&&frac.endsWith('0'))frac=frac.substring(0,frac.length-1);if(frac.length<this."
    "minF)frac+='0'.repeat(this.minF-frac.length);if(a==='0'&&this.minI===0&&frac."
    "length)a='';if(a.length>this.maxI)a=a.substring(a.length-this.maxI);if(a.length<"
    "this.minI)a='0'.repeat(this.minI-a.length)+a;if(!a.length&&!frac.length)a='0';"
    "const zero=this.sym.getZeroDigit();for(let "
    "i=0;i<a.length;i++){if(i&&this.grouping&&this.group&&(a.length-i)%this.group===0)"
    "whole+=String.fromCharCode(this.sym.getGroupingSeparator());whole+=String."
    "fromCharCode(zero+Number(a.charAt(i)));}if(zero!==48){let s='';for(let "
    "i=0;i<frac.length;i++)s+=String.fromCharCode(zero+Number(frac.charAt(i)));frac=s;}"
    "} "
    "const dot=(frac.length||this.always)&&Math.abs(v)<Infinity?sep:'';const "
    "result=left+whole+dot+frac+right;if(buf===null)return result;if(pos!==null){const "
    "base=buf.length()+left.length;const field=pos.getField();const "
    "start=field===0?base:field===1?base+whole.length+dot.length:0;pos.setBeginIndex("
    "start);pos.setEndIndex(start+(field===0?whole.length:field===1?frac.length:0));}"
    "return buf.append(result);} "
    "parseObject(s:string,p:any){return this.parse(s,p);} "
    "parse(s:string,p:any=null):any{let i=p===null?0:p.getIndex();const "
    "neg=s.startsWith(this.neg,i)&&(!s.startsWith(this.pre,i)||this.neg.length>this."
    "pre.length);let "
    "valid=neg||s.startsWith(this.pre,i);if(valid)i+=(neg?this.neg:this.pre).length;"
    "let digits='',dot=false,seen=false;const "
    "zero=this.sym.getZeroDigit();while(valid&&i<s.length){const "
    "c=s.charCodeAt(i);if(c>=zero&&c<zero+10){digits+=String(c-zero);seen=true;}else "
    "if(!dot&&!this.integer&&c===this.sym.getDecimalSeparator()){digits+='.';dot=true;}"
    "else "
    "if(!dot&&this.grouping&&c===this.sym.getGroupingSeparator()&&i+1<s.length&&s."
    "charCodeAt(i+1)>=zero&&s.charCodeAt(i+1)<zero+10){i++;continue;}else "
    "break;i++;}const "
    "tail=neg?this.end:this.post;if(!seen||!s.startsWith(tail,i)){if(p===null)throw "
    "new Error('ParseException');p.setErrorIndex(i);return "
    "null;}if(p!==null)p.setIndex(i+tail.length);return "
    "(neg?-1:1)*Number(digits)/this.scale;} "
    "} "
    "function $numberInstance(method:string,locale:any=null):$Decimal{const "
    "symbols=new $NumberSymbols(locale);const "
    "lang=locale===null?'en':locale.getLanguage();const "
    "after=lang==='fr'||lang==='de'||lang==='it';let "
    "pattern='#,##0.###';if(method==='getIntegerInstance')pattern='#,##0';if(method==='"
    "getPercentInstance')pattern=after&&lang!=='it'?'#,##0 %':'#,##0%';if(method==='"
    "getCurrencyInstance')pattern=after?'#,##0.00 ¤':symbols."
    "getInternationalCurrencySymbol()==='JPY'?'¤#,##0':'¤#,##0.00';const result=new "
    "$Decimal(pattern,symbols);result.setParseIntegerOnly(method==='getIntegerInstance'"
    ");return result;} ";
