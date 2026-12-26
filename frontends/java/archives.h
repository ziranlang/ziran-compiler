/* Java archive wrappers share the SDK's raw DEFLATE and gzip codec. */
static const char *archive_type(Java *j, const char *owner) {
  static const struct {
    const char *name;
    const char *type;
    int flags;
  } bindings[] = {{"java.util.zip.Checksum", "$ArchiveSum", 1},
                  {"java.util.zip.Adler32", "$ArchiveAdler", 1},
                  {"java.util.zip.CRC32", "$ArchiveCRC", 1},
                  {"java.util.zip.CRC32C", "$ArchiveCastagnoli", 1},
                  {"java.nio.file.attribute.FileTime", "$ArchiveTime", 1},
                  {"java.util.jar.Attributes", "$JarAttributes", 1},
                  {"java.util.jar.Attributes.Name", "$JarName", 1},
                  {"java.util.jar.Manifest", "$JarManifest", 1},
                  {"java.util.zip.ZipEntry", "$ZipEntry", 1},
                  {"java.util.jar.JarEntry", "$JarEntry", 1},
                  {"java.util.zip.ZipInputStream", "$ZipInput", 3},
                  {"java.util.zip.ZipOutputStream", "$ZipOutput", 3},
                  {"java.util.jar.JarInputStream", "$JarInput", 3},
                  {"java.util.jar.JarOutputStream", "$JarOutput", 3},
                  {"java.util.zip.CheckedInputStream", "$CheckedInput", 1},
                  {"java.util.zip.CheckedOutputStream", "$CheckedOutput", 1},
                  {"java.util.zip.GZIPInputStream", "$GZIPInput", 3},
                  {"java.util.zip.GZIPOutputStream", "$GZIPOutput", 3},
                  {NULL, NULL, 0}};

  if (strncmp(owner, "java.util.zip.", 14) && strncmp(owner, "java.util.jar.", 14) &&
      strcmp(owner, "java.nio.file.attribute.FileTime")) {
    return NULL;
  }
  for (int i = 0; bindings[i].name; i++) {
    if (!strcmp(owner, bindings[i].name)) {
      if (j) {
        j->archives |= bindings[i].flags;
      }
      return bindings[i].type;
    }
  }
  return NULL;
}

static const char *archive_static(Java *j) {
  Lexer end;
  const char *owner = "java.nio.file.attribute.FileTime";
  const char *m = sdk_call(j, owner, &end);
  if (!m || strcmp(m, "fromMillis")) {
    return NULL;
  }
  while (j->l.token.start < end.token.start) {
    next(j);
  }
  j->archives |= 1;
  write_word(j, "$ArchiveTime.fromMillis");
  arguments(j);
  return owner;
}

