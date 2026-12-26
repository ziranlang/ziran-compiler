/* Heap views share storage, but each has a private mark, position and limit. */
static const char *buffer_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *types[] = {"Byte", "Char", "Short", "Int", "Float", "Double", NULL};
  if (!token_is(&j->l, "java") && !strstr(j->l.token.text, "Buffer")) {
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

static const char buffer_support[] =
    "class $HeapBuffer { kind:string; "
    "data:number[];off:number;cap:number;pos:number;lim:number;saved:number;ro:boolean;"
    "constructor(t:string,a:number[],o:number,c:number,p:number,l:number,m:number,r:"
    "boolean){this.kind=t;this.data=a;this.off=o;this.cap=c;this.pos=p;this.lim=l;this."
    "saved=m;this.ro=r;}"
    "capacity():number{return this.cap;}remaining():number{return "
    "this.lim-this.pos;}hasRemaining():boolean{return this.pos<this.lim;}"
    "position(...args:number[]):any {if(args.length===0)return this.pos;const "
    "p=args[0];if(p<0||p>this.lim)throw new "
    "Error('IllegalArgumentException');this.pos=p;if(this.saved>p)this.saved=-1;return "
    "this;}"
    "limit(...args:number[]):any {if(args.length===0)return this.lim;const "
    "l=args[0];if(l<0||l>this.cap)throw new "
    "Error('IllegalArgumentException');this.lim=l;if(this.pos>l)this.pos=l;if(this."
    "saved>l)this.saved=-1;return this;}"
    "mark():$HeapBuffer{this.saved=this.pos;return "
    "this;}reset():$HeapBuffer{if(this.saved<0)throw new "
    "Error('InvalidMarkException');this.pos=this.saved;return this;}"
    "rewind():$HeapBuffer{this.pos=0;this.saved=-1;return "
    "this;}clear():$HeapBuffer{this.lim=this.cap;return "
    "this.rewind();}flip():$HeapBuffer{this.lim=this.pos;return this.rewind();}"
    "writable():void{if(this.ro)throw new "
    "Error('ReadOnlyBufferException');}array():number[]{this.writable();return "
    "this.data;}arrayOffset():number{this.writable();return "
    "this.off;}hasArray():boolean{return !this.ro;}isReadOnly():boolean{return "
    "this.ro;}isDirect():boolean{return false;}"
    "duplicate():$HeapBuffer{return new "
    "$HeapBuffer(this.kind,this.data,this.off,this.cap,this.pos,this.lim,this.saved,"
    "this.ro);}asReadOnlyBuffer():$HeapBuffer{const "
    "b=this.duplicate();b.ro=true;return b;}"
    "check(p:number,n:number,l:number):void {if(p<0||n<0||p+n>l)throw new "
    "Error('IndexOutOfBoundsException');}"
    "slice(...args:number[]):$HeapBuffer{const "
    "p=args.length===0?this.pos:args[0];const "
    "n=args.length===0?this.remaining():args[1];this.check(p,n,this.lim);return new "
    "$HeapBuffer(this.kind,this.data,this.off+p,n,0,n,-1,this.ro);}"
    "compact():$HeapBuffer{this.writable();const n=this.remaining();for(let "
    "i=0;i<n;i++)this.data[this.off+i]=this.data[this.off+this.pos+i];this.clear();"
    "this.pos=n;return this;}"
    "index(p:number,n:number,relative:boolean,write:boolean):number "
    "{if(relative&&n>this.remaining())throw new "
    "Error(write?'BufferOverflowException':'BufferUnderflowException');this.check(p,n,"
    "this.lim);return this.off+p;}"
    "get(...args:any[]):any {if(args.length===0){const "
    "i=this.index(this.pos,1,true,false);this.pos++;return "
    "this.data[i];}if(args.length===1&&typeof args[0]==='number')return "
    "this.data[this.index(args[0],1,false,false)];return this.transfer(args,false);}"
    "put(...args:any[]):$HeapBuffer{this.writable();const "
    "n=args.length;if(n<=2&&typeof args[n-1]==='number'){const "
    "i=this.index(n===1?this.pos:args[0],1,n===1,true);this.data[i]=args[n-1];if(n===1)"
    "this.pos++;return this;}return this.transfer(args,true);}"
    /* Snapshot overlapping ranges before modifying either view's cursor. */
    "transfer(args:any[],write:boolean):$HeapBuffer{const "
    "relative=args.length%2===1;const k=relative?0:1;const a=args[k];const buffer=a "
    "instanceof $HeapBuffer;if(buffer&&relative&&a===this)throw new "
    "Error('IllegalArgumentException');const part=args.length>2;const "
    "start=part?args[k+1]:buffer?a.pos:0;const "
    "n=part?args[k+2]:buffer?a.remaining():a.length;this.check(start,n,buffer?a.lim:a."
    "length);const x=this.index(relative?this.pos:args[0],n,relative,write);const "
    "y=buffer?a.off+start:start;const data=buffer?a.data:a;const "
    "tmp:number[]=[];for(let "
    "i=0;i<n;i++)tmp.push(write?data[y+i]:this.data[x+i]);for(let "
    "i=0;i<n;i++){if(write)this.data[x+i]=tmp[i];else "
    "data[y+i]=tmp[i];}if(relative){this.pos+=n;if(buffer)a.pos+=n;}return this;}"
    "mismatch(b:$HeapBuffer):number {const n=this.remaining();const "
    "m=b.remaining();for(let i=0;i<n&&i<m;i++){const "
    "x=this.data[this.off+this.pos+i];const "
    "y=b.data[b.off+b.pos+i];if(x!==y&&(x===x||y===y))return i;}return "
    "n===m?-1:n<m?n:m;}"
    "equals(v:any):boolean{return v instanceof "
    "$HeapBuffer&&this.kind===v.kind&&this.mismatch(v)===-1;}"
    "compareTo(b:$HeapBuffer):number{const i=this.mismatch(b);if(i<0)return "
    "0;if(i===this.remaining()||i===b.remaining())return "
    "this.remaining()-b.remaining();const x=this.data[this.off+this.pos+i];const "
    "y=b.data[b.off+b.pos+i];if(this.kind==='Byte'||this.kind==='Short'||this.kind==='"
    "Char')return x-y;return x!==x||x>y?1:-1;}"
    "hashCode():number{let h=1;for(let i=this.lim-1;i>=this.pos;i--){const "
    "x=this.data[this.off+i];h=(31*h+(x>2147483647?2147483647:x< "
    "-2147483648?-2147483648:x|0))|0;}return h;}"
    "toString():string{if(this.kind==='Char'){let s='';for(let "
    "i=this.pos;i<this.lim;i++)s+=String.fromCharCode(this.data[this.off+i]);return "
    "s;}return 'java.nio.Heap'+this.kind+'Buffer'+(this.ro?'R':'')+'[pos='+this.pos+' "
    "lim='+this.lim+' cap='+this.cap+']';}} "
    "function $heapBuffer(t:string,allocate:boolean,p:any[]):$HeapBuffer{const "
    "a:number[]=allocate?[]:p[0];if(allocate){if(p[0]<0)throw new "
    "Error('IllegalArgumentException');for(let i=0;i<p[0];i++)a.push(0);}const "
    "start=p.length===3?p[1]:0;const "
    "n=p.length===3?p[2]:a.length;if(start<0||n<0||start+n>a.length)throw new "
    "Error('IndexOutOfBoundsException');return new "
    "$HeapBuffer(t,a,0,a.length,start,start+n,-1,false);} ";
