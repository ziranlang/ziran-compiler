/* Heap views share storage, but each has a private mark, position and limit. */
static const char *buffer_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer order;
  const char *field = sdk_member(j, "java.nio.ByteOrder", &order);
  if (field && (!strcmp(field, "BIG_ENDIAN") || !strcmp(field, "LITTLE_ENDIAN") ||
                !strcmp(field, "nativeOrder"))) {
    while (j->l.token.start < order.token.start) {
      next(j);
    }
    if (!strcmp(field, "nativeOrder")) {
      expect(j, "(");
      expect(j, ")");
      write_word(j, "$nativeOrder()");
    } else {
      write_word(j, format(j, "'%s'", field));
    }
    j->buffers = 1;
    return "java.nio.ByteOrder";
  }
  const char *types[] = {"Byte", "Char",  "Short",  "Int",
                         "Long", "Float", "Double", NULL};
  /* Android callback signatures can bind a fully qualified buffer name to
   * an internal alias. sdk_call resolves that alias back to the SDK owner. */
  if (!token_is(&j->l, "java") && !strstr(j->l.token.text, "Buffer") &&
      !lookup(j->declared_types, j->l.token.text)) {
    return NULL;
  }
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "java.nio.%sBuffer", types[i]);
    const char *name = sdk_call(j, owner, &look);
    if (!name || (strcmp(name, "allocate") && strcmp(name, "wrap"))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    expect(j, "(");
    write_word(j, format(j, "$heapBuffer('%s',%s,[", types[i],
                         !strcmp(name, "allocate") ? "true" : "false"));
    int argc = 0;
    do {
      if (argc) {
        write_word(j, ",");
      }
      expression(j, NULL);
      argc++;
    } while (take(j, ","));
    if (argc != 1 && (argc != 3 || strcmp(name, "wrap"))) {
      error(j, "unsupported buffer factory");
    }
    expect(j, ")");
    write_word(j, "])");
    j->buffers = 1;
    return owner;
  }
  return NULL;
}

/* Reuse the portable DataView conversions on a single element at a time.
 * Byte offsets are physical. Cursors and bounds use logical elements. */