static const char archive_base_support[] =
    /* Java Checksum consumes the remaining ByteBuffer and leaves array inputs
       untouched. */
    "class $ArchiveSum { "
    "poly:number;v:number=0; "
    "constructor(poly:number){this.poly=poly;this.reset();} "
    "reset(){this.v=this.poly===0?1:0;}getValue():number{return this.v;} "
    "byte(b:number){b&=255;if(this.poly===0){let "
    "a=((this.v&65535)+b)%65521;this.v=((Math.floor(this.v/"
    "65536)+a)%65521)*65536+a;return;} "
    "let c=~this.v^b;for(let "
    "i=0;i<8;i++)c=(c>>>1)^((c&1)?this.poly:0);this.v=(~c)>>>0;} "
    "update(b:any,off:number=0,len?:number){if(typeof "
    "b==='number'){this.byte(b);return;}if(!Array.isArray(b)){while(b.hasRemaining())"
    "this.byte(b.get());return;} "
    "let n=len===undefined?b.length:len;if(off<0||n<0||off+n>b.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');for(let i=0;i<n;i++)this.byte(b[off+i]);} "
    "} "
    "class $ArchiveCRC extends $ArchiveSum {constructor(){super(3988292384);}} "
    "class $ArchiveCastagnoli extends $ArchiveSum {constructor(){super(2197175160);}} "
    "class $ArchiveAdler extends $ArchiveSum {constructor(){super(0);}} "
    "class $CheckedInput extends $JavaInput { "
    "sum:any;constructor(src:any,c:any){super('CheckedInputStream',src);this.sum=c;} "
    "getChecksum():any{return this.sum;}next():number{let "
    "n=this.src.read();if(n>=0)this.sum.update(n);return n;} "
    "} "
    "class $CheckedOutput extends $JavaOutput { "
    "sum:any;constructor(dst:any,c:any){super('CheckedOutputStream',dst);this.sum=c;} "
    "getChecksum():any{return "
    "this.sum;}unit(n:number){this.dst.write(n);this.sum.update(n);} "
    "} "
    "function $zip16(a:any,p:number):number{return (a[p]&255)+256*(a[p+1]&255);} "
    "function $zip32(a:any,p:number):number{return $zip16(a,p)+65536*$zip16(a,p+2);} "
    "function $zipPut(a:any,n:number,size:number=2){for(let "
    "i=0;i<size;i++){a.push(n&255);n=n>>>8;}} "
    "function $zipAppend(a:any,b:any){for(let i=0;i<b.length;i++)a.push(b[i]);} "
    "function $zipCRC(a:any):number{let c=new $ArchiveCRC();c.update(a);return "
    "c.getValue();} "
    "class $ArchiveTime { "
    "ms:number;constructor(v:number){this.ms=v;}static fromMillis(v:number):any{return "
    "new $ArchiveTime(v);}toMillis():number{return this.ms;} "
    "equals(x:any):boolean{return x instanceof "
    "$ArchiveTime&&x.ms===this.ms;}compareTo(x:any):number{return "
    "this.ms<x.ms?-1:this.ms>x.ms?1:0;} "
    "} "
    "class $ZipEntry { "
    "name:string;method:number=-1;size:number=-1;compressed:number=-1;crc:number=-1;"
    "extra:any=null;comment:any=null;modified:any=null;created:any=null;accessed:any="
    "null;local:any=null; "
    "constructor(x:any){if(x===null)throw new Error('NullPointerException');if(typeof "
    "x==='string'){if($utfBytes(x,false).length>65535)throw new "
    "Error('IllegalArgumentException');this.name=x;}else{this.name=x.name;this.method="
    "x.method;this.size=x.size;this.compressed=x.compressed;this.crc=x.crc;this.extra="
    "x.extra;this.comment=x.comment;this.modified=x.modified;this.created=x.created;"
    "this.accessed=x.accessed;this.local=x.local;}} "
    "clone():any{let e=new "
    "$ZipEntry(this);if(this.extra!==null)e.extra=this.extra.slice();return e;} "
    "getName():string{return this.name;}toString():string{return "
    "this.name;}hashCode():number{return "
    "$keyHash(this.name);}isDirectory():boolean{return this.name.endsWith('/');} "
    "getMethod():number{return this.method;}setMethod(x:number){if(x!==0&&x!==8)throw "
    "new Error('IllegalArgumentException');this.method=x;} "
    "getSize():number{return this.size;}setSize(x:number){if(x<0)throw new "
    "Error('IllegalArgumentException');this.size=x;} "
    "getCompressedSize():number{return "
    "this.compressed;}setCompressedSize(x:number){this.compressed=x;} "
    "getCrc():number{return this.crc;}setCrc(x:number){if(x<0||x>4294967295)throw new "
    "Error('IllegalArgumentException');this.crc=x;} "
    "getComment():any{return "
    "this.comment;}setComment(x:any){this.comment=x;}getExtra():any{return "
    "this.extra;} "
    "setExtra(x:any){if(x!==null){if(x.length>65535)throw new "
    "Error('IllegalArgumentException');for(let p=0;p+4<=x.length;){let "
    "tag=$zip16(x,p);let "
    "end=p+4+$zip16(x,p+2);p+=4;if(end>x.length)break;if(tag===21589&&p<end){let "
    "flags=x[p++];for(let bit=1;bit<=4&&p+4<=end;bit*=2)if(flags&bit){let t=new "
    "$ArchiveTime(($zip32(x,p)|0)*1000);if(bit===1)this.modified=t;else "
    "if(bit===2)this.accessed=t;else this.created=t;p+=4;}}p=end;}}this.extra=x;} "
    "setTime(v:number){this.local=null;this.modified=new "
    "$ArchiveTime(v);}getTime():number{return "
    "this.modified===null?-1:this.modified.ms;} "
    "setTimeLocal(v:any){this.local=v;this.modified=new "
    "$ArchiveTime(v.toEpochMilli());} "
    "getTimeLocal():any{if(this.local!==null)return "
    "this.local;if(this.modified===null)return null;let t=this.modified.ms;let "
    "day=Math.floor(t/86400000);let date=$civil(day);let "
    "md=((date%10000)+10000)%10000;let ms=t-day*86400000;return new "
    "$Calendar('LocalDateTime',(date-md)/10000,Math.floor(md/100),md%100,Math.floor(ms/"
    "1000),(ms%1000)*1000000,0);} "
    "getLastModifiedTime():any{return this.modified;}getLastAccessTime():any{return "
    "this.accessed;}getCreationTime():any{return this.created;} "
    "setLastModifiedTime(v:any):any{if(v===null)throw new "
    "Error('NullPointerException');this.local=null;this.modified=v;return this;} "
    "setLastAccessTime(v:any):any{if(v===null)throw new "
    "Error('NullPointerException');this.accessed=v;return this;} "
    "setCreationTime(v:any):any{if(v===null)throw new "
    "Error('NullPointerException');this.created=v;return this;} "
    "} "
    "class $JarEntry extends $ZipEntry { "
    "attributes:any=null;constructor(x:any){super(x);if(x instanceof "
    "$JarEntry)this.attributes=x.attributes;} "
    "getRealName():string{return this.name;}getAttributes():any{return "
    "this.attributes;} "
    /* An in-memory entry has no signers or certificate chain. */
    "getCertificates():any{return null;}getCodeSigners():any{return null;} "
    "} ";
