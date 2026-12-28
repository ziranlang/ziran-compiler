/* SAX value types and in-memory event plumbing. System IDs are never opened. */
static const char *xml_sax_type(const char *owner) {
  if (!strcmp(owner, "javax.xml.parsers.FactoryConfigurationError")) {
    return "$ParserFactoryError";
  }
  if (!strcmp(owner, "javax.xml.stream.FactoryConfigurationError")) {
    return "$StreamFactoryError";
  }
  if (!strcmp(owner, "javax.xml.transform.TransformerFactoryConfigurationError")) {
    return "$TransformerFactoryError";
  }
  if (!strcmp(owner, "javax.xml.transform.TransformerException")) {
    return "$TransformException";
  }
  if (!strcmp(owner, "javax.xml.transform.TransformerConfigurationException")) {
    return "$TransformConfigException";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLStreamException")) {
    return "$XmlStreamException";
  }
  if (!strcmp(owner, "javax.xml.transform.SourceLocator")) {
    return "any";
  }

  if (!strcmp(owner, "javax.xml.parsers.SAXParserFactory")) {
    return "$SaxFactory";
  }
  if (!strcmp(owner, "javax.xml.parsers.SAXParser")) {
    return "$SaxParser";
  }
  if (!strcmp(owner, "org.xml.sax.helpers.ParserAdapter")) {
    return "$SaxToModern";
  }
  if (!strcmp(owner, "org.xml.sax.helpers.XMLReaderAdapter")) {
    return "$SaxToLegacy";
  }
  if (!strcmp(owner, "org.xml.sax.HandlerBase")) {
    return "$SaxLegacy";
  }
  if (!strcmp(owner, "org.xml.sax.helpers.DefaultHandler") ||
      !strcmp(owner, "org.xml.sax.ext.DefaultHandler2")) {
    return "$SaxDefault";
  }
  if (!strcmp(owner, "org.xml.sax.Parser") ||
      !strcmp(owner, "org.xml.sax.helpers.XMLReaderFactory") ||
      !strcmp(owner, "org.xml.sax.helpers.ParserFactory")) {
    return "$SaxReader";
  }
  if (!strcmp(owner, "org.xml.sax.SAXNotRecognizedException")) {
    return "$SAXNotRecognizedException";
  }
  if (!strcmp(owner, "org.xml.sax.SAXNotSupportedException")) {
    return "$SAXNotSupportedException";
  }
  if (!strcmp(owner, "javax.xml.xpath.XPathException")) {
    return "$XPathException";
  }
  if (!strcmp(owner, "javax.xml.xpath.XPathExpressionException")) {
    return "$XPathExpressionException";
  }
  if (!strcmp(owner, "javax.xml.xpath.XPathFunctionException")) {
    return "$XPathFunctionException";
  }
  if (!strcmp(owner, "javax.xml.xpath.XPathFactoryConfigurationException")) {
    return "$XPathFactoryConfigurationException";
  }
  static const char *const interfaces[] = {
      "ContentHandler",  "DocumentHandler",    "DTDHandler",
      "ErrorHandler",    "EntityResolver",     "ext.EntityResolver2",
      "ext.DeclHandler", "ext.LexicalHandler", NULL};
  if (!strncmp(owner, "org.xml.sax.", 12)) {
    for (int i = 0; interfaces[i]; i++) {
      if (!strcmp(owner + 12, interfaces[i])) {
        return "any";
      }
    }
  }
  if (!strcmp(owner, "org.xml.sax.Attributes") ||
      !strcmp(owner, "org.xml.sax.helpers.AttributesImpl")) {
    return "$SaxAttrs";
  }
  if (!strcmp(owner, "org.xml.sax.ext.Attributes2") ||
      !strcmp(owner, "org.xml.sax.ext.Attributes2Impl")) {
    return "$SaxAttrs2";
  }
  if (!strcmp(owner, "org.xml.sax.AttributeList") ||
      !strcmp(owner, "org.xml.sax.helpers.AttributeListImpl")) {
    return "$SaxList";
  }
  if (!strcmp(owner, "org.xml.sax.Locator") ||
      !strcmp(owner, "org.xml.sax.helpers.LocatorImpl")) {
    return "$SaxLocator";
  }
  if (!strcmp(owner, "org.xml.sax.ext.Locator2") ||
      !strcmp(owner, "org.xml.sax.ext.Locator2Impl")) {
    return "$SaxLocator2";
  }
  if (!strcmp(owner, "org.xml.sax.helpers.NamespaceSupport")) {
    return "$SaxNamespaces";
  }
  if (!strcmp(owner, "org.xml.sax.InputSource")) {
    return "$SaxInput";
  }
  if (!strcmp(owner, "org.xml.sax.SAXException")) {
    return "$SaxException";
  }
  if (!strcmp(owner, "org.xml.sax.SAXParseException")) {
    return "$SaxParseException";
  }
  if (!strcmp(owner, "org.xml.sax.helpers.XMLFilterImpl") ||
      !strcmp(owner, "org.xml.sax.XMLReader") ||
      !strcmp(owner, "org.xml.sax.XMLFilter")) {
    return "$SaxFilter";
  }
  if (!strcmp(owner, "javax.xml.transform.sax.SAXSource")) {
    return "$SaxSource";
  }
  if (!strcmp(owner, "javax.xml.transform.sax.SAXResult")) {
    return "$SaxResult";
  }
  return NULL;
}

