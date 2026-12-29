static void text_helpers(Parser *p) {
  if (p->libraries & (TEXT | BYTES | UTF)) {
    emit(p,
         "function $width(r:number):number{return "
         "r<0||r>1114111||(r>=55296&&r<=57343)?-1:r<128?1:r<2048?2:r<65536?3:4;}"
         "function $byteLen(s:any):number{if(typeof s!=='string')return s.length;let "
         "n=0;for(const ch of s)n+=$width(Number(ch.codePointAt(0)));return n;}"
         "function $runeCount(s:string):number{let n=0;for(const ch of s)n++;return n;}"
         "function $decodeRune(s:string,last:boolean):any{if(!s.length)return "
         "[65533,0];let r=0;for(const ch of "
         "s){r=Number(ch.codePointAt(0));if(!last)break;}return [r,$width(r)];}");
  }
  if (p->libraries & TEXT) {
    emit(p,
         "function $offset(s:string,i:number):number{return "
         "i<0?-1:$byteLen(s.slice(0,i));}"
         "function $anyIndex(s:string,set:string,last:boolean):number{let i=0;let "
         "match=-1;for(const ch of "
         "s){if(set.includes(ch)){match=i;if(!last)break;}i+=$width(Number(ch."
         "codePointAt(0)));"
         "}return match;}"
         "function $trimSet(s:string,set:string,left:boolean,right:boolean):string{let "
         "i=0;let "
         "j=s.length;while(left&&i<j&&set.includes(s[i]))i++;while(right&&j>i&&set."
         "includes(s[j-1]))j--;return s.slice(i,j);}"
         "function $cut(s:string,b:string,i:number):any{return "
         "i<0?[s,'',false]:[s.slice(0,i),s.slice(i+b.length),true];}"
         "function $replace(s:string,b:string,c:string,n:number):string{let out='';let "
         "i=0;if(!b.length){if(n!==0){out=c;n--;}for(const ch of "
         "s){out+=ch;if(n!==0){out+=c;n--;}}return out;}while(n!==0){const "
         "k=s.indexOf(b,i);if(k<0)break;out+=s.slice(i,k)+c;i=k+b.length;n--;}return "
         "out+s.slice(i);}"
         "function $split(s:string,b:string,n:number,after:boolean):any{const "
         "out:string[]=[];if(n===0)return $nil($array(out,0,0,''));let "
         "i=0;if(b.length){while(n!==1){const "
         "k=s.indexOf(b,i);if(k<0)break;out.push(s.slice(i,after?k+b.length:k));i=k+b."
         "length;n--;}out.push(s.slice(i));}else{for(const ch of "
         "s){if(n===1){out.push(s.slice(i));break;}out.push(ch);i+=ch.length;n--;}}"
         "return $array(out,null,null,'');}");
  }
  if (p->libraries & BYTES) {
    emit(p, "function $encode(s:string):number[]{const out:number[]=[];for(const ch of "
            "s){const "
            "r=Number(ch.codePointAt(0));if(r<128){out.push(r);continue;}if(r<2048)out."
            "push("
            "192|(r>>6));else{if(r<65536)out.push(224|(r>>12));else{out.push(240|(r>>"
            "18));out.push(128|((r>>12)&63));}out.push(128|((r>>6)&63));}out.push(128|("
            "r&63));}return out;}"
            "function $bytes(s:string):any{return $array($encode(s),null,null,0);}"
            "function $string(a:any):string{if(typeof a==='number')return "
            "String.fromCodePoint($width(a)<0?65533:a);if(typeof a==='string')return "
            "a;let s='';for(let i=0;i<a.length;i++){const x=$read(a,i);const "
            "n=x<128?1:x<194?0:x<224?2:x<240?3:x<245?4:0;if(!n||i+n>a.length)throw "
            "'invalid UTF-8';let r=n===1?x:x&(127>>n);for(let j=1;j<n;j++){const "
            "b=$read(a,++i);if((b&192)!==128)throw 'invalid "
            "UTF-8';r=r*64+(b&63);}if($width(r)!==n)throw 'invalid "
            "UTF-8';s+=String.fromCodePoint(r);}return s;}"
            "function "
            "$matches(a:any,b:any,i:number):boolean{if(i<0||i+b.length>a.length)return "
            "false;for(let k=0;k<b.length;k++)if($read(a,i+k)!==$read(b,k))return "
            "false;return true;}"
            "function $findBytes(a:any,b:any,start:number,last:boolean):number{const "
            "end=a.length-b.length;for(let i=start;i<=end;i++){const "
            "k=last?end-i:i;if($matches(a,b,k))return k;}return -1;}");
  }
}