static const char archive_manifest_support[] =
    "class $JarName { "
    "text:string;key:string; "
    "constructor(s:string){if(s===null||!s.length||s.length>70)throw new "
    "Error('IllegalArgumentException');for(let i=0;i<s.length;i++){let "
    "c=s.charCodeAt(i);if(c!==45&&c!==95&&(c<48||c>57)&&(c<65||c>90)&&(c<97||c>122))"
    "throw new "
    "Error('IllegalArgumentException');}this.text=s;this.key=s.toUpperCase();} "
    "toString():string{return this.text;}hashCode():number{return "
    "$keyHash(this.key);}equals(x:any):boolean{return x!==null&&typeof "
    "x!=='string'&&this.key===x.toString().toUpperCase();} "
    "} "
    "class $JarAttributes extends $StringMap { "
    "constructor(x:any=0){super('LinkedHashMap');if(typeof x==='number'&&x<0)throw new "
    "Error('IllegalArgumentException');if(x instanceof $JarAttributes)this.putAll(x);} "
    "find(k:any):number{if(typeof k==='string')return -1;for(let "
    "i=0;i<this.items.length;i++){let "
    "a=this.items[i].k;if(a===k||a!==null&&a.equals(k))return i;}return -1;} "
    "put(k:any,v:any):any{if(typeof k==='string'||v!==null&&typeof v!=='string')throw "
    "new Error('ClassCastException');if(k!==null&&!(k instanceof $JarName))k=new "
    "$JarName(k.toString());let i=this.find(k);if(i<0){this.items.push(new "
    "$Pair(k,v));return null;}let old=this.items[i].v;this.items[i].v=v;return old;} "
    "putAll(x:any){if(!(x instanceof $JarAttributes))throw new "
    "Error('ClassCastException');for(let "
    "i=0;i<x.items.length;i++)this.put(x.items[i].k,x.items[i].v);} "
    "putValue(n:string,v:string):any{return this.put(new "
    "$JarName(n),v);}getValue(k:any):any{return this.get(typeof k==='string'?new "
    "$JarName(k):k);} "
    "clone():any{return new $JarAttributes(this);}equals(x:any):boolean{if(!(x "
    "instanceof $JarAttributes)||x.size()!==this.size())return false;for(let "
    "i=0;i<this.items.length;i++){let "
    "p=this.items[i];if(!x.containsKey(p.k)||x.get(p.k)!==p.v)return false;}return "
    "true;} "
    "hashCode():number{let h=0;for(let i=0;i<this.items.length;i++){let "
    "p=this.items[i];h=(h+((p.k===null?0:p.k.hashCode())^$keyHash(p.v)))|0;}return h;} "
    "} "
    "class $JarManifest { "
    "main:any=new $JarAttributes();entries:any=new $StringMap('HashMap'); "
    "constructor(x:any=null){if(x instanceof "
    "$JarManifest){this.main.putAll(x.main);this.entries.putAll(x.entries);}else "
    "if(x!==null)this.read(x);} "
    "getMainAttributes():any{return this.main;}getEntries():any{return "
    "this.entries;}getAttributes(n:string):any{return this.entries.get(n);} "
    "clear(){this.main.clear();this.entries.clear();}clone():any{return new "
    "$JarManifest(this);} "
    "equals(x:any):boolean{if(!(x instanceof "
    "$JarManifest)||!this.main.equals(x.main)||x.entries.size()!==this.entries.size())"
    "return false;for(let i=0;i<this.entries.items.length;i++){let "
    "p=this.entries.items[i];if(!p.v.equals(x.entries.get(p.k)))return false;}return "
    "true;} "
    "hashCode():number{let h=0;for(let i=0;i<this.entries.items.length;i++){let "
    "p=this.entries.items[i];h=(h+($keyHash(p.k)^p.v.hashCode()))|0;}return "
    "h^this.main.hashCode();} "
    "line(out:any,name:string,value:string){let a=$utfBytes(name+': '+value,false);let "
    "col=0;for(let "
    "i=0;i<a.length;i++){if(col===72){out.write([13,10,32]);col=1;}out.write(a[i]);col+"
    "+;}out.write([13,10]);} "
    "section(out:any,a:any,skip:string){for(let i=0;i<a.items.length;i++){let "
    "p=a.items[i];if(p.k.key!==skip)this.line(out,p.k.text,p.v);}out.write([13,10]);} "
    "write(out:any){let "
    "key='Manifest-Version';if(this.main.getValue(key)===null)key='Signature-Version';"
    "let "
    "version=this.main.getValue(key);if(version!==null){this.line(out,key,version);"
    "this.section(out,this.main,key.toUpperCase());}else out.write([13,10]); "
    "for(let i=0;i<this.entries.items.length;i++){let "
    "p=this.entries.items[i];this.line(out,'Name',p.k);this.section(out,p.v,'');}out."
    "flush();} "
    "read(src:any){let lines:any[]=[];let line:any[]=[];let prev=-1;for(let "
    "b=src.read();b>=0;b=src.read()){if(b===10&&prev===13){prev=b;continue;}prev=b;if("
    "b!==10&&b!==13){line.push(b);if(line.length>511)throw new "
    "Error('IOException');continue;} "
    "if(line.length&&line[0]===32){if(!lines.length||!lines[lines.length-1].length)"
    "throw new "
    "Error('IOException');$zipAppend(lines[lines.length-1],line.slice(1));}else "
    "lines.push(line);line=[];} "
    "let a=this.main;for(let i=0;i<lines.length;i++){let "
    "s=$utfText(lines[i]);if(!s){a=null;continue;}let sep=s.indexOf(': "
    "');if(sep<1)throw new Error('IOException');let name=s.substring(0,sep);let "
    "v=s.substring(sep+2);if(a===null){if(name.toUpperCase()!=='NAME')throw new "
    "Error('IOException');a=this.entries.get(v);if(a===null){a=new "
    "$JarAttributes();this.entries.put(v,a);}}else a.putValue(name,v);}} "
    "} ";
