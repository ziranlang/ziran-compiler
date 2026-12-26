/* Java overload selection precedes numeric lowering. A char and an int
 * otherwise arrive at the same generated method as a number. */
static const char *builder_method(Java *j, const char *kind, const char *name) {
  write_word(j, format(j, ".%s(", name));
  expect(j, "(");
  int index = 0;
  if (!token_is(&j->l, ")")) {
    do {
      if (index) {
        write_word(j, ",");
      }
      size_t start = j->length;
      const char *arg = operation(j, 2);
      if (((!strcmp(name, "append") || !strcmp(name, "print") ||
            !strcmp(name, "println")) &&
           index == 0) ||
          (!strcmp(name, "insert") && index == 1)) {
        if (!strcmp(arg, "char")) {
          wrap(j, start, "String.fromCharCode(", ")");
        }
        if (!strcmp(arg, "float") || !strcmp(arg, "double")) {
          wrap(j, start, "$builderDecimal(", ")");
        }
      }
      index++;
    } while (take(j, ","));
  }
  expect(j, ")");
  write_word(j, ")");
  if (!strcmp(name, "charAt")) {
    return "char";
  }
  if (!strcmp(name, "toString") || !strcmp(name, "substring")) {
    return "String";
  }
  if (!strcmp(name, "subSequence")) {
    return "CharSequence";
  }
  if (!strcmp(name, "append") || !strcmp(name, "appendCodePoint") ||
      !strcmp(name, "delete") || !strcmp(name, "deleteCharAt") ||
      !strcmp(name, "insert") || !strcmp(name, "repeat") || !strcmp(name, "replace") ||
      !strcmp(name, "reverse")) {
    return kind;
  }
  if (!strcmp(name, "print") || !strcmp(name, "println") ||
      !strcmp(name, "setLength") || !strcmp(name, "getChars") ||
      !strcmp(name, "setCharAt") || !strcmp(name, "ensureCapacity") ||
      !strcmp(name, "trimToSize")) {
    return "void";
  }
  return "int";
}

