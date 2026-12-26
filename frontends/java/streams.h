/* Java binary streams operate on unsigned octets, while array elements
 * are signed bytes. Readers use UTF-16 code units throughout. */
static const char *stream_type(const char *owner) {
  if (strncmp(owner, "java.io.", 8)) {
    return NULL;
  }
  const char *simple = owner + 8;
  static const char *inputs[] = {"ByteArrayInputStream",
                                 "StringReader",
                                 "CharArrayReader",
                                 "BufferedReader",
                                 "BufferedInputStream",
                                 "LineNumberReader",
                                 "PushbackInputStream",
                                 "PushbackReader",
                                 "SequenceInputStream",
                                 "DataInputStream",
                                 "InputStream",
                                 "Reader",
                                 "FilterReader",
                                 "FilterInputStream",
                                 "DataInput",
                                 NULL};
  for (int i = 0; inputs[i]; i++) {
    if (!strcmp(simple, inputs[i])) {
      return "$JavaInput";
    }
  }
  static const char *outputs[] = {"ByteArrayOutputStream",
                                  "StringWriter",
                                  "CharArrayWriter",
                                  "BufferedWriter",
                                  "BufferedOutputStream",
                                  "FilterOutputStream",
                                  "PrintStream",
                                  "PrintWriter",
                                  "DataOutputStream",
                                  "OutputStream",
                                  "Writer",
                                  "DataOutput",
                                  NULL};
  for (int i = 0; outputs[i]; i++) {
    if (!strcmp(simple, outputs[i])) {
      return "$JavaOutput";
    }
  }
  return NULL;
}

