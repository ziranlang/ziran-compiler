/* JDBC serial values copy their initial data. Positions on Blob and Clob start at one.
 * JDK 21 passes the validated Clob position directly to CharArrayReader. */
static const char *serial_type(const char *owner) {
  const char *prefix = "javax.sql.rowset.serial.";
  if (!strncmp(owner, prefix, strlen(prefix))) {
    const char *n = owner + strlen(prefix);
    if (!strcmp(n, "SerialBlob")) {
      return "$SerialBlob";
    }
    if (!strcmp(n, "SerialClob")) {
      return "$SerialClob";
    }
    if (!strcmp(n, "SerialJavaObject")) {
      return "$SerialJavaObject";
    }
    if (!strcmp(n, "SerialDatalink")) {
      return "$SerialDatalink";
    }
    if (!strcmp(n, "SQLInputImpl")) {
      return "$SQLIn";
    }
    if (!strcmp(n, "SQLOutputImpl")) {
      return "$SQLOut";
    }
  }
  if (!strcmp(owner, "java.sql.Blob")) {
    return "$SerialBlob";
  }
  if (!strcmp(owner, "java.sql.Clob")) {
    return "$SerialClob";
  }
  if (!strcmp(owner, "java.sql.SQLInput")) {
    return "$SQLIn";
  }
  if (!strcmp(owner, "java.sql.SQLOutput")) {
    return "$SQLOut";
  }
  return NULL;
}

