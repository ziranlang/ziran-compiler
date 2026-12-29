#include "character.h"

/* Resolve java.lang only in unshadowed scopes, keeping Java overload types
 * available until after primitive and reference arguments have been read. */
static const char *java_text_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look = j->l;
  int make = token_take(&look, "new");
  const char *op = NULL;
  if (make) {
    if (token_take(&look, "java")) {
      if (!token_take(&look, ".") || !token_take(&look, "lang") ||
          !token_take(&look, ".")) {
        return NULL;
      }
    } else if (lookup(j->declared_types, "String")) {
      return NULL;
    }
    if (!token_take(&look, "String") || !token_is(&look, "(")) {
      return NULL;
    }
    op = "new";
  }
  const char *classes[] = {"java.lang.Character", "java.lang.String",
                           "java.lang.CharSequence", NULL};
  int i = 0;
  if (!make) {
    for (; classes[i]; i++) {
      op = sdk_call(j, classes[i], &look);
      if (!op) {
        op = sdk_call(j, classes[i] + 10, &look);
      }
      if (op) {
        break;
      }
    }
    if (!op) {
      return NULL;
    }
  }
  if (!make && i == 0) {
    static const char *names[] = {"charCount",
                                  "codePointAt",
                                  "codePointBefore",
                                  "codePointCount",
                                  "offsetByCodePoints",
                                  "highSurrogate",
                                  "lowSurrogate",
                                  "isBmpCodePoint",
                                  "isHighSurrogate",
                                  "isLowSurrogate",
                                  "isISOControl",
                                  "isSpace",
                                  "isSpaceChar",
                                  "isSupplementaryCodePoint",
                                  "isSurrogate",
                                  "isSurrogatePair",
                                  "isValidCodePoint",
                                  "isWhitespace",
                                  "toChars",
                                  "toCodePoint",
                                  "forDigit",
                                  NULL};
    int n = 0;
    while (names[n] && strcmp(op, names[n])) {
      n++;
    }
    if (!names[n]) {
      return character_call(j, op, look);
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->java_text = j->builders = j->pipelines = 1;
    write_word(j, "$characterOp");
    int count = argument_list(j, format(j, "'%s'", op));
    if (!strncmp(op, "is", 2)) {
      return "boolean";
    }
    if (!strcmp(op, "toChars") && count == 1) {
      return "char[]";
    }
    if (!strcmp(op, "highSurrogate") || !strcmp(op, "lowSurrogate") ||
        !strcmp(op, "forDigit")) {
      return "char";
    }
    return "int";
  }
  if (i == 2 && strcmp(op, "compare")) {
    return NULL;
  }
  if (!make && i == 1 && strcmp(op, "copyValueOf") && strcmp(op, "valueOf") &&
      strcmp(op, "join")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->java_text = j->builders = j->pipelines = 1;
  expect(j, "(");
  write_word(j, format(j, "$stringFactory('%s'", op));
  const char *first = "";
  int count = 0;
  if (!token_is(&j->l, ")")) {
    do {
      write_word(j, ",");
      const char *type = operation(j, 2);
      if (!count) {
        first = type;
      }
      count++;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, format(j, ",'%s')", first));
  return i == 2 ? "int" : "String";
}

static const char *java_text_method(Java *j, size_t start, const char *name,
                                    int sequence) {
  if (!sequence && (!strcmp(name, "matches") || !strcmp(name, "split") ||
                    !strcmp(name, "splitWithDelimiters") ||
                    !strcmp(name, "replaceAll") || !strcmp(name, "replaceFirst"))) {
    j->scan = 1;
    wrap(j, start, format(j, "$stringRegex('%s',", name), "");
    expect(j, "(");
    write_word(j, ",");
    expression(j, "String");
    int second = take(j, ",");
    if (second) {
      write_word(j, ",");
      expression(j, !strncmp(name, "split", 5) ? "int" : "String");
    }
    if ((second && !strcmp(name, "matches")) ||
        (!second && strcmp(name, "matches") && strcmp(name, "split"))) {
      error(j, "wrong argument count for String regular expression");
    }
    expect(j, ")");
    write_word(j, ")");
    return !strcmp(name, "matches")     ? "boolean"
           : !strncmp(name, "split", 5) ? "String[]"
                                        : "String";
  }

  static const struct {
    const char *name, *type;
  } ops[] = {{"isEmpty", "boolean"},
             {"chars", "java.util.stream.IntStream"},
             {"codePoints", "java.util.stream.IntStream"},
             {"lines", "java.util.stream.Stream"},
             {"codePointAt", "int"},
             {"codePointBefore", "int"},
             {"codePointCount", "int"},
             {"offsetByCodePoints", "int"},
             {"equals", "boolean"},
             {"equalsIgnoreCase", "boolean"},
             {"contentEquals", "boolean"},
             {"compareTo", "int"},
             {"compareToIgnoreCase", "int"},
             {"contains", "boolean"},
             {"isBlank", "boolean"},
             {"strip", "String"},
             {"stripLeading", "String"},
             {"stripTrailing", "String"},
             {"trim", "String"},
             {"toCharArray", "char[]"},
             {"getChars", "void"},
             {"getBytes", "byte[]"},
             {"toUpperCase", "String"},
             {"toLowerCase", "String"},
             {"regionMatches", "boolean"},
             {"hashCode", "int"},
             {"replace", "String"},
             {"indexOf", "int"},
             {"lastIndexOf", "int"},
             {"indent", "String"},
             {"stripIndent", "String"},
             {"translateEscapes", "String"},
             {"transform", ""},
             {"intern", "String"},
             {NULL, NULL}};

  int i = 0;
  while (ops[i].name && strcmp(ops[i].name, name)) {
    i++;
  }
  if (!ops[i].name || (sequence && i > 2)) {
    return NULL;
  }
  j->java_text = j->builders = j->pipelines = 1;
  wrap(j, start, format(j, "$stringOp('%s',", name), "");
  expect(j, "(");
  if (!token_is(&j->l, ")")) {
    do {
      write_word(j, ",");
      expression(j, NULL);
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  return ops[i].type;
}

static const char java_point_support[] =
    "function $charUnit(s:any,i:number):number{return Array.isArray(s)?s[i]:typeof "
    "s==='string'?s.charCodeAt(i):s.charAt(i);} "
    "function $javaPoint(s:any,i:number,end:number):number{const "
    "a=$charUnit(s,i);if(a>=55296&&a<56320&&i+1<end){const "
    "b=$charUnit(s,i+1);if(b>=56320&&b<57344)return (a-55296)*1024+b+9216;}return a;} "
    "function $javaPrevious(s:any,start:number,i:number):number{"
    "const low=$charUnit(s,(i-1)|0);"
    "if(low>=56320&&low<57344&&i-start>=2){const high=$charUnit(s,i-2);"
    "if(high>=55296&&high<56320)return i-2;}return i-1;} ";

static const char java_text_support[] =
    "function $javaSpace(c:number):boolean{return "
    "c===32||c===160||c===5760||c>=8192&&c<=8202||c===8232||c===8233||c===8239||c==="
    "8287||c===12288;} "
    "function $javaWhitespace(c:number):boolean{return "
    "c>=9&&c<=13||c>=28&&c<=31||$javaSpace(c)&&c!==160&&c!==8199&&c!==8239;} "
    "function $characterOp(op:string,...args:any[]):any{const x=args[0];const "
    "y=args[1];const z=args[2]; "
    "if(op==='isValidCodePoint')return "
    "x>=0&&x<=1114111;if(op==='isBmpCodePoint')return "
    "x>=0&&x<65536;if(op==='isSupplementaryCodePoint')return x>=65536&&x<=1114111; "
    "if(op==='isSurrogate')return x>=55296&&x<57344;if(op==='isHighSurrogate')return "
    "x>=55296&&x<56320;if(op==='isLowSurrogate')return "
    "x>=56320&&x<57344;if(op==='isSurrogatePair')return "
    "x>=55296&&x<56320&&y>=56320&&y<57344; "
    "if(op==='isWhitespace')return $javaWhitespace(x);if(op==='isSpaceChar')return "
    "$javaSpace(x);if(op==='isSpace')return "
    "x===32||x>=9&&x<=13&&x!==11;if(op==='isISOControl')return "
    "x>=0&&x<=31||x>=127&&x<=159; "
    "if(op==='charCount')return x>=65536?2:1;if(op==='highSurrogate')return "
    "((x>>>10)+55232)&65535;if(op==='lowSurrogate')return "
    "56320+(x&1023);if(op==='toCodePoint')return (x-55296)*1024+y+9216; "
    "if(op==='forDigit')return x<0||x>=y||y<2||y>36?0:x<10?x+48:x+87; "
    "if(op==='toChars'){if(x<0||x>1114111)throw new "
    "Error('IllegalArgumentException');const "
    "a=x<65536?[x]:[55232+(x>>>10),56320+(x&1023)];if(args.length===1)return "
    "a;if(z<0||z+a.length>y.length)throw new "
    "Error('IndexOutOfBoundsException');for(let i=0;i<a.length;i++)y[z+i]=a[i];return "
    "a.length;} "
    "const array=Array.isArray(x);const len=array||typeof "
    "x==='string'?x.length:x.length(); "
    "if(op==='codePointAt'){const "
    "end=args.length===3?z:len;if(y<0||y>=end||end>len)throw new "
    "Error('IndexOutOfBoundsException');return $javaPoint(x,y,end);} "
    "if(op==='codePointBefore'){const "
    "start=args.length===3?z:0;if(start<0||y<=start||y>len)throw new "
    "Error('IndexOutOfBoundsException');return "
    "$javaPoint(x,$javaPrevious(x,start,y),y);} "
    "if(op==='codePointCount'){const end=array?y+z:z;if(y<0||end<y||end>len)throw new "
    "Error('IndexOutOfBoundsException');let n=0;for(let "
    "i=y;i<end;i+=$javaPoint(x,i,end)>65535?2:1)n++;return n;} "
    "const start=array?y:0;const end=array?y+z:len;let i=array?args[3]:y;let "
    "n=array?args[4]:z;if(start<0||end>len||i<start||i>end)throw new "
    "Error('IndexOutOfBoundsException');while(n<0){if(i<=start)throw new "
    "Error('IndexOutOfBoundsException');i=$javaPrevious(x,start,i);n++;}"
    "while(n>0){if(i>=end)throw new "
    "Error('IndexOutOfBoundsException');i+=$javaPoint(x,i,end)>65535?2:1;n--;}return "
    "i;} "
    "function $stringEncoding(name:any):number{if(name===null)throw new "
    "Error('NullPointerException');const "
    "encoding=name.toString().toUpperCase();if(encoding==='UTF-16')return "
    "16;if(encoding==='UTF-16BE')return 17;if(encoding==='UTF-16LE')return "
    "18;if(encoding==='UTF-8'||encoding==='UTF8')return "
    "8;if(encoding==='US-ASCII'||encoding==='ASCII')return "
    "7;if(encoding==='ISO-8859-1'||encoding==='ISO8859_1')return 1;throw new "
    "Error('UnsupportedEncodingException');} "
    "function "
    "$decodeString(data:number[],from:number,end:number,mode:number):string{let "
    "out='';let i=from; "
    "if(mode>=16){let le=mode===18;if(mode===16&&i+1<end){const "
    "marker=((data[i]&255)<<8)|(data[i+1]&255);if(marker===65279||marker===65534){le="
    "marker===65534;i+=2;}} "
    "while(i+1<end){const "
    "c=((data[i+(le?1:0)]&255)<<8)|(data[i+(le?0:1)]&255);i+=2;if(c>=55296&&c<56320){"
    "if(i+1>=end){out+='\ufffd';i=end;break;}const "
    "d=((data[i+(le?1:0)]&255)<<8)|(data[i+(le?0:1)]&255);i+=2;out+=d>=56320&&d<57344?"
    "String.fromCharCode(c,d):'\ufffd';}else "
    "out+=c>=56320&&c<57344?'\ufffd':String.fromCharCode(c);}return "
    "i<end?out+'\ufffd':out;} "
    "while(i<end){const "
    "c=data[i++]&255;if(c<128||mode===1){out+=String.fromCharCode(c);continue;}if(mode="
    "==7||c<194||c>244){out+='\ufffd';continue;} "
    "const n=c<224?1:c<240?2:3;let value=c&(63>>n);let "
    "used=0;while(used<n&&i<end){const "
    "d=data[i]&255;if(d<128||d>=192||used===0&&(c===224&&d<160||c===240&&d<144||c==="
    "244&&d>143))break;value=value*64+(d&63);used++;i++;}out+=used!==n||value>=55296&&"
    "value<57344?'\ufffd':$builderPoint(value);}return out;} "
    "function $encodeString(s:string,mode:number):number[]{const a:number[]=[]; "
    "if(mode>=16){if(mode===16&&s.length)a.push(-2,-1);const le=mode===18;for(let "
    "i=0;i<s.length;i++){let "
    "c=s.charCodeAt(i);if(c>=55296&&c<56320&&!($javaPoint(s,i,s.length)>65535)||c>="
    "56320&&c<57344&&(i===0||s.charCodeAt(i-1)<55296||s.charCodeAt(i-1)>=56320))c="
    "65533;const high=c<<16>>24;const "
    "low=c<<24>>24;a.push(le?low:high,le?high:low);}return a;} "
    "for(let i=0;i<s.length;i++){const "
    "c=$javaPoint(s,i,s.length);if(c>65535)i++;if(c<128||mode===1&&c<256)a.push(c);"
    "else "
    "if(c>=55296&&c<57344||mode!==8)a.push(63);else{if(c<2048)a.push(192|(c>>6));else{"
    "if(c<65536)a.push(224|(c>>12));else "
    "a.push(240|(c>>18),128|((c>>12)&63));a.push(128|((c>>6)&63));}a.push(128|(c&63));}"
    "}for(let i=0;i<a.length;i++)a[i]=a[i]<<24>>24;return a;} "
    "function $stringFactory(op:string,...a:any[]):any{const type=a.pop();const "
    "x=a[0];if(op==='compare')return new $Builder(x).compareTo(new "
    "$Builder(a[1]));if(op==='join'){if(x===null)throw new "
    "Error('NullPointerException');const "
    "parts=a.length===2&&Array.isArray(a[1])?a[1]:a.length===2&&a[1]!==null&&typeof "
    "a[1].iterator==='function'?a[1].toArray():a.slice(1);let result='';for(let "
    "i=0;i<parts.length;i++){if(i)result+=$builderText(x);result+=$builderText(parts[i]"
    ");}return result;} "
    "if(!a.length)return '';if(x===null&&op!=='valueOf')throw new "
    "Error('NullPointerException');if(type==='char')return "
    "String.fromCharCode(x);if(type==='float'||type==='double')return "
    "$builderDecimal(x);if(!Array.isArray(x))return $builderText(x); "
    "const high=type==='byte[]'&&(a.length===2&&typeof "
    "a[1]==='number'||a.length===4&&typeof a[3]==='number');const "
    "start=a.length>=3?a[high?2:1]:0;const "
    "end=a.length>=3?start+a[high?3:2]:x.length;if(start<0||end<start||end>x.length)"
    "throw new "
    "Error('StringIndexOutOfBoundsException');if(type==='byte[]'&&!high)return "
    "$decodeString(x,start,end,a.length%2===0?$stringEncoding(a[a.length-1]):8); "
    "let out='';for(let "
    "i=start;i<end;i++)out+=type==='int[]'?$builderPoint(x[i]):String.fromCharCode("
    "high?((a[1]&255)<<8)|(x[i]&255):x[i]);return out;} "
    "function $stripBounds(s:string,trim:boolean):number[]{let i=0;let "
    "j=s.length;while(i<j&&(trim?s.charCodeAt(i)<=32:$javaWhitespace(s.charCodeAt(i))))"
    "i++;while(j>i&&(trim?s.charCodeAt(j-1)<=32:$javaWhitespace(s.charCodeAt(j-1))))j--"
    ";return [i,j];} "
    "function $stringLines(s:string):string[]{const lines:string[]=[];let "
    "start=0;for(let i=0;i<s.length;i++){const "
    "c=s.charCodeAt(i);if(c===10||c===13){lines.push(s.substring(start,i));if(c===13&&"
    "s.charCodeAt(i+1)===10)i++;start=i+1;}}if(start<s.length)lines.push(s.substring("
    "start));return lines;} "
    "function $indentLines(s:string,op:string,n:number):string{const "
    "lines=$stringLines(s);let result='';const strip=op==='stripIndent';const "
    "trailing=s.endsWith('\\n')||s.endsWith('\\r');let "
    "width=trailing?0:s.length;if(strip&&!trailing)for(let "
    "i=0;i<lines.length;i++){const line=lines[i];const "
    "begin=$stripBounds(line,false)[0];if(begin<line.length||i+1===lines.length)width="
    "Math.min(width,begin);} "
    "for(let i=0;i<lines.length;i++){const line=lines[i];const "
    "b=$stripBounds(line,false);if(strip)result+=b[0]===line.length?'':line.substring("
    "Math.min(width,b[0]),b[1]);else result+=n>0?' "
    "'.repeat(n)+line:line.substring(Math.min(-n,b[0]));if(!strip||trailing||i+1<lines."
    "length)result+='\\n';}return result;} "
    "function $translateEscapes(s:string):string{let out='';for(let "
    "i=0;i<s.length;i++){if(s.charCodeAt(i)!==92){out+=s.charAt(i);continue;}i++;if(i>="
    "s.length)throw new Error('IllegalArgumentException');let "
    "c=s.charCodeAt(i);if(c===10)continue;if(c===13){if(s.charCodeAt(i+1)===10)i++;"
    "continue;}if(c>=48&&c<=55){let n=c-48;const limit=n<=3?2:1;for(let "
    "j=0;j<limit&&i+1<s.length;j++){c=s.charCodeAt(i+1);if(c<48||c>55)break;n=n*8+c-48;"
    "i++;}out+=String.fromCharCode(n);continue;}const "
    "k='btnfrs'.indexOf(s.charAt(i));if(k>=0)out+=String.fromCharCode([8,9,10,12,13,32]"
    "[k]);else if(c===34||c===39||c===92)out+=s.charAt(i);else throw new "
    "Error('IllegalArgumentException');}return out;} "
    "function $stringOp(op:string,value:any,...a:any[]):any{if(value===null)throw new "
    "Error('NullPointerException');const s=typeof "
    "value==='string'?value:value.toString();const x=a[0];const y=a[1];const z=a[2]; "
    "if(op==='isEmpty')return s.length===0;if(op==='intern')return "
    "s;if(op==='transform')return x.apply(s);if(op==='translateEscapes')return "
    "$translateEscapes(s); "
    "if(op==='equals')return s===x;if(op==='contentEquals')return "
    "s===$builderText(x);if(op==='equalsIgnoreCase')return "
    "x!==null&&s.length===x.length&&s.toUpperCase().toLowerCase()===x.toUpperCase()."
    "toLowerCase(); "
    "if(op==='compareTo'||op==='compareToIgnoreCase'){if(x===null)throw new "
    "Error('NullPointerException');const ignore=op==='compareToIgnoreCase';return new "
    "$Builder(ignore?s.toUpperCase().toLowerCase():s).compareTo(new "
    "$Builder(ignore?x.toUpperCase().toLowerCase():x));} "
    "if(op==='contains')return s.indexOf($builderText(x))>=0; "
    "if(op==='toUpperCase'||op==='toLowerCase'){if(a.length)throw new "
    "Error('Unsupported locale');return "
    "op==='toUpperCase'?s.toUpperCase():s.toLowerCase();} "
    "if(op==='indexOf'||op==='lastIndexOf'){if(typeof "
    "x==='number'&&(x<0||x>1114111))return -1;const needle=typeof "
    "x==='number'?$builderPoint(x):x;if(op==='lastIndexOf')return "
    "a.length===1?s.lastIndexOf(needle):y<0?-1:s.lastIndexOf(needle,y);if(a.length<3){"
    "if(a.length===2&&y>s.length)return needle.length?-1:s.length;return "
    "s.indexOf(needle,a.length===1?0:Math.max(y,0));}if(y<0||z<y||z>s.length)throw new "
    "Error('StringIndexOutOfBoundsException');const "
    "k=s.substring(y,z).indexOf(needle);return k<0?-1:k+y;} "
    "if(op==='replace'){const needle=typeof "
    "x==='number'?String.fromCharCode(x):$builderText(x);const sub=typeof "
    "y==='number'?String.fromCharCode(y):$builderText(y);let out='';let "
    "pos=0;if(!needle.length){while(pos<s.length)out+=sub+s.charAt(pos++);return "
    "out+sub;}while(pos<s.length){const "
    "k=s.indexOf(needle,pos);if(k<0)break;out+=s.substring(pos,k)+sub;pos=k+needle."
    "length;}return out+s.substring(pos);} "
    "if(op==='regionMatches'){const i=a.length===5?1:0;const from=a[i];const "
    "other=a[i+1];const start=a[i+2];const "
    "n=a[i+3];if(from<0||start<0||from+n>s.length||start+n>other.length)return "
    "false;if(n<=0)return true;const left=s.substring(from,from+n);const "
    "right=other.substring(start,start+n);return "
    "i&&x?left.toUpperCase().toLowerCase()===right.toUpperCase().toLowerCase():left==="
    "right;} "
    "if(op==='hashCode'){let h=0;for(let "
    "i=0;i<s.length;i++)h=(31*h+s.charCodeAt(i))|0;return h;} "
    "if(op==='getBytes'&&a.length<4)return "
    "$encodeString(s,a.length?$stringEncoding(x):8); "
    "if(op==='getChars'||op==='getBytes'){new "
    "$Builder(s).getChars(x,y,z,a[3]);if(op==='getBytes')for(let "
    "i=a[3];i<a[3]+y-x;i++)z[i]=z[i]<<24>>24;return;} "
    "if(op==='lines')return new "
    "$Pipeline('','of',$stringLines(s));if(op==='indent'||op==='stripIndent')return "
    "$indentLines(s,op,a.length?x:0); "
    "if(op==='chars'||op==='codePoints'||op==='toCharArray'){const "
    "data:number[]=[];for(let i=0;i<s.length;i++){const "
    "c=op==='codePoints'?$javaPoint(s,i,s.length):s.charCodeAt(i);if(c>65535)i++;data."
    "push(c);}if(op==='toCharArray')return data;return new "
    "$Pipeline('Int','of',data);} "
    "if(op==='codePointAt'||op==='codePointBefore'||op==='codePointCount'||op==='"
    "offsetByCodePoints')return "
    "a.length===1?$characterOp(op,s,x):$characterOp(op,s,x,y); "
    "const bounds=$stripBounds(s,op==='trim');if(op==='isBlank')return "
    "bounds[0]===s.length;return "
    "s.substring(op==='stripTrailing'?0:bounds[0],op==='stripLeading'?s.length:bounds["
    "1]);} ";
