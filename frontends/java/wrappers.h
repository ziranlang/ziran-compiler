/* Keep Java primitive wrapper identity separate from JavaScript's Number
 * coercion. Only resolve known java.lang calls when no source name shadows it. */
static const char *wrapper_call(Java *j) {
  Lexer look = j->l;
  int make = token_take(&look, "new");
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  int qualified = token_take(&look, "java");
  if (qualified && (!token_take(&look, ".") || !token_take(&look, "lang") ||
                    !token_take(&look, ".") || lookup(j->locals, "java"))) {
    return NULL;
  }
  const char *name = look.token.text;
  static const char *types[] = {"Integer", "Long",   "Byte",      "Short", "Boolean",
                                "Float",   "Double", "Character", NULL};
  int i = 0;
  while (types[i] && strcmp(name, types[i])) {
    i++;
  }
  if (!types[i]) {
    return NULL;
  }
  if (!qualified) {
    Name *t = lookup(j->declared_types, name);
    if (lookup(j->locals, name) || lookup(j->members, name) ||
        (t && (!t->type || strcmp(t->type, format(j, "java.lang.%s", name))))) {
      return NULL;
    }
  }
  lex_next(&look);
  const char *op = "new";
  if (!make) {
    if (!token_take(&look, ".") || look.token.kind != TOK_NAME) {
      return NULL;
    }
    op = look.token.text;
    lex_next(&look);
    static const char *ops[] = {"compare",
                                "compareUnsigned",
                                "decode",
                                "divideUnsigned",
                                "remainderUnsigned",
                                "compress",
                                "expand",
                                "bitCount",
                                "numberOfLeadingZeros",
                                "numberOfTrailingZeros",
                                "signum",
                                "reverse",
                                "reverseBytes",
                                "rotateLeft",
                                "rotateRight",
                                "highestOneBit",
                                "lowestOneBit",
                                "sum",
                                "max",
                                "min",
                                "parseInt",
                                "parseLong",
                                "parseByte",
                                "parseShort",
                                "parseBoolean",
                                "parseUnsignedInt",
                                "parseUnsignedLong",
                                "parseFloat",
                                "parseDouble",
                                "isNaN",
                                "isFinite",
                                "isInfinite",
                                "valueOf",
                                "toString",
                                "toBinaryString",
                                "toOctalString",
                                "toHexString",
                                "toUnsignedString",
                                "toUnsignedInt",
                                "toUnsignedLong",
                                "logicalAnd",
                                "logicalOr",
                                "logicalXor",
                                "hashCode",
                                NULL};
    int k = 0;
    while (ops[k] && strcmp(op, ops[k])) {
      k++;
    }
    if (!ops[k]) {
      return NULL;
    }
  }
  if (!token_is(&look, "(")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->wrappers = j->builders = j->math_calls = 1;
  j->numeric |= 3;
  write_word(j, "$wrapper");
  argument_list(j, format(j, "'%s','%s'", name, op));
  if (make || !strcmp(op, "valueOf") || !strcmp(op, "decode")) {
    return "$PrimitiveBox";
  }
  if (strstr(op, "String")) {
    return "String";
  }
  if (i == 4 && strcmp(op, "compare") && strcmp(op, "hashCode")) {
    return "boolean";
  }
  if (!strncmp(op, "is", 2)) {
    return "boolean";
  }
  if ((i == 5 || i == 6) && strcmp(op, "compare") && strcmp(op, "hashCode")) {
    return i == 5 ? "float" : "double";
  }
  return i == 1 || !strcmp(op, "toUnsignedLong") ? "number" : "int";
}

static const char box_values[] =
    "function "
    "$boxCompare(t:string,a:any,b:any):number{if(t==='Byte'||t==='Short'||t==='"
    "Character')return a-b;if(a===b){if(a===0&&1/a!==1/b)return 1/a<0?-1:1;return "
    "0;}if(a!==a)return b!==b?0:1;if(b!==b)return -1;return a<b?-1:1;} "
    /* Health Connect unit and goal hashes use the same IEEE words as the
     * boxed primitives. Read them directly without reconstructing a mantissa
     * or passing a 64-bit bit pattern through a JavaScript number. */
    "let $hashBits:DataView|null=null; "
    "function $boxHash(t:string,v:any):number{if(t==='Boolean')return "
    "v?1231:1237;if(t==='Long')return "
    "(v|0)^((v-(v>>>0))/4294967296);if(t==='Float'||t==='Double'){ "
    "const single=t==='Float';if(v!==v)return single?0x7fc00000:0x7ff80000;"
    "if($hashBits===null)$hashBits=new DataView(new ArrayBuffer(8));"
    "const bits=$hashBits;"
    "if(single){bits.setFloat32(0,v);return bits.getInt32(0);}"
    "bits.setFloat64(0,v);return bits.getInt32(0)^bits.getInt32(4);} "
    "return v|0;} ";

static const char wrapper_support[] =
    "function $boxWidth(t:string):number{return "
    "t==='Byte'?8:t==='Short'||t==='Character'?16:t==='Long'?64:32;} "
    "function "
    "$boxInt(s:string,radix:number,width:number,unsigned:boolean,decode:boolean):"
    "number{ "
    "let i=0;const "
    "neg=s.charAt(0)==='-';if(neg||s.charAt(0)==='+')i++;if(decode){if(s.charAt(i)==='#"
    "'){radix=16;i++;}else "
    "if(s.charAt(i)==='0'&&i+1<s.length){i++;radix=8;if(s.charAt(i)==='x'||s.charAt(i)="
    "=='X'){radix=16;i++;}}} "
    "if(i===s.length||radix<2||radix>36||neg&&unsigned)throw new "
    "Error('NumberFormatException');const "
    "limit=width===64?9007199254740991:unsigned?4294967295:width===32?2147483648:width="
    "==16?32768:128; "
    "let n=0;for(;i<s.length;i++){const x=s.charCodeAt(i);const "
    "d=x>=48&&x<=57?x-48:x>=65&&x<=90?x-55:x>=97&&x<=122?x-87:-1;if(d<0||d>=radix)"
    "throw new "
    "Error('NumberFormatException');n=n*radix+d;if(n>limit||(!unsigned&&!neg&&width!=="
    "64&&n===limit))throw new Error('NumberFormatException');}if(neg)n=-n;return "
    "width===32?n|0:n;} "
    "function "
    "$boxDigits(n:number,base:number,unsigned:boolean,width:number):string{if(base<2||"
    "base>36)base=10;const negative=n<0&&!unsigned;if(negative)n=-n;let "
    "hi=0;if(unsigned&&n<0){hi=width===64?4294967295+((n-(n>>>0))/"
    "4294967296)+1:0;n=n>>>0;}let out='';do{const rem=hi%base;hi=(hi-rem)/base;const "
    "both=rem*4294967296+n;const "
    "digit=both%base;out='0123456789abcdefghijklmnopqrstuvwxyz'.charAt(digit)+out;n=("
    "both-digit)/base;}while(hi>0||n>0);return negative?'-'+out:out;} "
    "function "
    "$boxString(t:string,v:any):string{if(t==='Character'){if(v<0||v>1114111)throw new "
    "Error('IllegalArgumentException');if(v<65536)return String.fromCharCode(v);return "
    "String.fromCharCode(55296+((v-65536)>>10),56320+(v&1023));}if(t==='Double'||t==='"
    "Float')return $builderDecimal(v);return String(v);} "
    "class $PrimitiveBox{ "
    "t:string;v:any;constructor(t:string,v:any){this.t=t;this.v=v;} "
    "intValue():number{return "
    "this.t==='Float'||this.t==='Double'?$javaI32(this.v):this.v|0;} "
    "byteValue():number{return this.intValue()<<24>>24;}shortValue():number{return "
    "this.intValue()<<16>>16;} "
    "charValue():number{return this.v;}booleanValue():boolean{return this.v;} "
    "longValue():number{return this.v-this.v%1;}floatValue():number{return "
    "$javaF32(this.v);}doubleValue():number{return this.v;} "
    "compareTo(other:any):number{if(other===null)throw new "
    "Error('NullPointerException');return $boxCompare(this.t,this.v,other.v);} "
    "equals(other:any):boolean{return other instanceof "
    "$PrimitiveBox&&this.t===other.t&&this.compareTo(other)===0;} "
    "toString():string{return $boxString(this.t,this.v);}hashCode():number{return "
    "$boxHash(this.t,this.v);} "
    "isNaN():boolean{return this.v!==this.v;}isInfinite():boolean{return "
    "this.v!==0&&1/this.v===0;}} "
    "function $bitOp(op:string,v:number,arg:number,width:number):number{ "
    "const bits:number[]=[];const high=(v-(v>>>0))/4294967296;for(let "
    "i=0;i<width;i++)bits.push(i<32?(v>>>i)&1:(high>>>(i-32))&1); "
    "let count=0;let first=-1;let last=-1;for(let "
    "i=0;i<width;i++)if(bits[i]){count++;if(first===-1)first=i;last=i;} "
    "if(op==='bitCount')return count;if(op==='numberOfLeadingZeros')return "
    "width-1-last;if(op==='numberOfTrailingZeros')return first<0?width:first; "
    "const distance=arg&(width-1);let out=0;let cursor=0;const "
    "output:number[]=[];const upper=(arg-(arg>>>0))/4294967296; "
    "for(let i=0;i<width;i++){const mask=i<32?(arg>>>i)&1:(upper>>>(i-32))&1; "
    "if(op==='compress'){if(mask)output[cursor++]=bits[i];}else "
    "if(op==='expand')output[i]=mask?bits[cursor++]:0; "
    "else if(op==='highestOneBit')output[i]=i===last?1:0;else "
    "if(op==='lowestOneBit')output[i]=i===first?1:0; "
    "else{const "
    "j=op==='reverse'?width-1-i:op==='reverseBytes'?width-8-(i&~7)+(i&7):op==='"
    "rotateLeft'?(i+width-distance)%width:(i+distance)%width;output[i]=bits[j];}} "
    "for(let i=width-1;i>=0;i--)out=out*2+(output[i]?(i===width-1?-1:1):0);return "
    "out;} "
    "function $wrapper(t:string,op:string,...args:any[]):any{ "
    "const x=args[0];const y=args[1];const width=$boxWidth(t);const "
    "floating=t==='Float'||t==='Double';const truth=t==='Boolean'; "
    "if(op==='new'||op==='decode'||op==='valueOf'||op.startsWith('parse')){ "
    "let v=x;if(truth)v=typeof x==='string'?x.toLowerCase()==='true':x===true; "
    "else if(floating){v=Number(x);if(v!==v&&x!=='NaN'&&typeof x==='string')throw new "
    "Error('NumberFormatException');if(t==='Float')v=$javaF32(v);} "
    "else if(typeof x==='string'){const range=args.length===4;const "
    "s=range?x.substring(y,args[2]):x;v=$boxInt(s,range?args[3]:args.length===2?y:10,"
    "width,op.startsWith('parseUnsigned'),op==='decode');} "
    "if(op.startsWith('parse'))return v;return new $PrimitiveBox(t,v);} "
    "if(op==='compare')return $boxCompare(t,x,y);if(op==='hashCode')return "
    "$boxHash(t,x); "
    "if(op==='toString'&&args.length===1)return "
    "$boxString(t,x);if(op==='logicalAnd')return x&&y;if(op==='logicalOr')return "
    "x||y;if(op==='logicalXor')return x!==y; "
    "if(op==='isNaN')return x!==x;if(op==='isInfinite')return "
    "x!==0&&1/x===0;if(op==='isFinite')return x===x&&(x===0||1/x!==0); "
    "if(op==='signum')return x===0?0:x<0?-1:1; "
    "if(op==='max'||op==='min'||op==='sum'){if(x!==x||y!==y)return x+y;const "
    "n=op==='sum'?x+y:($boxCompare(t,x,y)>0)===(op==='max')?x:y;return "
    "t==='Float'?$javaF32(n):t==='Integer'?n|0:n;} "
    "if(op.endsWith('String'))return "
    "$boxDigits(x,op==='toHexString'?16:op==='toBinaryString'?2:op==='toOctalString'?8:"
    "args.length===2?y:10,op!=='toString',width); "
    "const mask=width===8?255:65535;const a=width<32?x&mask:width===32?x>>>0:x;const "
    "b=width<32?y&mask:width===32?y>>>0:y; "
    "if(op==='toUnsignedInt'||op==='toUnsignedLong')return "
    "a;if(op==='compareUnsigned')return "
    "width===64&&(a<0)!==(b<0)?a<0?1:-1:$boxCompare(t,a,b); "
    "if(op==='divideUnsigned'||op==='remainderUnsigned'){if(b===0)throw new "
    "Error('ArithmeticException');const r=a%b;const "
    "q=op==='divideUnsigned'?(a-r)/b:r;return width===32?q|0:q;} "
    "const result=$bitOp(op,x,args.length>1?y:0,width);return "
    "t==='Character'?result&65535:result;} ";
