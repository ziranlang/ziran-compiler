/* android.util.Half has two distinct numeric inputs. A short is already a
 * binary16 encoding, while wider Java numbers must first round to float. */
static int half_owner(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strcmp(owner, "Half")) {
    Name *type = lookup(j->declared_types, owner);
    if (!type) {
      return lookup(j->imports, "android.util") != NULL;
    }
    owner = type->type;
  }
  return owner && !strcmp(owner, "android.util.Half");
}

static const char *half_type(Java *j) {
  j->half = j->builders = j->math_calls = 1;
  j->numeric |= 3;
  return "$Half";
}

static const struct {
  const char *name, *args, *result;
} half_statics[] = {{"valueOf", "V", "android.util.Half"},
                    {"parseHalf", "T", "short"},
                    {"intBitsToHalf", "I", "short"},
                    {"halfToShortBits", "S", "short"},
                    {"halfToIntBits", "S", "int"},
                    {"halfToRawIntBits", "S", "int"},
                    {"hashCode", "S", "int"},
                    {"getSign", "S", "int"},
                    {"getExponent", "S", "int"},
                    {"getSignificand", "S", "int"},
                    {"abs", "S", "short"},
                    {"copySign", "SS", "short"},
                    {"isNaN", "S", "boolean"},
                    {"isInfinite", "S", "boolean"},
                    {"isNormalized", "S", "boolean"},
                    {"round", "S", "short"},
                    {"ceil", "S", "short"},
                    {"floor", "S", "short"},
                    {"trunc", "S", "short"},
                    {"min", "SS", "short"},
                    {"max", "SS", "short"},
                    {"compare", "SS", "int"},
                    {"equals", "SS", "boolean"},
                    {"less", "SS", "boolean"},
                    {"greater", "SS", "boolean"},
                    {"lessEquals", "SS", "boolean"},
                    {"greaterEquals", "SS", "boolean"},
                    {"toHalf", "F", "short"},
                    {"toFloat", "S", "float"},
                    {"toString", "S", "String"},
                    {"toHexString", "S", "String"}};

static void half_arguments(Java *j, const char *args) {
  expect(j, "(");
  write_word(j, "(");
  for (const char *p = args; *p; p++) {
    if (p != args) {
      expect(j, ",");
      write_word(j, ",");
    }
    size_t start = j->length;
    int null = token_is(&j->l, "null");
    const char *arg = operation(j, 2);
    int bits = !strcmp(arg, "short") || !strcmp(arg, "byte");
    int number = integral(arg) || !strcmp(arg, "long") || !strcmp(arg, "float");
    int text = null || !strcmp(arg, "String") || !strcmp(arg, "java.lang.String");
    if (*p == 'V' || *p == 'C') {
      if (text) {
        wrap(j, start, "$half_parseHalf(", ")");
      } else if (!bits) {
        if (!number && (*p != 'C' || strcmp(arg, "double"))) {
          error(j, "invalid Half value");
        }
        wrap(j, start, "$half_toHalf(", ")");
      }
    } else if ((*p == 'S' && !bits) || (*p == 'I' && !integral(arg)) ||
               (*p == 'T' && !text) || (*p == 'F' && !number) ||
               (*p == 'H' && !null && !half_owner(j, arg))) {
      error(j, "invalid Half argument");
    }
  }
  expect(j, ")");
  write_word(j, ")");
}

static const char *half_static(Java *j, const char *name, Lexer look) {
  for (size_t i = 0; i < sizeof half_statics / sizeof *half_statics; i++) {
    if (strcmp(name, half_statics[i].name)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    half_type(j);
    write_word(j, !strcmp(name, "valueOf") ? "new $Half" : format(j, "$half_%s", name));
    half_arguments(j, half_statics[i].args);
    return half_statics[i].result;
  }
  return NULL;
}

static const char *half_member(Java *j, const char *name) {
  static const struct {
    const char *name, *args, *result;
  } methods[] = {{"halfValue", "", "short"},    {"byteValue", "", "byte"},
                 {"shortValue", "", "short"},   {"intValue", "", "int"},
                 {"longValue", "", "long"},     {"floatValue", "", "float"},
                 {"doubleValue", "", "double"}, {"compareTo", "H", "int"},
                 {"equals", "O", "boolean"},    {"isNaN", "", "boolean"},
                 {"hashCode", "", "int"},       {"toString", "", "String"}};

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(name, methods[i].name)) {
      continue;
    }
    write_word(j, format(j, "!.%s", name));
    half_arguments(j, methods[i].args);
    return methods[i].result;
  }
  return NULL;
}

