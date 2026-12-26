/* StAX events carry supplied data. DTD and entity names never trigger I/O. */
static inline const char *xml_stax_io_type(const char *owner) {
  if (!strcmp(owner, "javax.xml.stream.XMLInputFactory")) {
    return "$XmlInput";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLOutputFactory")) {
    return "$XmlOutput";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLStreamReader") ||
      !strcmp(owner, "javax.xml.stream.util.StreamReaderDelegate")) {
    return "$XmlReader";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLEventReader") ||
      !strcmp(owner, "javax.xml.stream.util.EventReaderDelegate")) {
    return "$XmlEvents";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLStreamWriter") ||
      !strcmp(owner, "javax.xml.stream.XMLEventWriter")) {
    return "$XmlWriter";
  }
  return NULL;
}

static const char *xml_stax_type(const char *owner) {
  const char *io = xml_stax_io_type(owner);
  if (io) {
    return io;
  }
  if (!strcmp(owner, "javax.xml.namespace.QName")) {
    return "$StaxName";
  }
  if (!strcmp(owner, "javax.xml.stream.XMLEventFactory")) {
    return "$StaxFactory";
  }
  if (!strcmp(owner, "javax.xml.stream.Location")) {
    return "$StaxLocation";
  }
  const char *prefix = "javax.xml.stream.events.";
  static const char *const names[] = {"XMLEvent",
                                      "StartElement",
                                      "EndElement",
                                      "StartDocument",
                                      "EndDocument",
                                      "Characters",
                                      "Attribute",
                                      "Namespace",
                                      "Comment",
                                      "DTD",
                                      "ProcessingInstruction",
                                      "EntityReference",
                                      NULL};
  if (!strncmp(owner, prefix, strlen(prefix))) {
    for (int i = 0; names[i]; i++) {
      if (!strcmp(owner + strlen(prefix), names[i])) {
        return "$StaxEvent";
      }
    }
  }
  return NULL;
}

static const char *sdk_call(Java *j, const char *owner, Lexer *look);
static void arguments(Java *j);