static const char input_support[] =
    "class $JavaInput{ "
    "k:string;chars:boolean;closed:boolean=false;src:any=null;second:any=null;data:any="
    "null;pos:number=0;end:number=0;limit:number=0;cache:number[]=[];head:number=0;"
    "saved:number=-1;savedLine:number=0;line:number=0;skipLF:boolean=false;savedLF:"
    "boolean=false;readLimit:number=0;pending:number=-1; "
    "constructor(k:string,...a:any[]){this.k=k;this.chars=k.endsWith('Reader');const "
    "v=a[0]; "
    "if(k==='ByteArrayInputStream'||k==='CharArrayReader'||k==='StringReader'){this."
    "data=v;this.end=v.length;this.saved=0;if(a.length===3){if(k==='CharArrayReader'&&("
    "a[1]<0||a[1]>v.length||a[2]<0))throw new "
    "Error('IllegalArgumentException');this.pos=a[1];this.saved=this.pos;const "
    "end=this.pos+a[2];if(end<this.end)this.end=end;}} "
    "else if(k==='nullReader'||k==='nullInputStream'){this.data=[];} "
    "else{this.src=v;if(k==='SequenceInputStream')this.second=a[1];else "
    "if(this.buffered()||this.pushback()){this.limit=a.length===2?a[1]:this.pushback()?"
    "1:8192;if(this.limit<=0)throw new Error('IllegalArgumentException');}}} "
    "buffered():boolean{return "
    "this.k==='BufferedInputStream'||this.k==='BufferedReader'||this.k==='"
    "LineNumberReader';} "
    "pushback():boolean{return "
    "this.k==='PushbackInputStream'||this.k==='PushbackReader';} "
    "check(){if(this.closed)throw new Error('IOException');} "
    "close(){if(this.k!=='ByteArrayInputStream'&&!this.closed){this.closed=true;if("
    "this.src!==null)this.src.close();if(this.second!==null)this.second.close();if("
    "this.k==='SequenceInputStream'){this.src=null;this.second=null;this.closed=false;}"
    "}} "
    "markSupported():boolean{return "
    "this.buffered()||this.k==='StringReader'||this.k==='CharArrayReader'||this.k==='"
    "ByteArrayInputStream'||(this.k==='DataInputStream'&&this.src.markSupported());} "
    "mark(n:number){if(this.k==='DataInputStream')this.src.mark(n);else "
    "if(this.markSupported()){if(this.chars)this.check();if(n<0&&this.k!=='"
    "CharArrayReader'&&this.chars)throw new "
    "Error('IllegalArgumentException');this.saved=this.buffered()?this.head:this.pos;"
    "this.readLimit=n;this.savedLine=this.line;this.savedLF=this.skipLF;}else "
    "if(this.chars)throw new Error('IOException');} "
    "reset(){this.check();if(this.k==='DataInputStream')this.src.reset();else{if(this."
    "saved<0)throw new "
    "Error('IOException');if(this.buffered())this.head=this.saved;else "
    "this.pos=this.saved;this.line=this.savedLine;this.skipLF=this.savedLF;this."
    "pending=-1;}} "
    "available():number{this.check();if(this.data!==null)return "
    "this.end-this.pos;return "
    "this.cache.length-this.head+(this.src===null?0:this.src.available())+(this."
    "pending<0?0:1);} "
    "ready():boolean{this.check();if(this.k==='StringReader')return "
    "true;if(this.data!==null)return this.pos<this.end;return "
    "this.pending>=0||this.head<this.cache.length||this.src.ready();} "
    "fill(){let "
    "keep=0;if(this.saved>=0){keep=this.head-this.saved;if(keep>=this.readLimit){keep="
    "0;this.saved=-1;}else this.saved=0;} "
    "this.cache=keep===0?[]:this.cache.slice(this.head-keep);this.head=keep;let "
    "length=this.limit;if(length<=keep)length=this.readLimit;const "
    "a:number[]=[];a.length=length-keep;const n=this.src.read(a,0,a.length);for(let "
    "i=0;i<n;i++)this.cache.push(this.chars?a[i]:a[i]&255);} "
    "raw():number{this.check();if(this.pending>=0){let "
    "c=this.pending;this.pending=-1;return c;} "
    "if(this.data!==null){if(this.pos>=this.end)return -1;const i=this.pos++;return "
    "this.k==='StringReader'?this.data.charCodeAt(i):this.chars?this.data[i]:this.data["
    "i]&255;} "
    "if(this.buffered()&&this.head>=this.cache.length)this.fill();if(this.head<this."
    "cache.length)return this.cache[this.head++];if(this.buffered())return -1; "
    "if(this.src===null)return -1;let "
    "v=this.src.read();if(this.k==='SequenceInputStream'&&v<0){this.src.close();this."
    "src=this.second;this.second=null;if(this.src!==null)v=this.src.read();}return v;} "
    "next():number{let "
    "c=this.raw();if(this.skipLF){this.skipLF=false;if(c===10)c=this.raw();}if(this.k=="
    "='LineNumberReader'){if(c===13){this.skipLF=true;c=10;}if(c===10)this.line++;}"
    "return c;} "
    "read(a?:any,o:number=0,n?:number):number{this.check();if(a===undefined)return "
    "this.next();const buf=!Array.isArray(a);const "
    "length=buf?a.remaining():a.length;const count=n===undefined?length:n; "
    "if(o<0||count<0||o+count>length)throw new "
    "Error('IndexOutOfBoundsException');if(count===0)return "
    "this.k==='ByteArrayInputStream'&&this.pos>=this.end?-1:0; "
    "let "
    "i=0;for(;i<count;i++){if(i>0&&this.k==='SequenceInputStream'&&this.available()==="
    "0)break;let v=this.next();if(v<0)break;if(buf)a.put(v);else "
    "a[o+i]=this.chars?v:(v<<24)>>24;}return i===0?-1:i;} "
    "readNBytes(a:any,o?:number,n?:number):any{if(typeof a==='number'){if(a<0)throw "
    "new Error('IllegalArgumentException');const b:number[]=[];while(b.length<a){const "
    "v=this.read();if(v<0)break;b.push((v<<24)>>24);}return b;} "
    "const offset=o as number,count=n as "
    "number;if(offset<0||count<0||offset+count>a.length)throw new "
    "Error('IndexOutOfBoundsException');let i=0;while(i<count){const "
    "got=this.read(a,offset+i,count-i);if(got<0)break;i+=got;}return i;} "
    "readAllBytes():number[]{return this.readNBytes(2147483647);} "
    "skip(n:number):number{this.check();if(this.k==='StringReader'){if(this.pos>=this."
    "end)return 0;const k=n< "
    "-this.pos?-this.pos:n>this.end-this.pos?this.end-this.pos:n;this.pos+=k;return "
    "k;}if(n<0&&this.chars&&this.k!=='CharArrayReader')throw new "
    "Error('IllegalArgumentException');let i=0;while(i<n&&this.read()>=0)i++;return "
    "i;} "
    "skipNBytes(n:number){if(n>0&&this.skip(n)!==n)throw new "
    "Error('EOFException');}skipBytes(n:number):number{return this.skip(n);} "
    "unread(v:any,o:number=0,n?:number){this.check();const a=typeof "
    "v==='number'?[v]:v;const "
    "count=n===undefined?a.length:n;if(count+this.cache.length-this.head>this.limit)"
    "throw new Error('IOException');if(o<0||count<0||o+count>a.length)throw new "
    "Error('IndexOutOfBoundsException');let q:number[]=[];for(let "
    "i=o;i<o+count;i++)q.push(a[i]&(this.chars?65535:255));for(let "
    "i=this.head;i<this.cache.length;i++)q.push(this.cache[i]);this.cache=q;this.head="
    "0;} "
    "readLine():any{let s='';for(;;){let c=this.next();if(c<0){if(s.length===0)return "
    "null;if(this.k==='LineNumberReader')this.line++;return s;}if(c===10)return "
    "s;if(c===13){const x=this.raw();if(x!==10)this.pending=x;return "
    "s;}s+=String.fromCharCode(c);}} "
    "getLineNumber():number{return this.line;}setLineNumber(v:number){this.line=v;} "
    "readUnsignedByte():number{const c=this.read();if(c<0)throw new "
    "Error('EOFException');return c;} "
    "readByte():number{return "
    "(this.readUnsignedByte()<<24)>>24;}readBoolean():boolean{return "
    "this.readUnsignedByte()!==0;} "
    "readUnsignedShort():number{return "
    "this.readUnsignedByte()*256+this.readUnsignedByte();}readShort():number{return "
    "(this.readUnsignedShort()<<16)>>16;}readChar():number{return "
    "this.readUnsignedShort();}readLong():number{return "
    "this.readInt()*4294967296+(this.readInt()>>>0);}readInt():number{return "
    "(this.readUnsignedShort()<<16)|this.readUnsignedShort();} "
    "readFully(a:number[],o:number=0,n:number=a.length){if(this.readNBytes(a,o,n)!==n)"
    "throw new Error('EOFException');} "
    "readUTF():string{const n=this.readUnsignedShort();let s='',i=0;while(i<n){let "
    "c=this.readUnsignedByte();i++;if(c>=128){let "
    "count=c>=192&&c<224?1:c>=224&&c<240?2:0;if(count===0||i+count>n)throw new "
    "Error('UTFDataFormatException');c&=count===1?31:15;while(count>0){let "
    "next=this.readUnsignedByte();if((next&192)!==128)throw new "
    "Error('UTFDataFormatException');c=(c<<6)|(next&63);count--;i++;}}s+=String."
    "fromCharCode(c);}return s;} "
    "transferTo(dst:any):number{let n=0;for(;;){let v=this.read();if(v<0)return "
    "n;dst.write(v);n++;}}} ";
