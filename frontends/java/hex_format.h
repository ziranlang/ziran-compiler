static const char *hex_format_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;
  const char *op = sdk_call(j, "java.util.HexFormat", &look);
  if (!op) {
    return NULL;
  }
  static const char *ops[] = {"of",
                              "ofDelimiter",
                              "isHexDigit",
                              "fromHexDigit",
                              "fromHexDigits",
                              "fromHexDigitsToLong",
                              NULL};
  int i = 0;
  while (ops[i] && strcmp(op, ops[i])) {
    i++;
  }
  if (!ops[i]) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->hex_format = 1;
  write_word(j, "$hexStatic");
  argument_list(j, format(j, "'%s'", op));
  return i < 2 ? "java.util.HexFormat" : i == 2 ? "boolean" : i == 5 ? "number" : "int";
}

static const char *hex_format_method(Java *j, const char *name) {
  write_word(j, format(j, ".%s", name));
  if (!strcmp(name, "toHexDigits")) {
    expect(j, "(");
    write_word(j, "(");
    const char *arg = operation(j, 2);
    if (take(j, ",")) {
      write_word(j, ",");
      expression(j, NULL);
    } else {
      write_word(j, !strcmp(arg, "byte")                            ? ",2"
                    : !strcmp(arg, "short") || !strcmp(arg, "char") ? ",4"
                    : !strcmp(arg, "number")                        ? ",16"
                                                                    : ",8");
    }
    expect(j, ")");
    write_word(j, ")");
    return "String";
  }
  arguments(j);
  if (!strncmp(name, "with", 4)) {
    return "java.util.HexFormat";
  }
  if (!strcmp(name, "toHighHexDigit") || !strcmp(name, "toLowHexDigit")) {
    return "char";
  }
  if (!strcmp(name, "parseHex")) {
    return "byte[]";
  }
  if (!strcmp(name, "equals") || !strcmp(name, "isUpperCase")) {
    return "boolean";
  }
  return "String";
}

static const char hex_format_support[] =
    "function $hexValue(c:number):number{return "
    "c>=48&&c<=57?c-48:c>=65&&c<=70?c-55:c>=97&&c<=102?c-87:-1;} "
    "function $hexText(x:any):string{if(x===null)throw new "
    "Error('NullPointerException');if(typeof x==='string')return "
    "x;if(!Array.isArray(x))return x.toString();let s='';for(let "
    "i=0;i<x.length;i++)s+=String.fromCharCode(x[i]);return s;} "
    "function "
    "$hexRange(s:string,from:number,to:number,width:number):number{if(from<0||from>to||"
    "to>s.length)throw new Error('IndexOutOfBoundsException');if(to-from>width)throw "
    "new Error('IllegalArgumentException');let n=0;for(let i=from;i<to;i++){const "
    "d=$hexValue(s.charCodeAt(i));if(d<0)throw new "
    "Error('NumberFormatException');n=n*16+d;}return width===8?n|0:n;} "
    "function $hexStatic(op:string,...args:any[]):any{const "
    "x=args[0];if(op==='of'||op==='ofDelimiter')return new "
    "$HexFormat(op==='of'?'':x,'','',false);if(op==='isHexDigit')return "
    "$hexValue(x)>=0;if(op==='fromHexDigit'){const d=$hexValue(x);if(d<0)throw new "
    "Error('NumberFormatException');return d;} "
    "const s=$hexText(x);return "
    "$hexRange(s,args.length===1?0:args[1],args.length===1?s.length:args[2],op==='"
    "fromHexDigits'?8:16);} "
    "class $HexFormat { "
    "d:string;p:string;s:string;upper:boolean;digits:string; "
    "constructor(d:string,p:string,s:string,u:boolean){if(d===null||p===null||s===null)"
    "throw new "
    "Error('NullPointerException');this.d=d;this.p=p;this.s=s;this.upper=u;this.digits="
    "u?'0123456789ABCDEF':'0123456789abcdef';} "
    "withDelimiter(d:string):$HexFormat{return new "
    "$HexFormat(d,this.p,this.s,this.upper);}withPrefix(p:string):$HexFormat{return "
    "new "
    "$HexFormat(this.d,p,this.s,this.upper);}withSuffix(s:string):$HexFormat{return "
    "new $HexFormat(this.d,this.p,s,this.upper);} "
    "withUpperCase():$HexFormat{return new "
    "$HexFormat(this.d,this.p,this.s,true);}withLowerCase():$HexFormat{return new "
    "$HexFormat(this.d,this.p,this.s,false);} "
    "isUpperCase():boolean{return this.upper;}delimiter():string{return "
    "this.d;}prefix():string{return this.p;}suffix():string{return this.s;} "
    "equals(v:any):boolean{return v instanceof "
    "$HexFormat&&v.d===this.d&&v.p===this.p&&v.s===this.s&&v.upper===this.upper;} "
    "toHighHexDigit(v:number):number{return "
    "this.digits.charCodeAt((v>>>4)&15);}toLowHexDigit(v:number):number{return "
    "this.digits.charCodeAt(v&15);} "
    "fixed(v:number,n:number):string{if(n<0||n>16)throw new "
    "Error('IllegalArgumentException');let out='';for(let "
    "i=0;i<n;i++){out=this.digits.charAt(v&15)+out;v=Math.floor(v/16);}return out;} "
    "toHexDigits(x:any,...args:any[]):any{if(typeof x==='number')return "
    "this.fixed(x,args.length?args[0]:8);x.append(this.fixed(args[0],2));return x;} "
    "formatHex(...args:any[]):any{const "
    "skip=args.length===2||args.length===4?1:0;const data=args[skip];const "
    "start=args.length>2?args[skip+1]:0;const "
    "end=args.length>2?args[skip+2]:data.length;if(start<0||start>end||end>data.length)"
    "throw new Error('IndexOutOfBoundsException');let out='';for(let "
    "i=start;i<end;i++){if(i!==start)out+=this.d;out+=this.p+this.fixed(data[i],2)+"
    "this.s;}if(!skip)return out;args[0].append(out);return args[0];} "
    "parseHex(x:any,...args:number[]):number[]{const text=$hexText(x);let "
    "i=args.length?args[0]:0;const "
    "end=args.length?args[1]:text.length;if(i<0||i>end||end>text.length)throw new "
    "Error('IndexOutOfBoundsException');const "
    "a:number[]=[];while(i<end){if(a.length){if(!text.startsWith(this.d,i))throw new "
    "Error('IllegalArgumentException');i+=this.d.length;}if(!text.startsWith(this.p,i)|"
    "|i+this.p.length+2+this.s.length>end)throw new "
    "Error('IllegalArgumentException');i+=this.p.length;a.push($hexRange(text,i,i+2,2)<"
    "<24>>24);i+=2;if(!text.startsWith(this.s,i))throw new "
    "Error('IllegalArgumentException');i+=this.s.length;}return a;}} ";