static const char buffer_support[] =
    "function $nativeOrder():string{const a=new Uint16Array(1);a[0]=1;return new "
    "Uint8Array(a.buffer)[0]===1?'LITTLE_ENDIAN':'BIG_ENDIAN';}class $HeapBuffer { "
    "kind:string;seq:any=null;stride:number;endian:string; "
    "data:number[];off:number;cap:number;pos:number;lim:number;saved:number;ro:boolean;"
    "constructor(t:string,a:number[],o:number,c:number,p:number,l:number,m:number,r:"
    "boolean){this.stride=1;this.endian=t==='Byte'?'BIG_ENDIAN':$nativeOrder();this."
    "kind=t;this.data=a;this.off=o;this.cap=c;this.pos=p;this.lim=l;this.saved=m;this."
    "ro=r;}order(...a:string[]):any{if(a.length===0)return "
    "this.endian;this.endian=a[0]==='BIG_ENDIAN'?'BIG_ENDIAN':'LITTLE_ENDIAN';return "
    "this;}load(p:number):number{if(this.seq!==null)return typeof "
    "this.seq==='string'?this.seq.charCodeAt(this.off+p):this.seq.charAt(this.off+p);"
    "if(this.stride===1)return this.data[this.off+p];return "
    "this.codec(this.kind,this.off+p*this.stride,this.stride,false,0);}store(p:number,"
    "v:number):void{if(this.kind==='Long'&&!Number.isSafeInteger(v))throw new "
    "Error('long outside exact numeric "
    "range');if(this.stride===1)this.data[this.off+p]=v;else "
    "this.codec(this.kind,this.off+p*this.stride,this.stride,true,v);}view(t:string,n:"
    "number):$HeapBuffer{const size=Math.floor(this.remaining()/n);const b=new "
    "$HeapBuffer(t,this.data,this.off+this.pos,size,0,size,-1,this.ro);b.stride=n;b."
    "endian=this.endian;return "
    "b;}access(t:string,n:number,w:boolean,a:number[]):any{if(w)this.writable();const "
    "rel=a.length===(w?1:0);const p=this.index(rel?this.pos:a[0],n,rel,w);const "
    "v=this.codec(t,this.off+p,n,w,w?a[a.length-1]:0);if(rel)this.pos+=n;return "
    "w?this:v;}codec(t:string,p:number,n:number,w:boolean,v:number):number{const "
    "d:any=new DataView(new ArrayBuffer(n));const "
    "le=this.endian==='LITTLE_ENDIAN';if(!w)for(let "
    "i=0;i<n;i++)d.setInt8(i,this.data[p+i]);if(t==='Short'){if(!w)return "
    "d.getInt16(0,le);d.setInt16(0,v,le);}else if(t==='Char'){if(!w)return "
    "d.getUint16(0,le);d.setUint16(0,v,le);}else if(t==='Int'){if(!w)return "
    "d.getInt32(0,le);d.setInt32(0,v,le);}else if(t==='Float'){if(!w)return "
    "d.getFloat32(0,le);d.setFloat32(0,v,le);}else if(t==='Double'){if(!w)return "
    "d.getFloat64(0,le);d.setFloat64(0,v,le);}else {const hi=le?4:0;const "
    "lo=4-hi;if(!w)v=d.getInt32(hi,le)*4294967296+d.getUint32(lo,le);if(!Number."
    "isSafeInteger(v))throw new Error('long outside exact numeric range');if(!w)return "
    "v;d.setInt32(hi,Math.floor(v/4294967296),le);d.setUint32(lo,v,le);}for(let "
    "i=0;i<n;i++)this.data[p+i]=d.getInt8(i);return "
    "v;}asShortBuffer():$HeapBuffer{return "
    "this.view('Short',2);}getShort(...a:number[]):number{return "
    "this.access('Short',2,false,a);}putShort(...a:number[]):$HeapBuffer{return "
    "this.access('Short',2,true,a);}asCharBuffer():$HeapBuffer{return "
    "this.view('Char',2);}getChar(...a:number[]):number{return "
    "this.access('Char',2,false,a);}putChar(...a:number[]):$HeapBuffer{return "
    "this.access('Char',2,true,a);}asIntBuffer():$HeapBuffer{return "
    "this.view('Int',4);}getInt(...a:number[]):number{return "
    "this.access('Int',4,false,a);}putInt(...a:number[]):$HeapBuffer{return "
    "this.access('Int',4,true,a);}asFloatBuffer():$HeapBuffer{return "
    "this.view('Float',4);}getFloat(...a:number[]):number{return "
    "this.access('Float',4,false,a);}putFloat(...a:number[]):$HeapBuffer{return "
    "this.access('Float',4,true,a);}asDoubleBuffer():$HeapBuffer{return "
    "this.view('Double',8);}getDouble(...a:number[]):number{return "
    "this.access('Double',8,false,a);}putDouble(...a:number[]):$HeapBuffer{return "
    "this.access('Double',8,true,a);}asLongBuffer():$HeapBuffer{return "
    "this.view('Long',8);}getLong(...a:number[]):number{return "
    "this.access('Long',8,false,a);}putLong(...a:number[]):$HeapBuffer{return "
    "this.access('Long',8,true,a);}capacity():number{return "
    "this.cap;}remaining():number{return "
    "this.lim-this.pos;}hasRemaining():boolean{return "
    "this.pos<this.lim;}position(...args:number[]):any {if(args.length===0)return "
    "this.pos;const p=args[0];if(p<0||p>this.lim)throw new "
    "Error('IllegalArgumentException');this.pos=p;if(this.saved>p)this.saved=-1;return "
    "this;}limit(...args:number[]):any {if(args.length===0)return this.lim;const "
    "l=args[0];if(l<0||l>this.cap)throw new "
    "Error('IllegalArgumentException');this.lim=l;if(this.pos>l)this.pos=l;if(this."
    "saved>l)this.saved=-1;return this;}mark():$HeapBuffer{this.saved=this.pos;return "
    "this;}reset():$HeapBuffer{if(this.saved<0)throw new "
    "Error('InvalidMarkException');this.pos=this.saved;return "
    "this;}rewind():$HeapBuffer{this.pos=0;this.saved=-1;return "
    "this;}clear():$HeapBuffer{this.lim=this.cap;return "
    "this.rewind();}flip():$HeapBuffer{this.lim=this.pos;return "
    "this.rewind();}writable():void{if(this.ro)throw new "
    "Error('ReadOnlyBufferException');}array():number[]{if(this.seq!==null||this."
    "stride>1)throw new Error('UnsupportedOperationException');this.writable();return "
    "this.data;}arrayOffset():number{if(this.seq!==null||this.stride>1)throw new "
    "Error('UnsupportedOperationException');this.writable();return "
    "this.off;}hasArray():boolean{return "
    "!this.ro&&this.stride===1;}isReadOnly():boolean{return "
    "this.ro;}isDirect():boolean{return "
    "false;}copy(p:number,n:number,pos:number,l:number,m:number):$HeapBuffer{const "
    "b=new "
    "$HeapBuffer(this.kind,this.data,this.off+p*this.stride,n,pos,l,m,this.ro);b.seq="
    "this.seq;b.stride=this.stride;if(this.kind!=='Byte')b.endian=this.endian;return "
    "b;}duplicate():$HeapBuffer{return "
    "this.copy(0,this.cap,this.pos,this.lim,this.saved);}asReadOnlyBuffer():$"
    "HeapBuffer{const b=this.duplicate();b.ro=true;return "
    "b;}check(p:number,n:number,l:number):void {if(p<0||n<0||p+n>l)throw new "
    "Error('IndexOutOfBoundsException');}slice(...args:number[]):$HeapBuffer{const "
    "p=args.length===0?this.pos:args[0];const "
    "n=args.length===0?this.remaining():args[1];this.check(p,n,this.lim);return "
    "this.copy(p,n,0,n,-1);}"
    /* Heap storage starts on an eight-byte boundary. Subviews retain the
     * original displacement, including when no complete unit remains. */
    "alignmentOffset(i:number,u:number):number{if(i<0||u<1||(u&(u-1))!==0)throw new "
    "Error('IllegalArgumentException');if(u>8)throw new "
    "Error('UnsupportedOperationException');return (this.off+i)&(u-1);}"
    "alignedSlice(u:number):$HeapBuffer{const r=this.alignmentOffset(this.pos,u);const "
    "l=r===0?this.pos:this.pos+u-r;const "
    "h=this.lim-this.alignmentOffset(this.lim,u);if(l>this.lim||h<this.pos)return "
    "this.slice(this.pos,0);return this.slice(l,h-l);}"
    "compact():$HeapBuffer{this.writable();const "
    "n=this.remaining();for(let "
    "i=0;i<n*this.stride;i++)this.data[this.off+i]=this.data[this.off+this.pos*this."
    "stride+i];this.clear();this.pos=n;return "
    "this;}index(p:number,n:number,relative:boolean,write:boolean):number "
    "{if(relative&&n>this.remaining())throw new "
    "Error(write?'BufferOverflowException':'BufferUnderflowException');this.check(p,n,"
    "this.lim);return p;}get(...args:any[]):any {if(args.length===0){const "
    "i=this.index(this.pos,1,true,false);const v=this.load(i);this.pos++;return "
    "v;}if(args.length===1&&typeof args[0]==='number')return "
    "this.load(this.index(args[0],1,false,false));return "
    "this.transfer(args,false);}put(...args:any[]):$HeapBuffer{this.writable();const "
    "n=args.length;if(typeof args[0]==='string')return this.text(args);if(n<=2&&typeof "
    "args[n-1]==='number'){const "
    "i=this.index(n===1?this.pos:args[0],1,n===1,true);this.store(i,args[n-1]);if(n==="
    "1)this.pos++;return this;}return this.transfer(args,true);}length():number{return "
    "this.remaining();}"
    "isEmpty():boolean{return !this.hasRemaining();}"
    "charAt(i:number):number{this.check(i,1,this.remaining());return "
    "this.load(this.pos+i);}"
    "subSequence(l:number,h:number):$HeapBuffer{this.check(l,h-l,this.remaining());"
    "return this.copy(0,this.cap,this.pos+l,this.pos+h,-1);}"
    "text(a:any[]):$HeapBuffer{const s=a[0];const l=a.length===3?a[1]:0;const "
    "h=a.length===3?a[2]:s.length;this.check(l,h-l,s.length);this.index(this.pos,h-l,"
    "true,true);for(let "
    "i=l;i<h;i++){this.store(this.pos,s.charCodeAt(i));this.pos++;}return this;}"
    "append(...a:any[]):$HeapBuffer{this.writable();if(typeof a[0]==='number')return "
    "this.put(a[0]);a[0]=a[0]===null?'null':a[0].toString();return this.text(a);}"
    "read(dst:$HeapBuffer):number{if(!this.hasRemaining())return -1;const "
    "n=Math.min(this.remaining(),dst.remaining());if(n>0){if(dst===this)throw new "
    "Error('IllegalArgumentException');dst.put(this.slice(this.pos,n));this.pos+=n;}"
    "return n;}"
    "transfer(args:any[],write:boolean):$HeapBuffer{const "
    "relative=args.length%2===1;const k=relative?0:1;const a=args[k];const buffer=a "
    "instanceof $HeapBuffer;if(buffer&&relative&&a===this)throw new "
    "Error('IllegalArgumentException');const part=args.length>2;const "
    "start=part?args[k+1]:buffer?a.pos:0;const "
    "n=part?args[k+2]:buffer?a.remaining():a.length;this.check(start,n,buffer?a.lim:a."
    "length);const x=this.index(relative?this.pos:args[0],n,relative,write);const "
    "tmp:number[]=[];for(let "
    "i=0;i<n;i++)tmp.push(write?(buffer?a.load(start+i):a[start+i]):this.load(x+i));"
    "for(let i=0;i<n;i++){if(write)this.store(x+i,tmp[i]);else "
    "a[start+i]=tmp[i];}if(relative){this.pos+=n;if(buffer)a.pos+=n;}return "
    "this;}mismatch(b:$HeapBuffer):number {const n=this.remaining();const "
    "m=b.remaining();for(let i=0;i<n&&i<m;i++){const x=this.load(this.pos+i);const "
    "y=b.load(b.pos+i);if(x!==y&&(x===x||y===y))return i;}return "
    "n===m?-1:n<m?n:m;}equals(v:any):boolean{return v instanceof "
    "$HeapBuffer&&this.kind===v.kind&&this.mismatch(v)===-1;}compareTo(b:$HeapBuffer):"
    "number{const i=this.mismatch(b);if(i<0)return "
    "0;if(i===this.remaining()||i===b.remaining())return "
    "this.remaining()-b.remaining();const x=this.load(this.pos+i);const "
    "y=b.load(b.pos+i);if(this.kind==='Byte'||this.kind==='Short'||this.kind==='Char')"
    "return x-y;return x!==x||x>y?1:-1;}hashCode():number{let h=1;for(let "
    "i=this.lim-1;i>=this.pos;i--){const "
    "x=this.load(i);h=(31*h+(this.kind==='Long'?x|0:x>2147483647?2147483647:x< "
    "-2147483648?-2147483648:x|0))|0;}return "
    "h;}toString():string{if(this.kind==='Char'){let s='';for(let "
    "i=this.pos;i<this.lim;i++)s+=String.fromCharCode(this.load(i));return s;}return "
    "'java.nio.'+(this.stride===1?'Heap'+this.kind+'Buffer'+(this.ro?'R':''):'"
    "ByteBufferAs'+this.kind+'Buffer'+(this.ro?'R':'')+(this.endian==='BIG_ENDIAN'?'B':"
    "'L'))+'[pos='+this.pos+' lim='+this.lim+' cap='+this.cap+']';}} function "
    "$heapBuffer(t:string,allocate:boolean,p:any[]):$HeapBuffer{const "
    "seq=!allocate&&t==='Char'&&!Array.isArray(p[0]);if(seq){const v=p[0];const "
    "size=typeof v==='string'?v.length:v.length();const l=p.length===3?p[1]:0;const "
    "h=p.length===3?p[2]:size;if(l<0||h<l||h>size)throw new "
    "Error('IndexOutOfBoundsException');const b=new "
    "$HeapBuffer(t,[],0,size,l,h,-1,true);b.seq=v;return b;}const "
    "a:number[]=allocate?[]:p[0];if(allocate){if(p[0]<0)throw new "
    "Error('IllegalArgumentException');for(let i=0;i<p[0];i++)a.push(0);}const "
    "start=p.length===3?p[1]:0;const "
    "n=p.length===3?p[2]:a.length;if(start<0||n<0||start+n>a.length)throw new "
    "Error('IndexOutOfBoundsException');return new "
    "$HeapBuffer(t,a,0,a.length,start,start+n,-1,false);} ";