static const char *xml_stax_call(Java *j) {
  Lexer look;
  const char *owner = "javax.xml.stream.XMLEventFactory";
  const char *method = sdk_call(j, owner, &look);
  if (!method) {
    owner = "javax.xml.stream.XMLInputFactory";
    method = sdk_call(j, owner, &look);
  }
  if (!method) {
    owner = "javax.xml.stream.XMLOutputFactory";
    method = sdk_call(j, owner, &look);
  }
  if (!method) {
    owner = "javax.xml.namespace.QName";
    method = sdk_call(j, owner, &look);
    if (!method || strcmp(method, "valueOf")) {
      return NULL;
    }
  } else if (strcmp(method, "newInstance") && strcmp(method, "newFactory") &&
             strcmp(method, "newDefaultFactory")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  if (xml_stax_io_type(owner)) {
    j->xml_stax_io = j->redirect = 1;
  }
  j->xml_stax = 1;
  write_word(j, format(j, "%s.%s", xml_stax_type(owner), method));
  arguments(j);
  return owner;
}

static const char xml_stax_support[] =
    "class $StaxName { "
    "u:string;l:string;p:string; "
    "constructor(...a:any[]){this.u=a.length===1||a[0]===null?'':a[0];this.l=a.length=="
    "=1?a[0]:a[1];this.p=a.length<3?'':a[2];if(this.l===null||this.p===null)throw new "
    "Error('IllegalArgumentException');} "
    "getNamespaceURI():string{return this.u;}getLocalPart():string{return "
    "this.l;}getPrefix():string{return this.p;} "
    "equals(x:any):boolean{return x!==null&&this.u===x.u&&this.l===x.l;} "
    "stringHash(s:string):number{let h=0;for(let "
    "i=0;i<s.length;i++)h=(31*h+s.charCodeAt(i))|0;return h;}hashCode():number{return "
    "this.stringHash(this.u)^this.stringHash(this.l);} "
    "toString():string{return this.u?'{'+this.u+'}'+this.l:this.l;} "
    "static valueOf(s:any):any{if(s===null)throw new "
    "Error('IllegalArgumentException');if(!s.startsWith('{'))return new "
    "$StaxName(s);let i=s.indexOf('}');if(i<=1)throw new "
    "Error('IllegalArgumentException');return new "
    "$StaxName(s.substring(1,i),s.substring(i+1));} "
    "} "
    "class $StaxLocation { "
    "getLineNumber():number{return -1;}getColumnNumber():number{return "
    "-1;}getCharacterOffset():number{return -1;}getPublicId():any{return "
    "null;}getSystemId():any{return null;} "
    "} "
    "class $StaxIterator { "
    "a:any[];i:number=0;constructor(a:any[]){this.a=a;} "
    "hasNext():boolean{return "
    "this.i<this.a.length;}next():any{if(!this.hasNext())throw new "
    "Error('NoSuchElementException');return this.a[this.i++];}remove(){throw new "
    "Error('UnsupportedOperationException');} "
    "} "
    "class $StaxEvent { "
    "kind:number;location:any;name:any=null;data:any=null;target:any=null;decl:any="
    "null;context:any=null;attrs:any[]=[];spaces:any[]=[];cdata:boolean=false;"
    "ignorable:boolean=false; "
    "encoding:string='UTF-8';version:string='1.0';standalone:boolean=true;hasEncoding:"
    "boolean=true;hasStandalone:boolean=false; "
    "constructor(k:number,l:any){this.kind=k;this.location=l;} "
    "getLocation():any{return this.location;}getEventType():number{return "
    "this.kind;}getSchemaType():any{return null;} "
    "isStartElement():boolean{return this.kind===1;}isEndElement():boolean{return "
    "this.kind===2;}isProcessingInstruction():boolean{return "
    "this.kind===3;}isCharacters():boolean{return "
    "this.kind===4;}isStartDocument():boolean{return "
    "this.kind===7;}isEndDocument():boolean{return "
    "this.kind===8;}isEntityReference():boolean{return "
    "this.kind===9;}isAttribute():boolean{return "
    "this.kind===10;}isNamespace():boolean{return this.kind===13;} "
    "castEvent(k:number):any{if(this.kind!==k)throw new "
    "Error('ClassCastException');return this;}asStartElement():any{return "
    "this.castEvent(1);}asEndElement():any{return "
    "this.castEvent(2);}asCharacters():any{return this.castEvent(4);} "
    "getData():any{return this.data;}getText():any{return "
    "this.data;}getValue():any{return this.data;}getTarget():any{return "
    "this.target;}getName():any{return this.name;}getDeclaration():any{return "
    "this.decl;} "
    "getDocumentTypeDeclaration():any{return this.data;}getProcessedDTD():any{return "
    "null;}getEntities():any{return null;}getNotations():any{return null;} "
    "isCData():boolean{return this.cdata;}isIgnorableWhiteSpace():boolean{return "
    "this.ignorable;}isWhiteSpace():boolean{if(!this.data)return false;for(let "
    "i=0;i<this.data.length;i++){let "
    "c=this.data.charCodeAt(i);if(c!==32&&c!==9&&c!==10&&c!==13)return false;}return "
    "true;} "
    "getDTDType():string{return 'CDATA';}isSpecified():boolean{return false;} "
    "getPrefix():string{return "
    "this.name.l;}isDefaultNamespaceDeclaration():boolean{return !this.name.l;} "
    "getNamespaceURI(p:any=null):any{if(this.kind===13)return "
    "this.data;if(this.name.p===p)return this.name.u;if(this.context!==null)return "
    "this.context.getNamespaceURI(p);return null;} "
    "getNamespaceContext():any{return this.context;}getAttributes():any{return new "
    "$StaxIterator(this.attrs);}getNamespaces():any{return new "
    "$StaxIterator(this.spaces);} "
    "getAttributeByName(q:any):any{for(let "
    "i=0;i<this.attrs.length;i++)if(this.attrs[i].name.equals(q))return "
    "this.attrs[i];return null;} "
    "addAttributes(it:any){if(it===null)return;while(it.hasNext()){let a=it.next();let "
    "old=this.getAttributeByName(a.name);if(old===null)this.attrs.push(a);else "
    "this.attrs[this.attrs.indexOf(old)]=a;}} "
    "addNamespaces(it:any){if(it!==null)while(it.hasNext())this.spaces.push(it.next());"
    "} "
    "getCharacterEncodingScheme():string{return "
    "this.encoding;}getVersion():string{return "
    "this.version;}encodingSet():boolean{return "
    "this.hasEncoding;}standaloneSet():boolean{return "
    "this.hasStandalone;}isStandalone():boolean{return this.standalone;} "
    "getSystemId():any{let id=this.location.getSystemId();return id===null?'':id;} "
    "qualified():string{let n=this.name;return n.p?n.p+':'+n.l:n.l;} "
    "escapeData():string{let out='';for(let i=0;i<this.data.length;i++){let "
    "c=this.data.charAt(i);out+=c==='&'?'&amp;':c==='<'?'&lt;':c==='>'?'&gt;':c."
    "charCodeAt(0)===34?'&quot;':c;}return out;} "
    "encoded():string{ "
    "if(this.kind===4)return this.cdata?'<![CDATA['+this.data+']]>':this.escapeData(); "
    "if(this.kind===5)return '<!--'+this.data+'-->';if(this.kind===11)return "
    "this.data; "
    "if(this.kind===3)return '<?'+this.target+(this.data===null?'':' "
    "'+this.data)+'?>'; "
    "if(this.kind===7)return '<?xml version=\"'+this.version+'\" "
    "encoding='+\"'\"+this.encoding+\"'\"+(this.hasStandalone?(this.standalone?\" "
    "standalone='yes'\":\" standalone='no'\"):'')+'?>'; "
    "if(this.kind===8)return '';if(this.kind===9)return '&'+this.name+';'; "
    "if(this.kind===10||this.kind===13)return "
    "(this.kind===13?(this.name.l?'xmlns:'+this.name.l:'xmlns'):this.qualified())+\"='"
    "\"+this.data+\"'\"; "
    "if(this.kind===2)return '</'+this.qualified()+'>'; "
    "let out='<'+(this.name.u?\"['\"+this.name.u+\"']:\":'')+this.qualified();for(let "
    "i=0;i<this.attrs.length;i++)out+=' '+this.attrs[i].encoded();for(let "
    "j=0;j<this.spaces.length;j++)out+=' '+this.spaces[j].encoded();return out+'>';} "
    "writeAsEncodedUnicode(w:any){w.write(this.encoded());} "
    "} "
    "class $StaxFactory { "
    "location:any=new $StaxLocation(); "
    "static newDefaultFactory():any{return new $StaxFactory();}static "
    "newFactory():any{return new $StaxFactory();}static newInstance():any{return new "
    "$StaxFactory();} "
    "setLocation(l:any){this.location=l===null?new $StaxLocation():l;} "
    "event(k:number):any{return new $StaxEvent(k,this.location);} "
    "createAttribute(...a:any[]):any{let x=this.event(10);x.name=a.length===4?new "
    "$StaxName(a[1],a[2],a[0]):(typeof a[0]==='string'?new "
    "$StaxName(a[0]):a[0]);x.data=a[a.length-1];return x;} "
    "createNamespace(...a:any[]):any{let x=this.event(13);let "
    "p=a.length===2&&a[0]?a[0]:'';x.name=new "
    "$StaxName('http://www.w3.org/2000/xmlns/',p,'xmlns');x.data=a[a.length-1];return "
    "x;} "
    "createCharacters(s:string):any{let x=this.event(4);x.data=s;return "
    "x;}createCData(s:string):any{let x=this.createCharacters(s);x.cdata=true;return "
    "x;}createSpace(s:string):any{return "
    "this.createCharacters(s);}createIgnorableSpace(s:string):any{let "
    "x=this.createCharacters(s);x.ignorable=true;return x;} "
    "createComment(s:string):any{let x=this.event(5);x.data=s;return "
    "x;}createDTD(s:string):any{let x=this.event(11);x.data=s;return x;} "
    "createProcessingInstruction(t:string,s:string):any{let "
    "x=this.event(3);x.target=t;x.data=s;return "
    "x;}createEntityReference(n:string,d:any):any{let "
    "x=this.event(9);x.name=n;x.decl=d;return x;} "
    "createStartDocument(...a:any[]):any{let "
    "x=this.event(7);if(a.length){x.hasEncoding=!!a[0];if(a[0])x.encoding=a[0];}if(a."
    "length>=2)x.version=a[1];if(a.length===3){x.hasStandalone=true;x.standalone=a[2];}"
    "return x;} "
    "createEndDocument():any{return this.event(8);} "
    "createStartElement(...a:any[]):any{let x=this.event(1);let i=typeof "
    "a[0]==='object'&&a[0]!==null?1:3;x.name=i===1?a[0]:new "
    "$StaxName(a[1],a[2],a[0]);if(a.length>i){x.addAttributes(a[i]);x.addNamespaces(a["
    "i+1]);}if(a.length===6)x.context=a[5];return x;} "
    "createEndElement(...a:any[]):any{let x=this.event(2);x.name=a.length===2?a[0]:new "
    "$StaxName(a[1],a[2],a[0]);return x;} "
    "} ";

#include "xml_stax_io.h"