static const char archive_zip_support[] =
    /* Local headers and central directory entries use the same DOS timestamp. */
    "function $zipDate(e:any):number{let "
    "t=e.getTimeLocal();if(t===null||t.y<1980)return 2162688;if(t.y>2107)throw new "
    "Error('ZipException');return "
    "(t.y-1980)*33554432+t.m*2097152+t.d*65536+t.getHour()*2048+t.getMinute()*32+Math."
    "floor(t.getSecond()/2);} "
    "function $zipCharset(c:any):boolean{if(c===null)throw new "
    "Error('NullPointerException');let "
    "n=c.toString().toUpperCase();if(n==='UTF-8')return "
    "true;if(n==='US-ASCII'||n==='ISO-8859-1')return false;throw new "
    "Error('UnsupportedCharsetException');} "
    "function "
    "$zipTextBytes(s:string,charset:any):any{if(charset===null||$zipCharset(charset))"
    "return $utfBytes(s,false);let a:any[]=[];let "
    "limit=charset.toString()==='US-ASCII'?127:255;for(let i=0;i<s.length;i++){let "
    "n=s.charCodeAt(i);if(n>limit)throw new "
    "Error('IllegalArgumentException');a.push(n);}return a;} "
    "class $ZipOutput extends $JavaOutput { "
    "start:number=0;descriptor:boolean=false;entry:any=null;seen:string[]=[];directory:"
    "any[]=[];offset:number=0;method:number=8;level:number=-1;comment:any[]=[];done:"
    "boolean=false;charset:any=null;jar:boolean=false; "
    "constructor(dst:any,c?:any){super('ZipOutputStream',dst);if(c!==undefined){$"
    "zipCharset(c);this.charset=c;}} "
    "active(){if(this.closed||this.done)throw new Error('IOException');} "
    "setComment(s:any){let "
    "data=s===null?[]:$zipTextBytes(s,this.charset);if(data.length>65535)throw new "
    "Error('IllegalArgumentException');this.comment=data;} "
    "setMethod(m:number){if(m!==0&&m!==8)throw new "
    "Error('IllegalArgumentException');this.method=m;} "
    "setLevel(v:number){if(v< -1||v>9)throw new "
    "Error('IllegalArgumentException');this.level=v;} "
    "putNextEntry(e:any){this.active();this.closeEntry();if(this.seen.indexOf(e.name)>="
    "0||this.seen.length>=65535)throw new "
    "Error('ZipException');if(e.method===-1)e.method=this.method; "
    "if(e.method===0){if(e.size===-1)e.size=e.compressed;else "
    "if(e.compressed===-1)e.compressed=e.size;if(e.crc<0||e.size<0||e.size!==e."
    "compressed)throw new Error('ZipException');} "
    "if(this.jar&&!this.seen.length){let a=e.extra===null?[]:e.extra;let "
    "magic=false;for(let "
    "i=0;i+4<=a.length;i+=4+$zip16(a,i+2))if($zip16(a,i)===51966)magic=true;if(!magic)"
    "e.extra=[-2,-54,0,0].concat(a);} "
    "if(e.modified===null)e.setTime(Date.now());this.descriptor=e.method===8&&(e.crc<0|"
    "|e.size<0||e.compressed<0);this.start=this.offset;this.header(e,false);this.entry="
    "e;this.seen.push(e.name);this.bytes=[];} "
    "unit(n:number){this.active();if(this.entry===null)throw new "
    "Error('ZipException');this.bytes.push((n<<24)>>24);} "
    "header(e:any,central:boolean){let name=$zipTextBytes(e.name,this.charset);let "
    "comment=e.comment===null?[]:$zipTextBytes(e.comment,this.charset);let "
    "extra=e.extra===null?[]:e.extra;if(name.length+extra.length+comment.length+46>"
    "65535)throw new Error('ZipException'); "
    "let version=e.method===8?20:10;let "
    "flags=(this.charset===null||$zipCharset(this.charset)?2048:0)+(this.descriptor?8:"
    "0);let date=$zipDate(e); "
    "let descriptor=this.descriptor;let "
    "h:any[]=central?this.directory:[];$zipPut(h,central?33639248:67324752,4);if("
    "central)$zipPut(h,version);$zipPut(h,version);$zipPut(h,flags);$zipPut(h,e.method)"
    ";$zipPut(h,date,4); "
    "let "
    "known=central||!descriptor;$zipPut(h,known?e.crc:0,4);$zipPut(h,known?e."
    "compressed:0,4);$zipPut(h,known?e.size:0,4);$zipPut(h,name.length);$zipPut(h,"
    "extra.length); "
    "if(central){$zipPut(h,comment.length);$zipPut(h,0,4);$zipPut(h,0,4);$zipPut(h,"
    "this.start,4);}$zipAppend(h,name);$zipAppend(h,extra);if(central)$zipAppend(h,"
    "comment);else{this.dst.write(h);this.offset+=h.length;}} "
    "closeEntry(){if(this.closed)throw new Error('IOException');let "
    "e=this.entry;if(e===null)return;let data=this.bytes;let "
    "packed=e.method===8?$javaPack(data,0,this.level):data;let crc=$zipCRC(data);let "
    "descriptor=this.descriptor; "
    "if(!descriptor&&(e.size!==data.length||e.compressed!==packed.length||e.crc!==crc))"
    "throw new "
    "Error('ZipException');e.size=data.length;e.compressed=packed.length;e.crc=crc; "
    "this.header(e,true);this.dst.write(packed);this.offset+=packed.length; "
    "if(descriptor){let "
    "desc:any[]=[];$zipPut(desc,134695760,4);$zipPut(desc,crc,4);$zipPut(desc,packed."
    "length,4);$zipPut(desc,data.length,4);this.dst.write(desc);this.offset+=16;}this."
    "entry=null;this.bytes=[];} "
    "finish(){if(this.closed)throw new "
    "Error('IOException');if(this.done)return;this.closeEntry();let "
    "end:any[]=[];$zipPut(end,101010256,4);$zipPut(end,0,4);$zipPut(end,this.seen."
    "length);$zipPut(end,this.seen.length);$zipPut(end,this.directory.length,4);$"
    "zipPut(end,this.offset,4);$zipPut(end,this.comment.length);this.dst.write(this."
    "directory);this.dst.write(end);this.dst.write(this.comment);this.done=true;} "
    "close(){if(!this.closed){this.finish();this.dst.close();this.closed=true;}} "
    "} "
    "class $JarOutput extends $ZipOutput { "
    "constructor(out:any,m?:any){super(out);this.jar=true;if(m!==undefined){if(m==="
    "null)throw new Error('NullPointerException');this.putNextEntry(new "
    "$JarEntry('META-INF/MANIFEST.MF'));m.write(this);this.closeEntry();}} "
    "} "
    "class $ZipInput extends $JavaInput { "
    "details:any=null;archive:any=null;cursor:number=0;entry:any=null;ended:boolean="
    "false;charset:any=null;pendingEntry:any=null;manifest:any=null;jar:boolean=false; "
    "constructor(src:any,c?:any){super('ZipInputStream',src);if(c!==undefined){$"
    "zipCharset(c);this.charset=c;}this.data=[];} "
    "available():number{this.check();return this.ended?0:1;} "
    "completeEntry(){if(this.details!==null){this.entry.crc=this.details[0];this.entry."
    "size=this.details[1];this.entry.compressed=this.details[2];this.details=null;}"
    "this.ended=true;} "
    "next():number{this.check();if(this.pos>=this.end){this.completeEntry();return "
    "-1;}return this.data[this.pos++]&255;} "
    "closeEntry(){this.check();this.pos=this.end;this.completeEntry();this.entry=null;}"
    " "
    "skip(n:number):number{if(n<0)throw new "
    "Error('IllegalArgumentException');this.check();let "
    "k=Math.min(n,this.end-this.pos);this.pos+=k;if(k<n)this.completeEntry();return "
    "k;} "
    "getNextEntry():any{this.check();if(this.pendingEntry!==null){let "
    "e=this.pendingEntry;this.pendingEntry=null;return "
    "e;}if(this.entry!==null)this.closeEntry();if(this.archive===null)this.archive="
    "this.src.readAllBytes();let a=this.archive;let "
    "p=this.cursor;if(p+30>a.length||$zip32(a,p)!==67324752)return null; "
    "let flags=$zip16(a,p+6);let method=$zip16(a,p+8);let date=$zip32(a,p+10);let "
    "crc=$zip32(a,p+14);let length=$zip32(a,p+18);let size=$zip32(a,p+22);let "
    "names=$zip16(a,p+26);let extra=$zip16(a,p+28);p+=30; "
    "if((flags&1)!==0||method!==0&&method!==8||p+names+extra>a.length)throw new "
    "Error('ZipException');let "
    "name='';if((flags&2048)!==0||this.charset===null||$zipCharset(this.charset))name=$"
    "utfText(a.slice(p,p+names));else for(let "
    "i=0;i<names;i++)name+=String.fromCharCode(a[p+i]&255);p+=names; "
    "let e:any=this.jar?new $JarEntry(name):new "
    "$ZipEntry(name);e.method=method;if(this.manifest!==null)e.attributes=this."
    "manifest.getAttributes(name); "
    "let m=(date>>>21)&15;let d=(date>>>16)&31;let "
    "sec=((date>>>11)&31)*3600+((date>>>5)&63)*60+(date&31)*2;if(m>0&&m<=12&&d>0&&d<=$"
    "monthLength(1980+(date>>>25),m)&&sec<86400)e.setTimeLocal(new "
    "$Calendar('LocalDateTime',1980+(date>>>25),m,d,sec,0,0)); "
    "if(extra)e.setExtra(a.slice(p,p+extra));p+=extra; "
    "let descriptor=(flags&8)!==0;if(descriptor&&method!==8)throw new "
    "Error('ZipException');if(!descriptor&&p+length>a.length)throw new "
    "Error('EOFException');let payload=a.slice(p,descriptor?a.length:p+length);let "
    "data=method===8?$javaUnpack(payload,0,0):payload; "
    "if(descriptor){p+=data.consumed;if($zip32(a,p)===134695760)p+=4;if(p+12>a.length)"
    "throw new "
    "Error('EOFException');crc=$zip32(a,p);length=$zip32(a,p+4);size=$zip32(a,p+8);p+="
    "12;}else p+=length; "
    "if(size!==data.length||length!==(method===8?data.consumed:data.length)||$zipCRC("
    "data)!==crc)throw new Error('ZipException'); "
    "this.cursor=p;this.entry=e;this.data=data;this.pos=0;this.end=data.length;this."
    "ended=false;if(descriptor)this.details=[crc,size,length];else{e.crc=crc;e.size="
    "size;e.compressed=length;}return e;} "
    "} "
    "class $JarInput extends $ZipInput { "
    "constructor(src:any,verify:boolean=true){super(src);this.jar=true;let "
    "e=this.getNextEntry();if(e!==null&&e.name.toUpperCase()==='META-INF/"
    "')e=this.getNextEntry();if(e!==null&&e.name.toUpperCase()==='META-INF/"
    "MANIFEST.MF'){this.manifest=new $JarManifest(this);this.closeEntry();}else "
    "this.pendingEntry=e;} "
    "getManifest():any{return this.manifest;}getNextJarEntry():any{return "
    "this.getNextEntry();} "
    "} ";