/* Scratch storage never escapes a conversion. Round to binary32 before
 * narrowing, including when the source is a double or parsed text. */
static const char half_support[] =
    "const $halfView=new DataView(new ArrayBuffer(2));"
    "function $half_toFloat(h:number):number{$halfView.setInt16(0,h);return "
    "$halfView.getFloat16(0);}"
    "function "
    "$half_toHalf(f:number):number{$halfView.setFloat16(0,Math.fround(f));return "
    "$halfView.getInt16(0);}"
    "function $half_intBitsToHalf(h:number):number{return h<<16>>16;}"
    "function $half_abs(h:number):number{return h&32767;}"
    "function $half_copySign(h:number,s:number):number{return (h&32767)|(s&-32768);}"
    "function $half_getSign(h:number):number{return h<0?-1:1;}"
    "function $half_getExponent(h:number):number{return ((h>>10)&31)-15;}"
    "function $half_getSignificand(h:number):number{return h&1023;}"
    "function $half_isNaN(h:number):boolean{return (h&32767)>31744;}"
    "function $half_isInfinite(h:number):boolean{return (h&32767)===31744;}"
    "function $half_isNormalized(h:number):boolean{return "
    "(h&31744)!==0&&(h&31744)!==31744;}"
    "function $half_halfToRawIntBits(h:number):number{return h&65535;}"
    "function $half_halfToShortBits(h:number):number{return $half_isNaN(h)?32256:h;}"
    "function $half_halfToIntBits(h:number):number{return "
    "$half_halfToShortBits(h)&65535;}"
    "function $half_hashCode(h:number):number{return $half_halfToIntBits(h);}"
    /* Numeric predicates merge signed zeros and leave NaNs unordered. Total
     * ordering uses a separate negative-zero key and canonical NaN. */
    "function $halfKey(h:number):number{return (h&32767)>31744?NaN:h<0?-32768-h:h;}"
    "function $half_less(a:number,b:number):boolean{return $halfKey(a)<$halfKey(b);}"
    "function $half_lessEquals(a:number,b:number):boolean{return "
    "$halfKey(a)<=$halfKey(b);}"
    "function $half_greater(a:number,b:number):boolean{return $halfKey(a)>$halfKey(b);}"
    "function $half_greaterEquals(a:number,b:number):boolean{return "
    "$halfKey(a)>=$halfKey(b);}"
    "function $half_equals(a:number,b:number):boolean{return "
    "$halfKey(a)===$halfKey(b);}"
    "function $halfOrder(h:number):number{return (h&32767)>31744?32256:h<0?-32769-h:h;}"
    "function $half_compare(a:number,b:number):number{const "
    "x=$halfOrder(a),y=$halfOrder(b);return x===y?0:x<y?-1:1;}"
    "function $half_min(a:number,b:number):number{return "
    "$half_isNaN(a)||$half_isNaN(b)?32256:$halfOrder(a)<$halfOrder(b)?a:b;}"
    "function $half_max(a:number,b:number):number{return "
    "$half_isNaN(a)||$half_isNaN(b)?32256:$halfOrder(a)>$halfOrder(b)?a:b;}";

static const char half_rounding[] =
    /* Above 2^10 every finite half is integral. Preserve the NaN payload,
     * quieting signaling values for all rounding modes except truncation. */
    "function $halfIntegral(h:number,mode:number):number{const a=h&32767;"
    "if(a>=25600)return a>31744&&mode!==0?h|512:h;"
    "const sign=h&-32768;const away=mode===(h<0?2:1);"
    "if(a<15360)return sign|((mode===3?a>14336:away&&a!==0)?15360:0);"
    "const step=1<<(25-(a>>10));const rem=a&(step-1);const base=h-rem;"
    "if(mode===3)return rem*2>step||rem*2===step&&(base&step)!==0?base+step:base;"
    "return away&&rem!==0?base+step:base;}"
    "function $half_trunc(h:number):number{return $halfIntegral(h,0);}"
    "function $half_ceil(h:number):number{return $halfIntegral(h,1);}"
    "function $half_floor(h:number):number{return $halfIntegral(h,2);}"
    "function $half_round(h:number):number{return $halfIntegral(h,3);}";