static const char builder_support[] =
    /* Java prints a decimal point even for whole values and uses scientific
     * notation outside [1e-3,1e7). Keep the shortest digits from the engine. */
    "function $builderDecimal(n:number):string{if(n===0)return "
    "1/n<0?'-0.0':'0.0';if(!Number.isFinite(n))return String(n);const "
    "sign=n<0?'-':'';const value=n<0?-n:n;let "
    "s=String(value);if(value>=0.001&&value<10000000)return "
    "sign+s+(value%1===0?'.0':'');const e=s.indexOf('e');let "
    "exp=e<0?0:Number(s.substring(e+1));if(e>=0)s=s.substring(0,e);let "
    "dot=s.indexOf('.');if(dot<0)dot=s.length;else "
    "s=s.substring(0,dot)+s.substring(dot+1);exp+=dot-1;while(s.length>1&&s.startsWith("
    "'0')){s=s.substring(1);exp--;}while(s.length>1&&s.endsWith('0'))s=s.substring(0,s."
    "length-1);return sign+s.charAt(0)+'.'+(s.length===1?'0':s.substring(1))+'E'+exp;} "
    "function $builderText(v:any):string{ "
    "if(Array.isArray(v)){let s='';for(let "
    "i=0;i<v.length;i++)s+=String.fromCharCode(v[i]);return s;} "
    "if(v instanceof $Builder)return v.toString();return String(v);} "
    "function $builderPoint(n:number):string{ "
    "if(n<0||n>1114111)throw new Error('IllegalArgumentException'); "
    "if(n<65536)return String.fromCharCode(n);n-=65536; "
    "return String.fromCharCode(55296+(n>>10),56320+(n&1023));} "
    "class $Builder { "
    "s:string='';cap:number=16; "
    "constructor(v:any=''){if(v===null)throw new "
    "Error('NullPointerException');if(typeof v==='number'){if(v<0)throw new "
    "Error('NegativeArraySizeException');this.cap=v;}else{this.s=$builderText(v);this."
    "cap+=this.s.length;}} "
    "toString():string{return this.s;} "
    "length():number{return this.s.length;} "
    "capacity():number{return this.cap;} "
    "ensureCapacity(n:number){if(n>this.cap){this.cap=this.cap*2+2;if(this.cap<n)this."
    "cap=n;}} "
    "trimToSize(){this.cap=this.s.length;} "
    "check(a:number,b:number){if(a<0||b<a||b>this.s.length)throw new "
    "Error('StringIndexOutOfBoundsException');} "
    "substring(a:number,b:number=this.s.length):string{this.check(a,b);return "
    "this.s.substring(a,b);} "
    "subSequence(a:number,b:number):string{return this.substring(a,b);} "
    "charAt(i:number):number{this.check(i,i+1);return this.s.charCodeAt(i);} "
    "getChars(a:number,b:number,d:number[],p:number){this.check(a,b);if(p<0||p+b-a>d."
    "length)throw new Error('IndexOutOfBoundsException');for(let "
    "i=a;i<b;i++)d[p+i-a]=this.s.charCodeAt(i);} "
    "compareTo(v:$Builder):number{let t=v.toString();for(let "
    "i=0;i<this.s.length&&i<t.length;i++){let "
    "d=this.s.charCodeAt(i)-t.charCodeAt(i);if(d!==0)return d;}return "
    "this.s.length-t.length;} "
    "indexOf(v:string,i:number=0):number{return this.s.indexOf(v,i);} "
    "lastIndexOf(v:string,i:number=this.s.length):number{if(i<0)return -1;return "
    "this.s.lastIndexOf(v,i);} "
    "replace(a:number,b:number,v:string):$Builder{if(b>this.s.length)b=this.s.length;"
    "this.check(a,b);if(v===null)throw new "
    "Error('NullPointerException');this.ensureCapacity(this.s.length+a-b+v.length);"
    "this.s=this.s.substring(0,a)+v+this.s.substring(b);return this;} "
    "delete(a:number,b:number):$Builder{return this.replace(a,b,'');} "
    "deleteCharAt(i:number):$Builder{this.check(i,i+1);return this.replace(i,i+1,'');} "
    "setCharAt(i:number,c:number){this.check(i,i+1);this.replace(i,i+1,String."
    "fromCharCode(c));} "
    "setLength(n:number){if(n<0)throw new "
    "Error('StringIndexOutOfBoundsException');this.ensureCapacity(n);if(n<this.s."
    "length)this.s=this.s.substring(0,n);else "
    "this.s+=String.fromCharCode(0).repeat(n-this.s.length);} "
    "insert(i:number,v:any,a?:number,b?:number):$Builder{let "
    "s=$builderText(v);if(a!==undefined&&b!==undefined){let "
    "end=Array.isArray(v)?a+b:b;if(a<0||end<a||end>s.length)throw new "
    "Error('IndexOutOfBoundsException');s=s.substring(a,end);}return "
    "this.replace(i,i,s);} "
    "append(v:any,a?:number,b?:number):$Builder{return "
    "this.insert(this.s.length,v,a,b);} "
    "appendCodePoint(c:number):$Builder{return this.append($builderPoint(c));} "
    "repeat(v:any,n:number):$Builder{if(n<0)throw new "
    "Error('IllegalArgumentException');let s=typeof "
    "v==='number'?$builderPoint(v):$builderText(v);return this.append(s.repeat(n));} "
    "pair(i:number):boolean{if(i<0||i+1>=this.s.length)return false;let "
    "a=this.s.charCodeAt(i),b=this.s.charCodeAt(i+1);return "
    "a>=55296&&a<56320&&b>=56320&&b<57344;} "
    "codePointAt(i:number):number{let a=this.charAt(i);return "
    "this.pair(i)?65536+(a-55296)*1024+this.s.charCodeAt(i+1)-56320:a;} "
    "codePointBefore(i:number):number{return "
    "this.pair(i-2)?this.codePointAt(i-2):this.charAt(i-1);} "
    "codePointCount(a:number,b:number):number{this.check(a,b);let "
    "n=0;while(a<b){n++;a+=a+1<b&&this.pair(a)?2:1;}return n;} "
    "offsetByCodePoints(i:number,n:number):number{this.check(i,i);while(n>0){i+=this."
    "pair(i)?2:1;n--;this.check(i,i);}while(n<0){i-=this.pair(i-2)?2:1;n++;this.check("
    "i,i);}return i;} "
    "reverse():$Builder{let r='',i=this.s.length;while(i>0){let "
    "k=i-(this.pair(i-2)?2:1);r+=this.s.substring(k,i);i=k;}this.s=r;return this;} "
    "} ";