static const char xml_sax_support[] =
    /* Store declaration and specification flags with each entry so removals preserve
       alignment. */
    "class $SaxAttrs { "
    "rows:any[]=[]; "
    "constructor(src:any=null){if(src!==null)this.setAttributes(src);} "
    "getLength():number{return this.rows.length;}clear(){this.rows=[];} "
    "getIndex(a:any,b:any=null):number{for(let i=0;i<this.rows.length;i++){let "
    "x=this.rows[i];if(b===null?x[2]===a:(x[0]===a&&x[1]===b))return i;}return -1;} "
    "index(a:any,b:any):number{return typeof a==='number'?a:this.getIndex(a,b);} "
    "get(i:number,k:number):any{return i<0||i>=this.rows.length?null:this.rows[i][k];} "
    "checked(i:number):any[]{if(i<0||i>=this.rows.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.rows[i];} "
    "getURI(i:number):any{return this.get(i,0);}getLocalName(i:number):any{return "
    "this.get(i,1);}getQName(i:number):any{return this.get(i,2);} "
    "getType(a:any,b:any=null):any{return "
    "this.get(this.index(a,b),3);}getValue(a:any,b:any=null):any{return "
    "this.get(this.index(a,b),4);} "
    "addAttribute(u:string,l:string,q:string,t:string,v:string){this.rows.push([u,l,q,"
    "t,v,t!=='CDATA',true]);} "
    "setAttributes(src:any){this.clear();for(let "
    "i=0;i<src.getLength();i++){this.addAttribute(src.getURI(i),src.getLocalName(i),"
    "src.getQName(i),src.getType(i),src.getValue(i));if(src instanceof "
    "$SaxAttrs2){this.rows[i][5]=src.isDeclared(i);this.rows[i][6]=src.isSpecified(i);}"
    "}} "
    "removeAttribute(i:number){this.checked(i);this.rows.splice(i,1);} "
    "setAttribute(i:number,u:string,l:string,q:string,t:string,v:string){let "
    "x=this.checked(i);x[0]=u;x[1]=l;x[2]=q;x[3]=t;x[4]=v;} "
    "setURI(i:number,s:string){this.checked(i)[0]=s;}setLocalName(i:number,s:string){"
    "this.checked(i)[1]=s;}setQName(i:number,s:string){this.checked(i)[2]=s;}setType(i:"
    "number,s:string){this.checked(i)[3]=s;}setValue(i:number,s:string){this.checked(i)"
    "[4]=s;} "
    "} "
    "class $SaxAttrs2 extends $SaxAttrs { "
    "constructor(src:any=null){super(src);} "
    "flag(a:any,b:any,k:number):boolean{let i=this.index(a,b);if(i<0&&typeof "
    "a!=='number')throw new Error('IllegalArgumentException');return "
    "this.checked(i)[k];} "
    "isDeclared(a:any,b:any=null):boolean{return "
    "this.flag(a,b,5);}isSpecified(a:any,b:any=null):boolean{return this.flag(a,b,6);} "
    "setDeclared(i:number,v:boolean){this.checked(i)[5]=v;}setSpecified(i:number,v:"
    "boolean){this.checked(i)[6]=v;} "
    "} "
    "class $SaxList { "
    "attrs:any=new "
    "$SaxAttrs();constructor(src:any=null){if(src!==null)this.setAttributeList(src);} "
    "getLength():number{return this.attrs.getLength();}getName(i:number):any{return "
    "this.attrs.getQName(i);}getType(a:any):any{return "
    "this.attrs.getType(a);}getValue(a:any):any{return this.attrs.getValue(a);} "
    "clear(){this.attrs.clear();}addAttribute(n:string,t:string,v:string){this.attrs."
    "addAttribute('',n,n,t,v);}removeAttribute(n:string){let "
    "i=this.attrs.getIndex(n);if(i>=0)this.attrs.removeAttribute(i);} "
    "setAttributeList(src:any){this.clear();for(let "
    "i=0;i<src.getLength();i++)this.addAttribute(src.getName(i),src.getType(i),src."
    "getValue(i));} "
    "} "
    /* Locator copies capture the position at the time of an event. */
    "class $SaxLocator { "
    "pub:any=null;sys:any=null;line:number=0;col:number=0; "
    "constructor(src:any=null){if(src!==null){this.pub=src.getPublicId();this.sys=src."
    "getSystemId();this.line=src.getLineNumber();this.col=src.getColumnNumber();}} "
    "getPublicId():any{return "
    "this.pub;}setPublicId(v:any){this.pub=v;}getSystemId():any{return "
    "this.sys;}setSystemId(v:any){this.sys=v;} "
    "getLineNumber():number{return "
    "this.line;}setLineNumber(v:number){this.line=v;}getColumnNumber():number{return "
    "this.col;}setColumnNumber(v:number){this.col=v;} "
    "} "
    "class $SaxLocator2 extends $SaxLocator { "
    "encoding:any=null;version:any=null;constructor(src:any=null){super(src);if(src "
    "instanceof "
    "$SaxLocator2){this.encoding=src.getEncoding();this.version=src.getXMLVersion();}} "
    "getEncoding():any{return "
    "this.encoding;}setEncoding(v:any){this.encoding=v;}getXMLVersion():any{return "
    "this.version;}setXMLVersion(v:any){this.version=v;} "
    "} "
    "class $SaxException extends $JavaThrowable { "
    "constructor(m:any=null,c:any=null){super('org.xml.sax.SAXException',null,null);if("
    "m!==null&&typeof "
    "m!=='string'){this.cause=m;this.message=$androidLibcore?null:m.toString();}else{"
    "this.message=m;this.cause=c;}} "
    "getCause():any{return $androidLibcore?null:this.cause;} "
    "getException():any{return this.cause;}getMessage():any{let "
    "c:any=this.cause;return "
    "this.message===null&&c!==null?c.getMessage():this.message;} "
    "toString():string{let m=this.getMessage();let c:any=this.cause;return "
    "this.typeName+(m===null?'':': '+m)+(c===null?'':'\\n'+c.toString());} "
    "} "
    "class $SAXNotRecognizedException extends $SaxException "
    "{constructor(m:any=null){super(m);this.typeName='org.xml.sax."
    "SAXNotRecognizedException';}} "
    "class $SAXNotSupportedException extends $SaxException "
    "{constructor(m:any=null){super(m);this.typeName='org.xml.sax."
    "SAXNotSupportedException';}} "
    "class $XmlFactoryError extends $JavaThrowable { "
    "constructor(name:string,a:any,b:any){super(name,null,null);if(typeof "
    "a==='string'||a===null){this.message=a;this.cause=b;}else{this.cause=a;this."
    "message=b===undefined?a.toString():b;}if(this.cause===undefined)this.cause=null;} "
    "getException():any{return this.cause;} "
    "getMessage():any{let c:any=this.cause;if(this.message!==null||c===null)return "
    "this.message;let msg=c.getMessage();return "
    "msg===null&&this.typeName==='javax.xml.stream.FactoryConfigurationError'?'class "
    "'+c.typeName:msg;} "
    "} "
    "class $ParserFactoryError extends $XmlFactoryError "
    "{constructor(a:any=null,b?:any){super('javax.xml.parsers."
    "FactoryConfigurationError',a,b);}} "
    "class $TransformerFactoryError extends $XmlFactoryError "
    "{constructor(a:any=null,b?:any){super('javax.xml.transform."
    "TransformerFactoryConfigurationError',a,b);}} "
    "class $StreamFactoryError extends $XmlFactoryError "
    "{constructor(a:any=null,b:any=null){super('javax.xml.stream."
    "FactoryConfigurationError',a,b);}} "
    "class $XmlStreamException extends $JavaThrowable { "
    "loc:any=null;nested:any=null; "
    "constructor(a:any=null,b:any=null,c:any=null){super('javax.xml.stream."
    "XMLStreamException',null,null);if(a instanceof "
    "$JavaThrowable){this.cause=a;this.nested=a;this.message=a.toString();}else "
    "if(b!==null&&typeof "
    "b.getLineNumber==='function'){this.loc=b;this.nested=c;this.message='ParseError "
    "at [row,col]:['+b.getLineNumber()+','+b.getColumnNumber()+']\\nMessage: "
    "'+a;}else{this.message=a;this.cause=b;this.nested=b;}} "
    "getMessage():any{return this.message;} "
    "getNestedException():any{return this.nested;}getLocation():any{return this.loc;} "
    "} "
    "class $TransformException extends $JavaThrowable { "
    "loc:any=null; "
    "constructor(a:any,b:any=null,c:any=null){super('javax.xml.transform."
    "TransformerException',null,null);if(a instanceof "
    "$JavaThrowable){this.cause=a;this.message=a.toString();}else{if(b instanceof "
    "$JavaThrowable)this.cause=b;else{this.loc=b;this.cause=c;}this.message=a?a:this."
    "cause===null?'':this.cause.toString();}} "
    "getException():any{return "
    "this.cause;}initCause(c:any):any{if(this.cause!==null)throw new "
    "Error('IllegalStateException');if(c===this)throw new "
    "Error('IllegalArgumentException');this.cause=c;return this;} "
    "getLocator():any{return this.loc;}setLocator(loc:any){this.loc=loc;} "
    "getLocationAsString():any{if(this.loc===null)return null;let s='';let "
    "system=this.loc.getSystemId();if(system!==null)s+='; SystemID: '+system;let "
    "line=this.loc.getLineNumber();let col=this.loc.getColumnNumber();if(line)s+='; "
    "Line#: '+line;if(col)s+='; Column#: '+col;return s;} "
    "getMessageAndLocation():string{return "
    "this.message+(this.loc===null?'':this.getLocationAsString());} "
    "} "
    "class $TransformConfigException extends $TransformException "
    "{constructor(a:any='Configuration "
    "Error',b:any=null,c:any=null){super(a,b,c);this.typeName='javax.xml.transform."
    "TransformerConfigurationException';}} "
    "class $XPathException extends $JavaThrowable "
    "{constructor(m:any){super('javax.xml.xpath.XPathException',null,null);if(m===null)"
    "throw new Error('NullPointerException');this.message=m.toString();if(typeof "
    "m!=='string')this.cause=m;}} "
    "class $XPathExpressionException extends $XPathException "
    "{constructor(m:any){super(m);this.typeName='javax.xml.xpath."
    "XPathExpressionException';}} "
    "class $XPathFunctionException extends $XPathExpressionException "
    "{constructor(m:any){super(m);this.typeName='javax.xml.xpath."
    "XPathFunctionException';}} "
    "class $XPathFactoryConfigurationException extends $XPathException "
    "{constructor(m:any){super(m);this.typeName='javax.xml.xpath."
    "XPathFactoryConfigurationException';}} "
    "class $SaxParseException extends $SaxException { "
    "loc:any;constructor(m:any,...a:any[]){super(m,a.length<3?(a.length===2?a[1]:null):"
    "(a.length===5?a[4]:null));this.typeName='org.xml.sax.SAXParseException';if(a."
    "length<3){this.loc=new "
    "$SaxLocator(a[0]);if(a[0]===null){this.loc.line=-1;this.loc.col=-1;}}else{this."
    "loc=new "
    "$SaxLocator();this.loc.pub=a[0];this.loc.sys=a[1];this.loc.line=a[2];this.loc.col="
    "a[3];}} "
    "getPublicId():any{return this.loc.pub;}getSystemId():any{return "
    "this.loc.sys;}getLineNumber():number{return "
    "this.loc.line;}getColumnNumber():number{return this.loc.col;} "
    "toString():string{let s=this.typeName;let "
    "x=this.loc;if(x.pub!==null)s+='publicId: '+x.pub+'; "
    "';if(x.sys!==null)s+='systemId: '+x.sys+'; ';if(x.line!==-1)s+='lineNumber: "
    "'+x.line+'; ';if(x.col!==-1)s+='columnNumber: '+x.col+'; ';let "
    "m=this.getMessage();return m===null?s:s+m;} "
    "} "
    /* Namespace scopes record declarations independently from effective bindings. */
    "class $SaxPrefixes { "
    "items:any[];pos:number=0;constructor(items:any[]){this.items=items;} "
    "hasMoreElements():boolean{return "
    "this.pos<this.items.length;}nextElement():any{if(!this.hasMoreElements())throw "
    "new Error('NoSuchElementException');return this.items[this.pos++];} "
    "} "
    "class $SaxNamespaces { "
    "scopes:any[]=[];prefixes:any[]=[];uris:any[]=[];declared:any[]=[];xmlns:boolean="
    "false; "
    "constructor(){this.reset();} "
    "reset(){this.scopes=[];this.prefixes=['xml'];this.uris=['http://www.w3.org/XML/"
    "1998/namespace'];this.declared=['xml'];this.xmlns=false;} "
    "pushContext(){this.scopes.push([this.prefixes,this.uris,this.declared]);this."
    "prefixes=this.prefixes.slice();this.uris=this.uris.slice();this.declared=[];} "
    "popContext(){if(!this.scopes.length)throw new Error('EmptyStackException');let "
    "s=this.scopes.pop();this.prefixes=s[0];this.uris=s[1];this.declared=s[2];} "
    "declarePrefix(p:string,u:string):boolean{if(p==='xml'||p==='xmlns')return "
    "false;this.declared.push(p);let "
    "i=this.prefixes.indexOf(p);if(i<0){this.prefixes.push(p);this.uris.push(u);}else "
    "this.uris[i]=u;return true;} "
    "getURI(p:string):any{let i=this.prefixes.indexOf(p);return "
    "i<0||(p===''&&this.uris[i]==='')?null:this.uris[i];} "
    "getPrefix(u:string):any{for(let "
    "i=this.prefixes.length-1;i>=0;i--)if(this.prefixes[i]!==''&&this.uris[i]===u)"
    "return this.prefixes[i];return null;} "
    "getPrefixes(u:any=null):any{let out:any[]=[];for(let "
    "i=0;i<this.prefixes.length;i++){let "
    "p=this.prefixes[i];if(p!==''&&(u===null||this.uris[i]===u))out.push(p);}return "
    "new $SaxPrefixes(out);} "
    "getDeclaredPrefixes():any{return new $SaxPrefixes(this.declared.slice());} "
    "isNamespaceDeclUris():boolean{return "
    "this.xmlns;}setNamespaceDeclUris(v:boolean){if(this.scopes.length)throw new "
    "Error('IllegalStateException');if(v===this.xmlns)return;if(!v){this.reset();"
    "return;}this.xmlns=true;this.prefixes.push('xmlns');this.uris.push('http://"
    "www.w3.org/xmlns/2000/');this.declared.push('xmlns');} "
    "processName(q:string,parts:any[],attr:boolean):any{let i=q.indexOf(':');let "
    "p=i<0?'':q.substring(0,i);let "
    "u=this.getURI(p);if(i>=0&&(u===null||(!attr&&p==='xmlns')))return "
    "null;if(i<0&&attr)u=this.xmlns&&q==='xmlns'?this.getURI('xmlns'):'';parts[0]=u==="
    "null?'':u;parts[1]=q.substring(i+1);parts[2]=q;return parts;} "
    "} "
    /* Reuse the Java stream adapter without opening a source or consuming input. */
    "class $SaxInput { "
    "pub:any=null;sys:any=null;encoding:any=null;bytes:any=null;reader:any=null; "
    "constructor(x:any=null){if(typeof x==='string')this.sys=x;else "
    "if(x!==null){if(x.chars)this.reader=x;else this.bytes=x;}} "
    "getPublicId():any{return "
    "this.pub;}setPublicId(v:any){this.pub=v;}getSystemId():any{return "
    "this.sys;}setSystemId(v:any){this.sys=v;} "
    "getByteStream():any{return "
    "this.bytes;}setByteStream(v:any){this.bytes=v;}getCharacterStream():any{return "
    "this.reader;}setCharacterStream(v:any){this.reader=v;} "
    "getEncoding():any{return this.encoding;}setEncoding(v:any){this.encoding=v;} "
    "isEmpty():boolean{if(this.pub!==null||this.sys!==null)return "
    "false;try{if(this.bytes!==null&&this.bytes.available()>0)return "
    "false;if(this.reader!==null){if(!this.reader.markSupported())return "
    "false;this.reader.mark(1);let c=this.reader.read();this.reader.reset();return "
    "c===-1;}return true;}catch(e){return false;}} "
    "} "
    "class $SaxSource { "
    "input:any=null;reader:any=null;constructor(...a:any[]){if(a.length===2){this."
    "reader=a[0];this.input=a[1];}else if(a.length===1)this.input=a[0];} "
    "setInputSource(x:any){this.input=x;}getInputSource():any{return "
    "this.input;}setXMLReader(x:any){this.reader=x;}getXMLReader():any{return "
    "this.reader;} "
    "setSystemId(s:any){if(this.input===null)this.input=new "
    "$SaxInput();this.input.setSystemId(s);}getSystemId():any{return "
    "this.input===null?null:this.input.getSystemId();}isEmpty():boolean{return "
    "this.input===null||this.input.isEmpty();} "
    "} "
    "class $SaxResult { "
    "handler:any;lexical:any=null;sys:any=null;constructor(h:any=null){this.handler=h;}"
    "getHandler():any{return "
    "this.handler;}setHandler(h:any){this.handler=h;}getLexicalHandler():any{return "
    "this.lexical;}setLexicalHandler(l:any){this.lexical=l;}getSystemId():any{return "
    "this.sys;}setSystemId(s:any){this.sys=s;} "
    "} "
    /* Filters chain registrations and forward events to the corresponding handler. */
    "class $SaxFilter { "
    "parse(input:any){let "
    "p=this.upstream();p.setEntityResolver(this);p.setDTDHandler(this);p."
    "setContentHandler(this);p.setErrorHandler(this);p.parse(input);} "
    "parent:any;content:any=null;dtd:any=null;resolver:any=null;errors:any=null;"
    "locator:any=null;constructor(p:any=null){this.parent=p;} "
    "getParent():any{return this.parent;}setParent(p:any){this.parent=p;} "
    "getContentHandler():any{return "
    "this.content;}setContentHandler(h:any){this.content=h;}getDTDHandler():any{return "
    "this.dtd;}setDTDHandler(h:any){this.dtd=h;} "
    "getErrorHandler():any{return "
    "this.errors;}setErrorHandler(h:any){this.errors=h;}getEntityResolver():any{return "
    "this.resolver;}setEntityResolver(h:any){this.resolver=h;} "
    "upstream():any{if(this.parent===null)throw new "
    "Error('SAXNotRecognizedException');return this.parent;} "
    "getFeature(n:string):boolean{return "
    "this.upstream().getFeature(n);}setFeature(n:string,v:boolean){this.upstream()."
    "setFeature(n,v);} "
    "getProperty(n:string):any{return "
    "this.upstream().getProperty(n);}setProperty(n:string,v:any){this.upstream()."
    "setProperty(n,v);} "
    "setDocumentLocator(l:any){this.locator=l;if(this.content!==null)this.content."
    "setDocumentLocator(l);} "
    "resolveEntity(p:any,s:any):any{return "
    "this.resolver===null?null:this.resolver.resolveEntity(p,s);} "
    "startDocument(){if(this.content!==null)this.content.startDocument();} "
    "endDocument(){if(this.content!==null)this.content.endDocument();} "
    "startPrefixMapping(a:any,b:any){if(this.content!==null)this.content."
    "startPrefixMapping(a,b);} "
    "endPrefixMapping(a:any){if(this.content!==null)this.content.endPrefixMapping(a);} "
    "startElement(a:any,b:any,c:any,d:any){if(this.content!==null)this.content."
    "startElement(a,b,c,d);} "
    "endElement(a:any,b:any,c:any){if(this.content!==null)this.content.endElement(a,b,"
    "c);} "
    "characters(a:any,b:any,c:any){if(this.content!==null)this.content.characters(a,b,"
    "c);} "
    "ignorableWhitespace(a:any,b:any,c:any){if(this.content!==null)this.content."
    "ignorableWhitespace(a,b,c);} "
    "processingInstruction(a:any,b:any){if(this.content!==null)this.content."
    "processingInstruction(a,b);} "
    "skippedEntity(a:any){if(this.content!==null)this.content.skippedEntity(a);} "
    "notationDecl(a:any,b:any,c:any){if(this.dtd!==null)this.dtd.notationDecl(a,b,c);} "
    "unparsedEntityDecl(a:any,b:any,c:any,d:any){if(this.dtd!==null)this.dtd."
    "unparsedEntityDecl(a,b,c,d);} "
    "warning(a:any){if(this.errors!==null)this.errors.warning(a);} "
    "error(a:any){if(this.errors!==null)this.errors.error(a);} "
    "fatalError(a:any){if(this.errors!==null)this.errors.fatalError(a);} "
    "} ";
