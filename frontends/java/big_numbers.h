/* Keep Java scale and rounding policy here. BigInt operations use the same
 * arbitrary-precision math core as the other portable frontends. */
static const char *big_number_call(Java *j) {
  int construct = token_is(&j->l, "new");
  if (!construct && !token_is(&j->l, "java") &&
      (j->l.token.kind != TOK_NAME || !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  if (!construct) {
    Lexer look;
    const char *name = sdk_call(j, "java.math.RoundingMode", &look);
    if (name && !strcmp(name, "valueOf")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->big_numbers = 1;
      write_word(j, "$roundingMode");
      argument_list(
          j, format(j, "%s()", sdk_enum_member(j, "java.math.RoundingMode", "values")));
      return "java.math.RoundingMode";
    }
  }
  for (int kind = 0; kind < 3; kind++) {
    int decimal = kind == 1, context = kind == 2;
    const char *owner = context   ? "java.math.MathContext"
                        : decimal ? "java.math.BigDecimal"
                                  : "java.math.BigInteger";
    const char *type = context   ? "$MathContext"
                       : decimal ? "$BigDecimal"
                                 : "$BigInteger";
    Lexer look = j->l;
    int constant = -1;
    if (construct) {
      lex_next(&look);
      if (look.token.kind != TOK_NAME) {
        return NULL;
      }
      Name *import = lookup(j->declared_types, look.token.text);
      if (import) {
        if (!import->type || strcmp(import->type, owner)) {
          continue;
        }
        lex_next(&look);
      } else if (!token_take(&look, "java") || !token_take(&look, ".") ||
                 !token_take(&look, "math") || !token_take(&look, ".") ||
                 !token_take(&look, owner + 10)) {
        continue;
      }
      if (!token_is(&look, "(")) {
        continue;
      }
    } else {
      const char *member = sdk_member(j, owner, &look);
      if (!member) {
        continue;
      }
      if (context) {
        if (!strcmp(member, "DECIMAL32")) {
          constant = 7;
        } else if (!strcmp(member, "DECIMAL64")) {
          constant = 16;
        } else if (!strcmp(member, "DECIMAL128")) {
          constant = 34;
        } else if (!strcmp(member, "UNLIMITED")) {
          constant = 0;
        } else {
          continue;
        }
      } else if (!strcmp(member, "ONE")) {
        constant = 1;
      } else if (!strcmp(member, "TWO")) {
        constant = 2;
      } else if (!strcmp(member, "TEN")) {
        constant = 10;
      } else if (!strcmp(member, "ZERO")) {
        constant = 0;
      } else if (strcmp(member, "valueOf") || !token_is(&look, "(")) {
        continue;
      }
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->big_numbers = 1;
    write_word(j, decimal && !construct && constant < 0 ? "$decimalValue"
                                                        : format(j, "new %s", type));
    if (context) {
      const char *modes =
          format(j, "%s()", sdk_enum_member(j, "java.math.RoundingMode", "values"));
      if (construct) {
        argument_list(j, modes);
      } else {
        write_word(j, format(j, "(%s,%d,%s)", modes, constant,
                             sdk_enum_member(j, "java.math.RoundingMode",
                                             constant ? "HALF_EVEN" : "HALF_UP")));
      }
    } else if (constant >= 0) {
      write_word(j, format(j, "(%d)", constant));
    } else {
      arguments(j);
    }
    return owner;
  }
  return NULL;
}

static const char big_number_support[] =
    "function $absBig(n:bigint):bigint{return n<0n?-n:n;} "
    "function $ten(n:number):bigint{return 10n**BigInt(n);} "
    "function $arithmetic():never{throw new Error('ArithmeticException');} "
    "function $quotient(x:bigint,y:bigint,mode:any):bigint{ "
    "if(y===0n)$arithmetic(); "
    "let q=x/y,r=$absBig(x%y); "
    "let m=typeof mode==='number'?mode:mode.ordinal(); "
    "if(m<0||m>7)throw new Error('IllegalArgumentException'); "
    "if(r===0n)return q; "
    "if(m===7)$arithmetic(); "
    "let neg=(x<0n)!==(y<0n),half=2n*r-$absBig(y); "
    "let "
    "up=m===0||(m===2&&!neg)||(m===3&&neg)||(m>=4&&(half>0n||(half===0n&&(m===4||(m==="
    "6&&q%2n!==0n))))); "
    "return up?q+(neg?-1n:1n):q; "
    "} "
    "function $gcd(x:bigint,y:bigint):bigint{while(y!==0n){let r=x%y;x=y;y=r;}return "
    "$absBig(x);} "
    "function $bigHash(x:bigint):number{ "
    "let n=$absBig(x),p=1,h=0; "
    "while(n!==0n){h=(h+Math.imul(Number(n&4294967295n),p))|0;p=Math.imul(p,31);n=n>>"
    "32n;} "
    "return x<0n?(-h)|0:h; "
    "} "
    "class $BigInteger{ "
    "v:bigint; "
    "constructor(x:any,radix?:any,offset?:number,length?:number){ "
    "if(Array.isArray(x)||Array.isArray(radix)){ "
    "let "
    "signed=Array.isArray(x),bytes=signed?x:radix,off=signed?radix:offset,len=signed?"
    "offset:length; "
    "if(off===undefined){off=0;len=bytes.length;} "
    "if(off<0||len<0||off+len>bytes.length)throw new "
    "Error('IndexOutOfBoundsException'); "
    "if(signed&&len===0)throw new Error('NumberFormatException'); "
    "let n=signed&&(bytes[off]&128)!==0?-1n:0n; "
    "for(let i=off;i<off+len;i++)n=n*256n+BigInt(bytes[i]&255); "
    "if(!signed&&(x< -1||x>1||(x===0&&n!==0n)))throw new "
    "Error('NumberFormatException'); "
    "this.v=!signed&&x<0?-n:n; "
    "}else{ "
    "if(radix===undefined)radix=10; "
    "if(typeof x!=='string'){this.v=BigInt(x);}else{ "
    "let neg=x.startsWith('-'),i=neg||x.startsWith('+')?1:0,n=0n; "
    "if(radix<2||radix>36||i===x.length)throw new Error('NumberFormatException'); "
    "for(;i<x.length;i++){ "
    "let d='0123456789abcdefghijklmnopqrstuvwxyz'.indexOf(x.charAt(i).toLowerCase()); "
    "if(d<0||d>=radix)throw new Error('NumberFormatException'); "
    "n=n*BigInt(radix)+BigInt(d);} "
    "this.v=neg?-n:n;}} "
    "} "
    "toByteArray():number[]{let n=this.v,a:number[]=[],size=(this.bitLength()>>3)+1; "
    "for(let i=size-1;i>=0;i--){a[i]=Number(BigInt.asIntN(8,n));n=n>>8n;}return a; "
    "} "
    "toString(radix:number=10):string{return "
    "this.v.toString(radix<2||radix>36?10:radix);} "
    "signum():number{return this.v<0n?-1:this.v>0n?1:0;} "
    "hashCode():number{return $bigHash(this.v);} "
    "abs():$BigInteger{return new $BigInteger($absBig(this.v));} "
    "negate():$BigInteger{return new $BigInteger(-this.v);} "
    "compareTo(b:$BigInteger):number{return this.v<b.v?-1:this.v>b.v?1:0;} "
    "equals(b:any):boolean{return b instanceof $BigInteger&&this.v===b.v;} "
    "min(b:$BigInteger):$BigInteger{return this.v<=b.v?this:b;} "
    "max(b:$BigInteger):$BigInteger{return this.v>=b.v?this:b;} "
    "add(b:$BigInteger):$BigInteger{return new $BigInteger(this.v+b.v);} "
    "subtract(b:$BigInteger):$BigInteger{return new $BigInteger(this.v-b.v);} "
    "multiply(b:$BigInteger):$BigInteger{return new $BigInteger(this.v*b.v);} "
    "parallelMultiply(b:$BigInteger):$BigInteger{return this.multiply(b);} "
    "divide(b:$BigInteger):$BigInteger{return new "
    "$BigInteger($quotient(this.v,b.v,1));} "
    "remainder(b:$BigInteger):$BigInteger{if(b.v===0n)$arithmetic();return new "
    "$BigInteger(this.v%b.v);} "
    "divideAndRemainder(b:$BigInteger):$BigInteger[]{return "
    "[this.divide(b),this.remainder(b)];} "
    "pow(n:number):$BigInteger{if(n<0)$arithmetic();return new "
    "$BigInteger(this.v**BigInt(n));} "
    "gcd(b:$BigInteger):$BigInteger{return new $BigInteger($gcd(this.v,b.v));} "
    "mod(b:$BigInteger):$BigInteger{if(b.v<=0n)$arithmetic();return new "
    "$BigInteger(((this.v%b.v)+b.v)%b.v);} "
    "modInverse(b:$BigInteger):$BigInteger{ "
    "let x=this.mod(b).v,y=b.v,u=1n,v=0n; "
    "while(y!==0n){let q=x/y,r=x%y,w=u-q*v;x=y;y=r;u=v;v=w;} "
    "if(x!==1n)$arithmetic();return new $BigInteger(u).mod(b);} "
    "modPow(e:$BigInteger,b:$BigInteger):$BigInteger{ "
    "let n=$absBig(e.v),x=e.v<0n?this.modInverse(b).v:this.mod(b).v,r=1n%b.v; "
    "while(n>0n){if(n%2n!==0n)r=(r*x)%b.v;n=n/2n;x=(x*x)%b.v;}return new "
    "$BigInteger(r);} "
    "sqrt():$BigInteger{if(this.v<0n)$arithmetic();let "
    "x=this.v,y=(x+1n)/2n;while(y<x){x=y;y=(x+this.v/x)/2n;}return new "
    "$BigInteger(x);} "
    "sqrtAndRemainder():$BigInteger[]{let q=this.sqrt();return "
    "[q,this.subtract(q.multiply(q))];} "
    "and(b:$BigInteger):$BigInteger{return new $BigInteger(this.v&b.v);} "
    "or(b:$BigInteger):$BigInteger{return new $BigInteger(this.v|b.v);} "
    "xor(b:$BigInteger):$BigInteger{return new $BigInteger(this.v^b.v);} "
    "andNot(b:$BigInteger):$BigInteger{return new $BigInteger(this.v&~b.v);} "
    "not():$BigInteger{return new $BigInteger(~this.v);} "
    "shiftLeft(i:number):$BigInteger{return new $BigInteger(this.v<<BigInt(i));} "
    "shiftRight(i:number):$BigInteger{return new $BigInteger(this.v>>BigInt(i));} "
    "mask(i:number):bigint{if(i<0)$arithmetic();return 1n<<BigInt(i);} "
    "setBit(i:number):$BigInteger{return new $BigInteger(this.v|this.mask(i));} "
    "clearBit(i:number):$BigInteger{return new $BigInteger(this.v&~this.mask(i));} "
    "flipBit(i:number):$BigInteger{return new $BigInteger(this.v^this.mask(i));} "
    "testBit(i:number):boolean{return (this.v&this.mask(i))!==0n;} "
    "bitLength():number{let n=this.v<0n?~this.v:this.v;return "
    "n===0n?0:n.toString(2).length;} "
    "bitCount():number{let "
    "n=this.v<0n?~this.v:this.v,c=0;while(n!==0n){n=n&(n-1n);c++;}return c;} "
    "getLowestSetBit():number{return "
    "this.v===0n?-1:(this.v&-this.v).toString(2).length-1;} "
    "narrow(bits:number,exact:boolean):number{let "
    "n=BigInt.asIntN(bits,this.v);if(exact&&n!==this.v)$arithmetic();return "
    "Number(n);} "
    "intValue():number{return this.narrow(32,false);} "
    "longValue():number{return this.narrow(64,false);} "
    "byteValueExact():number{return this.narrow(8,true);} "
    "shortValueExact():number{return this.narrow(16,true);} "
    "intValueExact():number{return this.narrow(32,true);} "
    "longValueExact():number{return this.narrow(64,true);} "
    "doubleValue():number{return Number(this.v);} "
    "floatValue():number{return Math.fround(this.doubleValue());} "
    "} "
    "class $MathContext{ "
    "p:number;mode:any; "
    "constructor(modes:any[],precision:any,mode?:any){ "
    "if(typeof precision==='string'){ "
    "let parts=precision.split(' '); "
    "if(parts.length!==2||!parts[0].startsWith('precision=')||!parts[1].startsWith('"
    "roundingMode='))throw new Error('IllegalArgumentException'); "
    "let "
    "text=parts[0].substring(10),name=parts[1].substring(13);precision=Number(text); "
    "if(text.length===0||!Number.isInteger(precision))throw new "
    "Error('IllegalArgumentException'); "
    "for(let i=0;i<modes.length;i++)if(modes[i].name()===name)mode=modes[i]; "
    "if(mode===undefined)throw new Error('IllegalArgumentException');} "
    "if(precision<0||precision>2147483647)throw new Error('IllegalArgumentException'); "
    "if(mode===null)throw new "
    "Error('NullPointerException');this.p=precision;this.mode=mode===undefined?modes[4]"
    ":mode;} "
    "getPrecision():number{return this.p;}getRoundingMode():any{return this.mode;} "
    "equals(b:any):boolean{return b instanceof "
    "$MathContext&&b.p===this.p&&b.mode===this.mode;} "
    "toString():string{return 'precision='+this.p+' roundingMode='+this.mode.name();} "
    "} "
    "class $BigDecimal{ "
    "v:bigint;s:number; "
    "constructor(x:any,scale?:any,count?:any,mc?:any){ "
    "if(scale instanceof $MathContext){mc=scale;scale=undefined;} "
    "if(count instanceof $MathContext){mc=count;count=undefined;} "
    "if(Array.isArray(x)){let "
    "off=scale===undefined?0:scale,len=count===undefined?x.length:count; "
    "if(off<0||len<0||off+len>x.length)throw new Error('NumberFormatException'); "
    "let text='';for(let "
    "i=off;i<off+len;i++)text+=String.fromCharCode(x[i]);x=text;scale=undefined;} "
    "if(typeof x==='number'&&scale===undefined){ "
    "if(!Number.isFinite(x))throw new Error('NumberFormatException'); "
    "let "
    "n=0;while(!Number.isInteger(x)){x=x*2;n++;}this.v=BigInt(x)*(5n**BigInt(n));this."
    "s=n; "
    "}else{ "
    "if(x instanceof $BigInteger||typeof x==='bigint'||scale!==undefined){this.v=x "
    "instanceof $BigInteger?x.v:BigInt(x);this.s=scale===undefined?0:scale;}else{ "
    "let t=String(x).toLowerCase(),i=t.indexOf('e'),e=0; "
    "if(i>=0){let "
    "exp=t.substring(i+1);e=Number(exp);if(!Number.isInteger(e)||exp.length===0)throw "
    "new Error('NumberFormatException');t=t.substring(0,i);} "
    "let p=t.indexOf('.');this.s=(p<0?0:t.length-p-1)-e; "
    "if(p>=0)t=t.substring(0,p)+t.substring(p+1); "
    "this.v=new $BigInteger(t).v;}} "
    "if(mc!==undefined){let rounded=this.round(mc);this.v=rounded.v;this.s=rounded.s;} "
    "} "
    "scale():number{return this.s;} "
    "precision():number{return String($absBig(this.v)).length;} "
    "signum():number{return this.v<0n?-1:this.v>0n?1:0;} "
    "unscaledValue():$BigInteger{return new $BigInteger(this.v);} "
    "hashCode():number{return ($bigHash(this.v)*31+this.s)|0;} "
    "round(mc?:any):$BigDecimal{ "
    "if(mc===undefined||mc.p===0)return this; "
    "let "
    "r:$BigDecimal=this,drop=r.precision()-mc.p;while(drop>0){r=r.setScale(r.s-drop,mc."
    "mode);drop="
    "r.precision()-mc.p;}return r;} "
    "abs(mc?:any):$BigDecimal{return new "
    "$BigDecimal($absBig(this.v),this.s).round(mc);} "
    "negate(mc?:any):$BigDecimal{return new $BigDecimal(-this.v,this.s).round(mc);} "
    "plus(mc?:any):$BigDecimal{return this.round(mc);} "
    "ulp():$BigDecimal{return new $BigDecimal(1n,this.s);} "
    "aligned(s:number):bigint{return this.v*$ten(s-this.s);} "
    "add(b:$BigDecimal,mc?:any):$BigDecimal{let s=Math.max(this.s,b.s);return new "
    "$BigDecimal(this.aligned(s)+b.aligned(s),s).round(mc);} "
    "subtract(b:$BigDecimal,mc?:any):$BigDecimal{return this.add(b.negate(),mc);} "
    "multiply(b:$BigDecimal,mc?:any):$BigDecimal{return new "
    "$BigDecimal(this.v*b.v,this.s+b.s).round(mc);} "
    /* Compare against the squared midpoint to avoid binary rounding. */
    "sqrt(mc:$MathContext):$BigDecimal{ "
    "if(this.v<0n)$arithmetic(); "
    "let preferred=(this.s-this.s%2)/2; "
    "if(this.v===0n)return new $BigDecimal(0n,preferred); "
    "let exponent=Math.floor((this.precision()-this.s-1)/2); "
    "let scale=mc.p===0?Math.ceil(this.s/2):mc.p-1-exponent; "
    "let "
    "shift=2*scale-this.s,num=this.v*$ten(Math.max(0,shift)),den=$ten(Math.max(0,-"
    "shift)); "
    "let q=new $BigInteger(num/den).sqrt().v; "
    "if(q*q*den===num){let exact=new $BigDecimal(q,scale).stripTrailingZeros(); "
    "return exact.setScale(Math.max(exact.s,Math.min(preferred,scale)));} "
    "let mode=mc.mode.ordinal();if(mc.p===0||mode===7)$arithmetic(); "
    "let mid=2n*q+1n,delta=4n*num-den*mid*mid; "
    "if(mode===0||mode===2||(mode>=4&&(delta>0n||(delta===0n&&(mode===4||(mode===6&&q%"
    "2n!==0n))))))q=q+1n; "
    "return new $BigDecimal(q,scale).round(mc);} "
    "pow(n:number,mc?:any):$BigDecimal{ "
    "if(mc!==undefined&&mc.p>0){let digits=String(Math.abs(n)).length; "
    "if(digits>mc.p||Math.abs(n)>999999999)$arithmetic();let "
    "work={p:mc.p+digits+1,mode:mc.mode}; "
    "let q=new $BigDecimal(1n,0),bits=Math.abs(n).toString(2); "
    "for(let "
    "i=0;i<bits.length;i++){if(i>0)q=q.multiply(q,work);if(bits.charAt(i)==='1')q=q."
    "multiply(this,work);} "
    "if(n<0){let extra=new $MathContext([],work.p,work.mode);q=new "
    "$BigDecimal(1n,0).divide(q,extra);}return q.round(mc);} "
    "if(n<0||n>999999999)$arithmetic();return new "
    "$BigDecimal(this.v**BigInt(n),this.s*n);} "
    "compareTo(b:$BigDecimal):number{return this.subtract(b).signum();} "
    "equals(b:any):boolean{return b instanceof "
    "$BigDecimal&&this.s===b.s&&this.v===b.v;} "
    "min(b:$BigDecimal):$BigDecimal{return this.compareTo(b)<=0?this:b;} "
    "max(b:$BigDecimal):$BigDecimal{return this.compareTo(b)>=0?this:b;} "
    "setScale(s:number,mode:any=7):$BigDecimal{return new "
    "$BigDecimal(s>=this.s?this.aligned(s):$quotient(this.v,$ten(this.s-s),mode),s);} "
    "scaleByPowerOfTen(n:number):$BigDecimal{return new $BigDecimal(this.v,this.s-n);} "
    "movePointLeft(n:number):$BigDecimal{let x=this.scaleByPowerOfTen(-n);return "
    "x.s<0&&n!==0?x.setScale(0):x;} "
    "movePointRight(n:number):$BigDecimal{return this.movePointLeft(-n);} "
    "stripTrailingZeros():$BigDecimal{let n=this.v,s=this.s;if(n===0n)return new "
    "$BigDecimal(0n,0);while(n%10n===0n){n=n/10n;s--;}return new $BigDecimal(n,s);} "
    "divide(b:$BigDecimal,scale?:any,mode?:any):$BigDecimal{ "
    "let s=this.s-b.s;if(b.v===0n)$arithmetic(); "
    "if(scale instanceof $MathContext){let mc=scale; "
    "if(mc.p===0||this.v===0n)return this.divide(b); "
    "let "
    "d=this.precision()-b.precision(),a=$absBig(this.v)*$ten(Math.max(0,-d)),den=$"
    "absBig(b.v)*$ten(Math.max(0,d)); "
    "let target=s+mc.p-d-(a>=den?1:0),q=this.divide(b,target,mc.mode).round(mc); "
    "if(q.s>s&&q.multiply(b).compareTo(this)===0)q=q.setScale(Math.max(s,q."
    "stripTrailingZeros().s));return q;} "
    "if(scale!==undefined){if(mode===undefined){mode=scale;scale=this.s;} "
    "let d=scale-s;return new "
    "$BigDecimal($quotient(this.v*$ten(Math.max(0,d)),b.v*$ten(Math.max(0,-d)),mode),"
    "scale);} "
    "let g=$gcd(this.v,b.v),n=this.v/g,d=b.v/g; "
    "if(d<0n){n=-n;d=-d;} "
    "while(d%2n===0n){d=d/2n;n=n*5n;s++;} "
    "while(d%5n===0n){d=d/5n;n=n*2n;s++;} "
    "if(d!==1n)$arithmetic();return new $BigDecimal(n,s);} "
    "divideToIntegralValue(b:$BigDecimal,mc?:any):$BigDecimal{let "
    "q=this.divide(b,0,1),s=this.s-b.s; "
    "if(q.v===0n)return q.setScale(s);let low=q.stripTrailingZeros().s; "
    "if(mc!==undefined&&mc.p>0){let "
    "high=mc.p-q.precision();if(high<low)$arithmetic();s=Math.min(s,high);} "
    "return q.setScale(Math.max(s,low));} "
    "remainder(b:$BigDecimal,mc?:any):$BigDecimal{return "
    "this.subtract(this.divideToIntegralValue(b,mc).multiply(b));} "
    "divideAndRemainder(b:$BigDecimal,mc?:any):$BigDecimal[]{let "
    "q=this.divideToIntegralValue(b,mc);return [q,this.subtract(q.multiply(b))];} "
    "toBigInteger():$BigInteger{return this.setScale(0,1).unscaledValue();} "
    "toBigIntegerExact():$BigInteger{return this.setScale(0).unscaledValue();} "
    "intValue():number{return this.toBigInteger().intValue();} "
    "longValue():number{return this.toBigInteger().longValue();} "
    "byteValueExact():number{return this.toBigIntegerExact().byteValueExact();} "
    "shortValueExact():number{return this.toBigIntegerExact().shortValueExact();} "
    "intValueExact():number{return this.toBigIntegerExact().intValueExact();} "
    "longValueExact():number{return this.toBigIntegerExact().longValueExact();} "
    "doubleValue():number{return Number(this.toString());} "
    "floatValue():number{return Math.fround(this.doubleValue());} "
    "render(plain:boolean,eng:boolean):string{ "
    "let t=String($absBig(this.v)),sign=this.v<0n?'-':'',p=t.length-this.s,e=p-1; "
    "if(plain||(this.s>=0&&e>=-6)){ "
    "if(this.s<=0)return this.v===0n?'0':sign+t+'0'.repeat(-this.s); "
    "if(p<=0)return sign+'0.'+'0'.repeat(-p)+t; "
    "return sign+t.substring(0,p)+'.'+t.substring(p);} "
    "let k=1; "
    "if(eng){let r=((e%3)+3)%3;e-=r;k+=r;if(this.v===0n&&r!==0){e+=3;k=r-2;}} "
    "let "
    "body=k<=0?'0.'+'0'.repeat(1-k):k>=t.length?t+'0'.repeat(k-t.length):t.substring(0,"
    "k)+'.'+t.substring(k); "
    "return sign+body+(e===0?'':'E'+(e>0?'+':'')+e);} "
    "toString():string{return this.render(false,false);} "
    "toPlainString():string{return this.render(true,false);} "
    "toEngineeringString():string{return this.render(false,true);} "
    "} "
    "function $decimalValue(x:number,s?:number):$BigDecimal{return s===undefined?new "
    "$BigDecimal(String(x)):new $BigDecimal(BigInt(x),s);} "
    "function $roundingMode(modes:any[],v:any):any{if(typeof "
    "v==='number'&&v>=0&&v<8)return modes[v]; "
    "for(let i=0;i<modes.length;i++)if(modes[i].name()===v)return modes[i];throw new "
    "Error('IllegalArgumentException');} ";