/* Float.parseFloat accepts signed hexadecimal mantissas with a mandatory
 * binary exponent, and trims only characters at or below U+0020. */
static const char half_parse[] =
    "function $half_parseHalf(text:string|null):number{if(text===null)throw new "
    "Error('NullPointerException');"
    "let first=0,last=text.length;while(first<last&&text.charCodeAt(first)<=32)first++;"
    "while(last>first&&text.charCodeAt(last-1)<=32)last--;"
    "const neg=text.charAt(first)==='-';if(neg||text.charAt(first)==='+')first++;"
    "let s=text.substring(first,last);if(s==='NaN')return "
    "32256;if(s==='Infinity')return neg?-1024:31744;"
    "if(s.endsWith('f')||s.endsWith('F')||s.endsWith('d')||s.endsWith('D'))s=s."
    "substring(0,s.length-1);"
    "let v=0;if(s.startsWith('0x')||s.startsWith('0X')){"
    "let i=2,digits=0,dot=false,scale=0;for(;i<s.length;i++){const c=s.charAt(i);"
    "if(c==='.'&&!dot){dot=true;continue;}const "
    "d='0123456789abcdef'.indexOf(c.toLowerCase());"
    "if(d<0)break;digits++;if(dot)scale-=4;if(v<4503599627370496)v=v*16+d;else "
    "scale+=4;}"
    "if(!digits||i>=s.length||s.charAt(i).toLowerCase()!=='p')throw new "
    "Error('NumberFormatException');"
    "i++;const minus=s.charAt(i)==='-';if(minus||s.charAt(i)==='+')i++;"
    "if(i===s.length)throw new Error('NumberFormatException');let "
    "exp=0;for(;i<s.length;i++){"
    "const digit=s.charCodeAt(i)-48;if(digit<0||digit>9)throw new "
    "Error('NumberFormatException');exp=exp*10+digit;}"
    "if(v!==0)v*=2**(scale+(minus?-exp:exp));}else{"
    "if(!s.length||s.startsWith('-')||s.startsWith('+'))throw new "
    "Error('NumberFormatException');"
    "for(let i=0;i<s.length;i++){if('0123456789.eE+-'.indexOf(s.charAt(i))<0)throw new "
    "Error('NumberFormatException');}"
    "v=Number(s);if(v!==v)throw new Error('NumberFormatException');}return "
    "$half_toHalf(neg?-v:v);}";

static const char half_values[] =
    "function $half_toString(h:number):string{return $coordText($half_toFloat(h));}"
    "function $half_toHexString(h:number):string{const sign=h<0?'-':'';const "
    "e=(h>>10)&31;const m=h&1023;"
    "if(e===31)return m===0?sign+'Infinity':'NaN';if(e===0&&m===0)return "
    "sign+'0x0.0p0';"
    "const digits=(m!==0&&(m&255)===0?m>>8:m).toString(16);"
    "return sign+(e===0?'0x0.':'0x1.')+digits+'p'+(e===0?-14:e-15);}"
    "class $Half{h:number;constructor(h:number){this.h=h;}halfValue():number{return "
    "this.h;}"
    "isNaN():boolean{return $half_isNaN(this.h);}hashCode():number{return "
    "$half_hashCode(this.h);}"
    "equals(o:any):boolean{return o instanceof $Half&&this.hashCode()===o.hashCode();}"
    "compareTo(o:$Half|null):number{if(o===null)throw new "
    "Error('NullPointerException');return $half_compare(this.h,o.h);}"
    "toString():string{return $half_toString(this.h);}floatValue():number{return "
    "$half_toFloat(this.h);}"
    "doubleValue():number{return this.floatValue();}intValue():number{return "
    "$javaI32(this.floatValue());}"
    "shortValue():number{return this.intValue()<<16>>16;}byteValue():number{return "
    "this.intValue()<<24>>24;}"
    "longValue():number{if($half_isInfinite(this.h))throw new Error('long outside "
    "exact numeric range');return this.intValue();}}";