static const char output_support[] =
    "function $utfBytes(text:string,modified:boolean):number[]{let "
    "a:number[]=[];for(let i=0;i<text.length;i++){let "
    "c=text.charCodeAt(i);if(!modified&&c>=55296&&c<57344){const "
    "low=text.charCodeAt(i+1);if(c<56320&&low>=56320&&low<57344){c=65536+(c-55296)*"
    "1024+low-56320;i++;}else c=63;} "
    "if(c<128&&(!modified||c!==0))a.push(c);else{if(c<2048)a.push(192|(c>>6));else{if("
    "c<65536)a.push(224|(c>>12));else{a.push(240|(c>>18));a.push(128|((c>>12)&63));}a."
    "push(128|((c>>6)&63));}a.push(128|(c&63));}}return a;} "
    "function $utfText(bytes:number[]):string{let s='';for(let "
    "i=0;i<bytes.length;i++){let c=bytes[i]&255;if(c>=128){let "
    "n=c>=194&&c<224?1:c>=224&&c<240?2:c>=240&&c<245?3:0;const "
    "min=n===1?128:n===2?2048:65536;c=n===0?65533:c&(n===1?31:n===2?15:7);while(n>0&&i+"
    "1<bytes.length&&(bytes[i+1]&192)===128){c=c*64+(bytes[++i]&63);n--;}if(n!==0||c<"
    "min||c>1114111||(c>=55296&&c<57344))c=65533;}s+=$builderPoint(c);}return s;} "
    "class $JavaOutput{ "
    "k:string;dst:any=null;chars:boolean=false;closed:boolean=false;failed:boolean="
    "false;auto:boolean=false;limit:number=0;count:number=0;bytes:number[]=[];text:$"
    "Builder=new $Builder(); "
    "constructor(k:string,...a:any[]){this.k=k;this.chars=k.endsWith('Writer');if(k==='"
    "ByteArrayOutputStream'||k==='CharArrayWriter'||k==='StringWriter'){if(a.length>0&&"
    "a[0]<0)throw new Error('IllegalArgumentException');}else "
    "if(a.length>0){this.dst=a[0];if(k==='BufferedWriter'||k==='BufferedOutputStream'){"
    "this.limit=a.length>1?a[1]:8192;if(this.limit<1)throw new "
    "Error('IllegalArgumentException');}if(k==='PrintWriter'||k==='PrintStream')this."
    "auto=a.length>1&&a[1];}} "
    "printing():boolean{return this.k==='PrintWriter'||this.k==='PrintStream';} "
    "flushBuffer(){if(this.limit>0&&this.bytes.length>0){this.dst.write(this.bytes,0,"
    "this.bytes.length);this.bytes=[];}} "
    "flush(){if(this.closed){if(this.printing()){this.failed=true;return;}throw new "
    "Error('IOException');}this.flushBuffer();if(this.dst!==null)this.dst.flush();} "
    "close(){if(!this.closed&&this.k!=='ByteArrayOutputStream'&&this.k!=='StringWriter'"
    "&&this.k!=='CharArrayWriter'){this.flush();this.closed=true;if(this.dst!==null)"
    "this.dst.close();}} "
    "checkError():boolean{if(!this.closed)this.flush();return this.failed;} "
    "unit(n:number){if(this.closed){if(this.printing()){this.failed=true;return;}throw "
    "new "
    "Error('IOException');}if(this.k==='nullOutputStream'||this.k==='nullWriter')"
    "return; "
    "const "
    "v=this.chars?n&65535:(n<<24)>>24;this.count++;if(this.k==='StringWriter')this."
    "text.append(String.fromCharCode(v));else "
    "if(this.limit>0){if(this.bytes.length===this.limit)this.flushBuffer();this.bytes."
    "push(v);if(this.chars&&this.bytes.length===this.limit)this.flushBuffer();} "
    "else "
    "if(this.dst!==null){this.dst.write(v);if(this.auto&&this.k==='PrintStream'&&v==="
    "10)this.dst.flush();}else this.bytes.push(v);} "
    "write(a:any,o:number=0,n?:number){if(typeof a==='number')this.unit(a);else{let "
    "length=n===undefined?a.length:n;if(o<0||length<0||o+length>a.length)throw new "
    "Error('IndexOutOfBoundsException');if(this.limit>0&&length>=this.limit){this."
    "flushBuffer();this.dst.write(a,o,length);}else for(let "
    "i=o;i<o+length;i++)this.unit(typeof "
    "a==='string'?a.charCodeAt(i):a[i]);if(this.auto&&this.k==='PrintStream')this."
    "flush();}} "
    "writeBytes(a:any){this.write(a);}writeTo(dst:any){dst.write(this.bytes,0,this."
    "bytes.length);} "
    "size():number{return "
    "this.k==='DataOutputStream'?this.count:this.bytes.length;}reset(){this.bytes=[];"
    "this.count=0;} "
    "toByteArray():number[]{return this.bytes.slice();}toCharArray():number[]{return "
    "this.bytes.slice();}getBuffer():$Builder{return this.text;} "
    "toString():string{if(this.k==='StringWriter')return "
    "this.text.toString();if(this.chars)return $builderText(this.bytes);return "
    "$utfText(this.bytes);} "
    "append(v:any,i?:number,j?:number):$JavaOutput{let s=typeof "
    "v==='number'?String.fromCharCode(v):$builderText(v);if(i!==undefined&&j!=="
    "undefined){if(i<0||j<i||j>s.length)throw new "
    "Error('IndexOutOfBoundsException');s=s.substring(i,j);}this.print(s);return "
    "this;} "
    "print(v:any){let "
    "s=$builderText(v);if(this.k==='PrintStream')this.write($utfBytes(s,false));else "
    "this.write(s);} "
    "newLine(){this.unit(10);}println(...a:any[]){if(this.k==='PrintStream'&&this.dst=="
    "=null){$println(a.length===0?'':a[0]);}else{if(a.length)this.print(a[0]);this."
    "newLine();if(this.auto)this.flush();}} "
    "writeBoolean(v:boolean){this.unit(v?1:0);}writeByte(v:number){this.unit(v);}"
    "writeShort(v:number){this.unit(v>>8);this.unit(v);}writeChar(v:number){this."
    "writeShort(v);}writeInt(v:number){this.writeShort(v>>>16);this.writeShort(v);} "
    "writeLong(v:number){const "
    "low=v>>>0;this.writeInt((v-low)/4294967296);this.writeInt(low);} "
    "writeChars(s:string){for(let i=0;i<s.length;i++)this.writeChar(s.charCodeAt(i));} "
    "writeUTF(s:string){let b=$utfBytes(s,true);if(b.length>65535)throw new "
    "Error('UTFDataFormatException');this.writeShort(b.length);this.write(b);}} "
    "let $out=new $JavaOutput('PrintStream',null);function "
    "$setOut(stream:$JavaOutput){$out=stream;} ";
