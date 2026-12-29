static void float_text_helpers(Parser *p) {
  emit(p,
       "function $parseFloat(input:string,bits:number,fn:string):any{const "
       "nil={nilFlag:true};const bad=[0,$numError(fn,input,'invalid syntax')];const "
       "s=input.toLowerCase();const sign=s[0]==='-'?-1:1;let "
       "i=s[0]==='+'||s[0]==='-'?1:0;const "
       "rest=s.slice(i);if(rest==='inf'||rest==='infinity')return "
       "[sign*Infinity,nil];if(s==='nan')return [NaN,nil];const "
       "hex=rest.startsWith('0x');if(hex)i+=2;let dot=false;let digits=0;let "
       "value=0;let frac=0;let prev=hex;const "
       "alphabet=hex?'0123456789abcdef':'0123456789';for(;i<s.length;i++){const "
       "c=s[i];const "
       "d=alphabet.indexOf(c);if(c==='.'&&!dot){dot=true;prev=false;continue;}if(c==='_"
       "'&&prev&&i+1<s.length&&alphabet.includes(s[i+1])){prev=false;continue;}if(d<0)"
       "break;digits++;prev=true;if(dot)frac+=4;value=value*alphabet.length+d;}if(!"
       "digits)return bad;let exp=0;if(i<s.length||hex){if(s[i]!== "
       "(hex?'p':'e'))return bad;i++;const "
       "neg=s[i]==='-';if(neg||s[i]==='+')i++;prev=false;for(;i<s.length;i++){if(s[i]=="
       "='_'&&prev){prev=false;continue;}const "
       "d='0123456789'.indexOf(s[i]);if(d<0)return "
       "bad;prev=true;exp=exp*10+d;}if(!prev)return bad;if(neg)exp=-exp;}let "
       "v=hex?sign*$math.scale(value,Math.max(-4096,Math.min(4096,exp-frac))):Number(s."
       "split('_').join(''));if(bits==="
       "32)v=Math.fround(v);if(Math.abs(v)===Infinity)return "
       "[v,$numError(fn,input,'value out of range')];return [v,nil];}"
       "function $parseComplex(input:string,bits:number):any{let "
       "s=input;if(s[0]==='('&&s.endsWith(')'))s=s.slice(1,-1);let x=s;let "
       "y='0';if(s.endsWith('i')){s=s.slice(0,-1);let cut=0;for(let "
       "i=1;i<s.length;i++)if((s[i]==='+'||s[i]==='-')&&!'eEpP'.includes(s[i-1])){cut="
       "i;break;}"
       "x=cut?s.slice(0,cut):'0';y=s.slice(cut);"
       "if(cut&&y[0]==='+'&&y[1]!=='+')y=y.slice(1);}"
       "const size=bits===64?32:64;const a=$parseFloat(x,size,'ParseComplex');"
       "const b=$parseFloat(y,size,'ParseComplex');"
       /* Overflow preserves both components. A syntax error in either part
        * takes priority and invalidates the entire complex number. */
       "if((!a[1].nilFlag&&Math.abs(a[0])!==Infinity)||"
       "(!b[1].nilFlag&&Math.abs(b[0])!==Infinity))return "
       "[{real:0,imag:0},$numError('ParseComplex',input,'invalid syntax')];"
       "const err=a[1].nilFlag&&b[1].nilFlag?{nilFlag:true}:"
       "$numError('ParseComplex',input,'value out of range');"
       "return [{real:a[0],imag:b[0]},err];}");
  if ((p->libraries & FLOAT_FORMAT) != FLOAT_FORMAT) {
    return;
  }
  /* frexp gives an exact normalized fraction, including for subnormals.
   * Binary output uses the original format's minimum exponent. Hex output
   * normalizes first and rounds once at the requested nibble boundary. */
  emit(
      p,
      "function $radixFloat(v:number,f:string,prec:number,bits:number):string{"
      "let exp=v===0?0:$math.exponent(v)-1;let m=$math.fraction(v)*2;"
      "if(f==='b'){const width=bits===32?23:52;const min=bits===32?-126:-1022;"
      "const power=(v===0?min:Math.max(exp,min))-width;"
      "return $digits($math.scale(m,exp-power),10)+'p'+(power<0?'':'+')+String(power);}"
      "if(prec>=0&&prec<13){const scale=Math.pow(16,prec);const raw=m*scale;"
      "let whole=Math.floor(raw);const rest=raw-whole;"
      "if(rest>0.5||(rest===0.5&&whole%2===1))whole++;"
      "m=whole/scale;if(m===2){m=1;exp++;}}"
      "let text='0'+f+(m===0?'0':'1');let frac=m-Math.floor(m);"
      "const alphabet=f==='X'?'0123456789ABCDEF':'0123456789abcdef';"
      "if(prec>0||(prec<0&&frac!==0))text+='.';let places=0;"
      "while(frac!==0&&(prec<0||places<prec)){frac*=16;const "
      "d=Math.floor(frac);text+=alphabet[d];frac-=d;places++;}"
      "if(prec>places)text+='0'.repeat(prec-places);"
      "return "
      "text+(f==='X'?'P':'p')+(exp<0?'-':'+')+(Math.abs(exp)<10?'0':'')+String(Math."
      "abs(exp));}");
  emit(p,
       "function "
       "$floatText(x:number,verb:number,prec:number,bits:number):string{if(bits===32)x="
       "Math.fround(x);if(x!==x)return 'NaN';if(Math.abs(x)===Infinity)return "
       "x<0?'-Inf':'+Inf';const sign=x<0||1/x<0?'-':'';const v=Math.abs(x);const "
       "f=$string(verb);if(f==='b'||f==='x'||f==='X')return "
       "sign+$radixFloat(v,f,prec,bits);const "
       "general=f==='g'||f==='G';if(f==='f'&&prec>=0)return "
       "sign+v.toFixed(prec);if(!general&&f!=='e'&&f!=='E'&&f!=='f')return '%'+f;const "
       "n=general&&prec>=0?Math.max(0,prec-1):prec;const "
       "text=n<0?v.toExponential():v.toExponential(n);const "
       "fields=text.split('e');const exp=Number(fields[1]);let "
       "digits=fields[0].split('.').join('');if(general){while(digits.length>1&&digits."
       "endsWith('0'))digits=digits.slice(0,-1);}if(f==='f'||(general&&exp>=-4&&exp<("
       "prec<0?6:Math.max(1,prec)))){if(exp<0)return "
       "sign+'0.'+'0'.repeat(-exp-1)+digits;if(exp+1>=digits.length)return "
       "sign+digits+'0'.repeat(exp+1-digits.length);return "
       "sign+digits.slice(0,exp+1)+'.'+digits.slice(exp+1);}return "
       "sign+digits[0]+(digits.length>1?'.'+digits.slice(1):'')+(f==='G'||f==='E'?'E':'"
       "e')+(exp<0?'-':'+')+(Math.abs(exp)<10?'0':'')+String(Math.abs(exp));}");
}
