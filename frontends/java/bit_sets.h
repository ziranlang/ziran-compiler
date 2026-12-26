/* Use pairs of 32-bit words so range masks and carries also work at the
 * sign bit. The backing capacity follows Java's 64-bit word allocation. */
static const char *bit_set_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;
  const char *method = sdk_call(j, "java.util.BitSet", &look);
  if (!method || strcmp(method, "valueOf")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->bits = j->pipelines = 1;
  write_word(j, "$bitsFrom");
  arguments(j);
  return "java.util.BitSet";
}

static const char bit_set_support[] =
    "class $JavaBits { "
    "words:number[]=[];cap:number;sticky:boolean; "
    "constructor(...args:any[]){const n=args.length?args[0]:64;const "
    "sticky=args.length===2?args[1]:args.length>0;if(n<0)throw new "
    "Error('NegativeArraySizeException');this.cap=Math.ceil(n/"
    "64)*64;this.sticky=sticky;} "
    "size():number{return this.cap;} "
    "length():number{let "
    "i=this.words.length-1;while(i>=0&&!this.words[i])i--;if(i<0)return 0;let "
    "n=this.words[i];let count=0;while(n){n=n>>>1;count++;}return 32*i+count;} "
    "cardinality():number{let c=0;for(let i=0;i<this.words.length;i++){let "
    "n=this.words[i];while(n){n=n&(n-1);c++;}}return c;} "
    "isEmpty():boolean{return this.length()===0;} "
    "reserve(end:number):void{if(end>this.cap){this.cap=Math.max(this.cap*2,Math.ceil("
    "end/"
    "64)*64);this.sticky=false;}while(this.words.length*32<end)this.words.push(0);} "
    "range(from:number,end:number):void{if(from<0||from>end)throw new "
    "Error('IndexOutOfBoundsException');} "
    "bit(i:number):boolean{return "
    "i>=0&&i<this.words.length*32&&(this.words[i>>>5]&(1<<(i&31)))!==0;} "
    "get(i:number,...args:number[]):any{this.range(i,args.length?args[0]:i);if(!args."
    "length)return this.bit(i);const end=Math.min(this.length(),args[0]);const b=new "
    "$JavaBits(Math.max(0,end-i));for(let "
    "x=i;x<end;x++)if(this.bit(x))b.set(x-i);return b;} "
    "change(start:number,end:number,op:number):void{this.range(start,end);if(start==="
    "end)return;if(op===0)end=Math.min(end,32*this.words.length);else "
    "this.reserve(end);for(let i=start;i<end;){const j=i>>>5;const "
    "k=Math.min(end,(j+1)*32);const "
    "mask=(-1<<(i&31))&(-1>>>(32-(k-32*j)));this.words[j]=op===0?this.words[j]&~mask:"
    "op===1?this.words[j]|mask:this.words[j]^mask;i=k;}} "
    "set(i:number,...args:any[]):void{const single=!args.length||typeof "
    "args[0]==='boolean';this.change(i,single?i+1:args[0],args.length&&args[args."
    "length-1]===false?0:1);} "
    "clear(...args:number[]):void{if(!args.length)this.words=[];else "
    "this.change(args[0],args.length===1?args[0]+1:args[1],0);} "
    "flip(i:number,...args:number[]):void{this.change(i,args.length?args[0]:i+1,2);} "
    "search(i:number,step:number,want:boolean):number{if(i<(step===1?0:-1))throw new "
    "Error('IndexOutOfBoundsException');const "
    "end=32*this.words.length;if(step<0&&want&&i>=end)i=end-1;while(i>=0&&i<end){if("
    "this.bit(i)===want)return i;i+=step;}return want?-1:i;} "
    "nextSetBit(i:number):number{return "
    "this.search(i,1,true);}nextClearBit(i:number):number{return "
    "this.search(i,1,false);} "
    "previousSetBit(i:number):number{return "
    "this.search(i,-1,true);}previousClearBit(i:number):number{return "
    "this.search(i,-1,false);} "
    "intersects(b:$JavaBits):boolean{for(let "
    "i=0;i<Math.min(this.words.length,b.words.length);i++)if(this.words[i]&b.words[i])"
    "return true;return false;} "
    "combine(b:$JavaBits,op:number):void{if(op>1)this.reserve(b.length());for(let "
    "i=0;i<this.words.length;i++){const x=this.words[i];const "
    "y=i<b.words.length?b.words[i]:0;this.words[i]=op===0?x&y:op===1?x&~y:op===2?x|y:x^"
    "y;}} "
    "and(b:$JavaBits):void{this.combine(b,0);}andNot(b:$JavaBits):void{this.combine(b,"
    "1);}or(b:$JavaBits):void{this.combine(b,2);}xor(b:$JavaBits):void{this.combine(b,"
    "3);} "
    "clone():$JavaBits{if(!this.sticky)this.cap=Math.ceil(this.length()/64)*64;const "
    "b=new "
    "$JavaBits(this.cap,this.sticky);b.words=this.words.slice(0,this.cap/32);return "
    "b;} "
    "equals(b:any):boolean{if(!(b instanceof "
    "$JavaBits)||b.length()!==this.length())return false;const "
    "n=Math.ceil(this.length()/32);for(let "
    "i=0;i<n;i++)if(this.words[i]!==b.words[i])return false;return true;} "
    "hashCode():number{let h=1234;for(let i=0;i<this.words.length;i+=2){const "
    "m=i/2+1;const lo=(this.words[i]>>>0)*m;const "
    "hi=(i+1<this.words.length?this.words[i+1]:0)*m+Math.floor(lo/"
    "4294967296);h=h^lo^hi;}return h;} "
    "toByteArray():number[]{const a:number[]=[];const n=this.length();for(let "
    "i=0;i<n;i+=8)a.push((this.words[i>>>5]>>>(i&31))<<24>>24);return a;} "
    "indices():number[]{const a:number[]=[];for(let "
    "i=this.nextSetBit(0);i>=0;i=this.nextSetBit(i+1))a.push(i);return a;} "
    "toString():string{return '{'+this.indices().join(', ')+'}';}stream():any{return "
    "new $Pipeline('Int','of',this.indices());}} "
    "function $bitsFrom(bytes:any):$JavaBits{const array=Array.isArray(bytes);const "
    "n=array?bytes.length:bytes.remaining();const b=new $JavaBits(0,false);for(let "
    "i=0;i<n;i++){const "
    "v=array?bytes[i]:bytes.get(bytes.position()+i);if(v){b.reserve(i*8+8);b.words[i>>>"
    "2]|=(v&255)<<((i&3)*8);}}b.cap=Math.ceil(b.length()/64)*64;return b;} ";