static const char serial_support[] =
    "class $SerialData { "
    "freed=false;a:number[];original:number;constructor(a:number[]){if(a===null)throw "
    "new Error('SQLException');this.a=a.slice();this.original=this.a.length;} "
    "check(){if(this.freed)throw new "
    "Error('SerialException');}length(){this.check();return "
    "this.a.length;}free(){this.a=[];this.freed=true;} "
    "subset(p:number,n:number):number[]{this.check();if(p<1||p>this.a.length||n<0)"
    "throw new Error('SerialException');return this.a.slice(p-1,p-1+n);} "
    "search(b:number[],p:number):number{this.check();if(p<1||p>this.a.length||!b."
    "length)return -1;for(let i=p-1;i+b.length<=this.a.length;i++){let "
    "j=0;while(j<b.length&&b[j]===this.a[i+j])j++;if(j===b.length)return i+1;}return "
    "-1;} "
    "write(p:number,b:number[],off:number,n:number){this.check();if(off<0||n<0||off+n>"
    "b.length||p<1||p-1+n>this.a.length)throw new Error('SerialException');for(let "
    "i=0;i<n;i++)this.a[p-1+i]=b[off+i];return n;} "
    "truncate(n:number){this.check();if(n<0||n>this.a.length)throw new "
    "Error('SerialException');this.a=this.a.slice(0,n);} "
    "equals(o:any){if(o===this)return true;if(!(o instanceof "
    "$SerialData)||this.freed||o.freed||o.a.length!==this.a.length||((o instanceof "
    "$SerialBlob)!==(this instanceof $SerialBlob)))return false;for(let "
    "i=0;i<this.a.length;i++)if(o.a[i]!==this.a[i])return false;return true;} "
    "hashCode(){this.check();let h=1;for(let "
    "i=0;i<this.a.length;i++)h=(31*h+this.a[i])|0;return "
    "((31*(31*(31+h)+this.a.length))+this.original)|0;}} "
    "class $SerialBlob extends $SerialData { "
    "constructor(data:any){super(data instanceof $SerialBlob?data.a:data);} "
    "setBinaryStream(p:number){this.check();throw new Error('SerialException');} "
    "clone(){const b=new $SerialBlob(this.a);b.original=this.original;return b;} "
    "getBytes(p:number,n:number){return "
    "this.subset(p,n);}getBinaryStream(...args:number[]){this.check();if(!args.length)"
    "return new $JavaInput('ByteArrayInputStream',this.a);const "
    "p=args[0],n=args[1];if(n<1||p<1||p-1+n>this.a.length)throw new "
    "Error('SerialException');return new "
    "$JavaInput('ByteArrayInputStream',this.a,p-1,n);} "
    "position(b:any,p:number){return this.search(b instanceof "
    "$SerialBlob?b.a:b,p);}setBytes(p:number,b:number[],off:number=0,n:number=b.length)"
    "{return this.write(p,b,off,n);}} "
    "function $serialChars(s:string):number[]{const a:number[]=[];for(let "
    "i=0;i<s.length;i++)a.push(s.charCodeAt(i));return a;} "
    "class $SerialClob extends $SerialData { "
    "constructor(data:any){super(data instanceof $SerialClob?data.a:data);if(data "
    "instanceof $SerialClob)throw new Error('SerialException');} "
    "setCharacterStream(p:number){this.check();throw new "
    "Error('SerialException');}setAsciiStream(p:number){this.check();throw new "
    "Error('SerialException');} "
    "getAsciiStream(){throw new Error('SerialException');} "
    "clone(){const b=new $SerialClob(this.a);b.original=this.original;return b;} "
    "getSubString(p:number,n:number){if(p-1+n>this.length())throw new "
    "Error('SerialException');const a=this.subset(p,n);let s='';for(let "
    "i=0;i<a.length;i++)s+=String.fromCharCode(a[i]);return s;} "
    "getCharacterStream(...args:number[]){this.check();if(!args.length)return new "
    "$JavaInput('CharArrayReader',this.a);const "
    "p=args[0],n=args[1];if(n<1||p<1||p-1+n>this.a.length)throw new "
    "Error('SerialException');return new $JavaInput('CharArrayReader',this.a,p,n);} "
    "position(s:any,p:number){return this.search(s instanceof "
    "$SerialClob?s.a:$serialChars(s),p);}setString(p:number,s:string,off:number=0,n:"
    "number=s.length){return this.write(p,$serialChars(s),off,n);}} "
    "class $SerialJavaObject { "
    "v:any;constructor(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.v=v;} "
    "getObject(){return this.v;}clone(){return new "
    "$SerialJavaObject(this.v);}equals(o:any){return o instanceof "
    "$SerialJavaObject&&(this.v===o.v||(typeof "
    "this.v==='object'&&this.v.equals(o.v)));} "
    "hashCode(){if(typeof this.v!=='string')return (31+this.v.hashCode())|0;let "
    "h=0;for(let i=0;i<this.v.length;i++)h=(31*h+this.v.charCodeAt(i))|0;return "
    "(31+h)|0;}} "
    "class $SerialDatalink {url:any;constructor(u:any){if(u===null)throw new "
    "Error('SerialException');this.url=u;}getDatalink(){return "
    "this.url;}clone(){return new $SerialDatalink(this.url);}equals(o:any){return o "
    "instanceof $SerialDatalink&&o.url.toString()===this.url.toString();}} "
    "class $SQLIn { "
    "items:any[];index=0;nil=false;constructor(a:any[],map:any){if(a===null||map==="
    "null)throw new Error('SQLException');this.items=a.slice();} "
    "readObject():any{if(this.index>=this.items.length)throw new "
    "Error('SQLException');const v=this.items[this.index++];this.nil=v===null;return "
    "v;}wasNull(){return this.nil;} "
    "readArray():any{return this.readObject();} "
    "readAsciiStream():any{return this.readObject();} "
    "readBigDecimal():any{return this.readObject();} "
    "readBinaryStream():any{return this.readObject();} "
    "readBlob():any{return this.readObject();} "
    "readBoolean():any{return this.readObject()||false;} "
    "readByte():any{return this.readObject()||0;} "
    "readBytes():any{return this.readObject();} "
    "readCharacterStream():any{return this.readObject();} "
    "readClob():any{return this.readObject();} "
    "readDate():any{return this.readObject();} "
    "readDouble():any{return this.readObject()||0;} "
    "readFloat():any{return this.readObject()||0;} "
    "readInt():any{return this.readObject()||0;} "
    "readLong():any{return this.readObject()||0;} "
    "readNClob():any{return this.readObject();} "
    "readNString():any{return this.readObject();} "
    "readRef():any{return this.readObject();} "
    "readRowId():any{return this.readObject();} "
    "readSQLXML():any{return this.readObject();} "
    "readShort():any{return this.readObject()||0;} "
    "readString():any{return this.readObject();} "
    "readTime():any{return this.readObject();} "
    "readTimestamp():any{return this.readObject();} "
    "readURL():any{return this.readObject();} "
    "} "
    "class $SQLOut { "
    "items:any;constructor(v:any,map:any){if(v===null||map===null)throw new "
    "Error('SQLException');this.items=v;} "
    "writeBigDecimal(v:any){this.items.add(v);} "
    "writeBlob(v:any){this.items.add(v===null?null:new $SerialBlob(v));} "
    "writeBoolean(v:any){this.items.add(v);} "
    "writeByte(v:any){this.items.add(v);} "
    "writeBytes(v:any){this.items.add(v);} "
    "writeClob(v:any){this.items.add(v===null?null:new $SerialClob(v));} "
    "writeDate(v:any){this.items.add(v);} "
    "writeDouble(v:any){this.items.add(v);} "
    "writeFloat(v:any){this.items.add(v);} "
    "writeInt(v:any){this.items.add(v);} "
    "writeLong(v:any){this.items.add(v);} "
    "writeNClob(v:any){this.items.add(v);} "
    "writeNString(v:any){this.items.add(v);} "
    "writeRowId(v:any){this.items.add(v);} "
    "writeSQLXML(v:any){this.items.add(v);} "
    "writeShort(v:any){this.items.add(v);} "
    "writeString(v:any){this.items.add(v);} "
    "writeTime(v:any){this.items.add(v);} "
    "writeTimestamp(v:any){this.items.add(v);} "
    "writeURL(v:any){this.items.add(v===null?null:new $SerialDatalink(v));} "
    "} ";