static const char archive_gzip_support[] =
    "class $GZIPInput extends $JavaInput { "
    "constructor(src:any,size:number=512){super('GZIPInputStream',src);if(size<=0)"
    "throw new "
    "Error('IllegalArgumentException');this.data=$javaUnpack(src.readAllBytes(),2,0);"
    "this.end=this.data.length;} "
    "available():number{this.check();return this.pos<this.end?1:0;} "
    "} "
    "class $GZIPOutput extends $JavaOutput { "
    "done:boolean=false;sync:boolean=false;crc:any=new $ArchiveCRC();total:number=0; "
    "constructor(dst:any,size:any=512,sync:boolean=false){super('GZIPOutputStream',dst)"
    ";if(typeof size==='number'&&size<=0)throw new "
    "Error('IllegalArgumentException');this.sync=typeof "
    "size==='boolean'?size:sync;this.dst.write([31,139,8,0,0,0,0,0,0,255]);} "
    "unit(n:number){if(this.done||this.closed)throw new "
    "Error('IOException');this.crc.update(n);this.total++;this.bytes.push((n<<24)>>24);"
    "} "
    /* A sync flush ends on a byte boundary with an empty non-final stored block. */
    "flush(){if(this.closed)throw new "
    "Error('IOException');if(this.sync&&!this.done&&this.bytes.length){for(let "
    "i=0;i<this.bytes.length;i+=65535){let n=Math.min(65535,this.bytes.length-i);let "
    "h=[0];$zipPut(h,n);$zipPut(h,65535-n);this.dst.write(h);this.dst.write(this.bytes,"
    "i,n);}this.dst.write([0,0,0,255,255]);this.bytes=[];}this.dst.flush();} "
    "finish(){if(!this.done){this.dst.write($javaPack(this.bytes,0,-1));let "
    "trailer:any[]=[];$zipPut(trailer,this.crc.getValue(),4);$zipPut(trailer,this."
    "total,4);this.dst.write(trailer);this.done=true;}} "
    "close(){if(!this.closed){this.finish();this.dst.close();this.closed=true;}} "
    "} ";

static void archive_prepare(Java *j) {
  if (!j->archives) {
    return;
  }
  j->inputs = j->redirect = j->maps = j->sequences = 1;
  j->calendar |= 1;
  if (j->archives & 2) {
    const char *root = j->frontend->compiler_root;
    if (!root || !*root) {
      error(j, "Java archive streams require the compiler root");
    }
    wrap(j, 0, archive_zip_support, "");
    wrap(j, 0, archive_gzip_support, "");
    wrap(j, 0,
         format(j,
                "import { java_pack as $javaPack, java_unpack as $javaUnpack } from "
                "\"%s/src/compiler/frontends/java/archives.c\"; ",
                root),
         "");
  }
  wrap(j, 0, archive_manifest_support, "");
  wrap(j, 0, archive_base_support, "");
}
