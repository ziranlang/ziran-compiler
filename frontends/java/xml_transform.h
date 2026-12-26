/* In-memory JAXP identity transforms. Never resolve system IDs or stylesheets. */
static const char *xml_transform_type(const char *owner) {
  if (!strcmp(owner, "javax.xml.transform.Source")) {
    return "any";
  }
  if (!strcmp(owner, "javax.xml.transform.Result")) {
    return "any";
  }
  if (!strcmp(owner, "javax.xml.transform.stax.StAXSource")) {
    return "$StaxSource";
  }
  if (!strcmp(owner, "javax.xml.transform.stax.StAXResult")) {
    return "$StaxResult";
  }

  if (!strcmp(owner, "javax.xml.transform.stream.StreamSource")) {
    return "$StreamSource";
  }
  if (!strcmp(owner, "javax.xml.transform.stream.StreamResult")) {
    return "$StreamResult";
  }
  if (!strcmp(owner, "javax.xml.transform.TransformerFactory")) {
    return "$TransformFactory";
  }
  if (!strcmp(owner, "javax.xml.transform.Transformer")) {
    return "$Transformer";
  }
  return NULL;
}

/* Keep chained calls on XML identifiers and output properties on Java String. */
static inline int xml_transform_string_method(const char *owner, const char *name) {
  if (!strcmp(owner, "javax.xml.transform.stream.StreamSource")) {
    return !strcmp(name, "getPublicId") || !strcmp(name, "getSystemId");
  }
  if (!strcmp(owner, "javax.xml.transform.stream.StreamResult")) {
    return !strcmp(name, "getSystemId");
  }
  return !strcmp(owner, "javax.xml.transform.Transformer") &&
         !strcmp(name, "getOutputProperty");
}

static const char *xml_transform_call(Java *j) {
  Lexer look;
  const char *owner = "javax.xml.transform.TransformerFactory";
  const char *method = sdk_call(j, owner, &look);
  if (!method ||
      (strcmp(method, "newInstance") && strcmp(method, "newDefaultInstance"))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->xml_transform = j->xml_dom = j->redirect = 1;
  write_word(j, "new $TransformFactory");
  arguments(j);
  return owner;
}

static const char xml_transform_support[] =
    "class $StreamSource { "
    "input:any=null;reader:any=null;system:any=null;pub:any=null; "
    "constructor(x:any=null,s:any=null){this.system=s;if(typeof "
    "x==='string')this.system=x;else if(x!==null){if(x.chars)this.reader=x;else "
    "this.input=x;}} "
    "getInputStream():any{return this.input;}setInputStream(x:any){this.input=x;} "
    "getReader():any{return this.reader;}setReader(x:any){this.reader=x;} "
    "getPublicId():any{return this.pub;}setPublicId(x:any){this.pub=x;} "
    "getSystemId():any{return this.system;}setSystemId(x:any){this.system=x;} "
    "isEmpty():boolean{return "
    "this.system===null&&this.pub===null&&(this.input===null||this.input.available()==="
    "0)&&(this.reader===null||this.reader.pos>=this.reader.end);} "
    "} "
    "class $StreamResult { "
    "output:any=null;writer:any=null;system:any=null; "
    "constructor(x:any=null){if(typeof x==='string')this.system=x;else "
    "if(x!==null){if(x.chars)this.writer=x;else this.output=x;}} "
    "getOutputStream():any{return this.output;}setOutputStream(x:any){this.output=x;} "
    "getWriter():any{return this.writer;}setWriter(x:any){this.writer=x;} "
    "getSystemId():any{return this.system;}setSystemId(x:any){this.system=x;} "
    "} "
    "class $StaxSource { "
    "stream:any=null;events:any=null;system:any=null; "
    "constructor(reader:any){if(reader===null)throw new "
    "Error('IllegalArgumentException');let e:any;if(reader instanceof "
    "$XmlEvents){this.events=reader;e=reader.peek();}else{this.stream=reader;e=reader;}"
    "let kind=e.getEventType();if(kind!==7&&kind!==1)throw new "
    "Error('IllegalStateException');let "
    "loc=e.getLocation();if(loc!==null)this.system=loc.getSystemId();} "
    "getXMLStreamReader():any{return this.stream;}getXMLEventReader():any{return "
    "this.events;}getSystemId():any{return this.system;}isEmpty():boolean{return "
    "false;}setSystemId(v:any){throw new Error('UnsupportedOperationException');} "
    "} "
    "class $StaxResult { "
    "stream:any=null;events:any=null; "
    "constructor(w:any){if(w===null)throw new "
    "Error('IllegalArgumentException');if(w.eventWriter)this.events=w;else "
    "this.stream=w;} "
    "getXMLStreamWriter():any{return this.stream;}getXMLEventWriter():any{return "
    "this.events;}getSystemId():any{return null;}setSystemId(v:any){throw new "
    "Error('UnsupportedOperationException');} "
    "} "
    "class $TransformFactory { "
    "secure:boolean=false;resolver:any=null; "
    "constructor(provider:any=null){if(provider!==null)throw new "
    "Error('TransformerFactoryConfigurationError');} "
    "newTransformer(style:any=null):any{if(style!==null)throw new "
    "Error('TransformerConfigurationException');return new "
    "$Transformer(this.resolver);} "
    "setURIResolver(x:any){this.resolver=x;}getURIResolver():any{return "
    "this.resolver;} "
    "getFeature(n:string):boolean{return "
    "n==='http://javax.xml.XMLConstants/feature/"
    "secure-processing'?this.secure:n==='http://javax.xml.transform.dom.DOMSource/"
    "feature'||n==='http://javax.xml.transform.dom.DOMResult/feature'||n==='http://"
    "javax.xml.transform.stream.StreamResult/feature';} "
    "setFeature(n:string,b:boolean){if(n!=='http://javax.xml.XMLConstants/feature/"
    "secure-processing')throw new "
    "Error('TransformerConfigurationException');this.secure=b;} "
    "} "
    "class $Transformer { "
    "keys:string[]=[];values:any[]=[];resolver:any;omit:string='no';method:string='xml'"
    "; "
    "constructor(r:any){this.resolver=r;} "
    "setURIResolver(x:any){this.resolver=x;}getURIResolver():any{return "
    "this.resolver;} "
    "setParameter(k:string,v:any){if(v===null)throw new "
    "Error('IllegalArgumentException');let "
    "i=this.keys.indexOf(k);if(i<0){this.keys.push(k);this.values.push(v);}else "
    "this.values[i]=v;} "
    "getParameter(k:string):any{let i=this.keys.indexOf(k);return "
    "i<0?null:this.values[i];} "
    "clearParameters(){this.keys=[];this.values=[];} "
    "reset(){this.clearParameters();this.resolver=null;this.omit='no';this.method='xml'"
    ";} "
    "setOutputProperty(k:string,v:string){if(k==='omit-xml-declaration')this.omit=v;"
    "else if(k==='method'&&(v==='xml'||v==='text'))this.method=v;else throw new "
    "Error('IllegalArgumentException');} "
    "getOutputProperty(k:string):any{if(k==='omit-xml-declaration')return "
    "this.omit;if(k==='method')return this.method;if(k==='encoding')return "
    "'UTF-8';if(k==='version')return '1.0';if(k==='indent'||k==='standalone')return "
    "'no';if(k==='media-type')return "
    "'text/"
    "xml';if(k==='cdata-section-elements'||k==='doctype-public'||k==='doctype-system')"
    "return null;throw new Error('IllegalArgumentException');} "
    "escape(s:string,attr:boolean):string{let out='';for(let i=0;i<s.length;i++){let "
    "c=s.charAt(i);out+=c==='&'?'&amp;':c==='<'?'&lt;':c==='>'?'&gt;':attr&&c==='\"'?'&"
    "quot;':c==='\\r'?'&#13;':attr&&c==='\\n'?'&#10;':attr&&c==='\\t'?'&#9;':c;}return "
    "out;} "
    "serialize(n:any,prefixes:string[],uris:string[]):string{ "
    "let k=n.kind;let text=this.method==='text'; "
    "if(k===3||k===4)return "
    "text?n.value:k===4?'<![CDATA['+n.value+']]>':this.escape(n.value,false); "
    "if(k===8)return text?'':'<!--'+n.value+'-->'; "
    "if(k===7)return text?'':'<?'+n.name+(n.value.length?' '+n.value:'')+'?>'; "
    "if(k!==1&&k!==9&&k!==11)throw new Error('TransformerException'); "
    "let "
    "s='';if(k===1&&!text){s='<'+n.name;prefixes=prefixes.slice();uris=uris.slice(); "
    "for(let i=0;i<n.attrs.length;i++){let a=n.attrs[i];s+=' "
    "'+a.name+'=\"'+this.escape(a.value,true)+'\"';} "
    "for(let j=0;j<n.attrs.length;j++){let "
    "attr=n.attrs[j];if(attr.name==='xmlns'||attr.prefix==='xmlns'){prefixes.push(attr."
    "name==='xmlns'?'':attr.local);uris.push(attr.value);}} "
    "for(let a=-1;a<n.attrs.length;a++){let x=a<0?n:n.attrs[a];let "
    "p=x.prefix===null?'':x.prefix;if(p==='xml'||p==='xmlns'||(a>=0&&p===''))continue; "
    "let uri=x.uri===null?'':x.uri;let bound='';for(let "
    "b=prefixes.length-1;b>=0;b--)if(prefixes[b]===p){bound=uris[b];break;} "
    "if(bound!==uri){s+=' "
    "xmlns'+(p===''?'':':'+p)+'=\"'+this.escape(uri,true)+'\"';prefixes.push(p);uris."
    "push(uri);}} "
    "if(n.kids.length===0)return s+'/>';s+='>';} "
    "for(let j=0;j<n.kids.length;j++)s+=this.serialize(n.kids[j],prefixes,uris); "
    "if(k===1&&!text)s+='</'+n.name+'>';return s;} "
    "transform(src:any,dst:any){ "
    "if(!(src instanceof $DomSource))throw new Error('TransformerException');let "
    "n=src.getNode(); "
    "if(dst instanceof $StreamResult){if(dst.writer===null&&dst.output===null)throw "
    "new Error('TransformerException'); "
    "let s=this.method==='text'||this.omit==='yes'?'':'<?xml version=\"1.0\" "
    "encoding=\"UTF-8\"'+(n!==null&&n.kind===9?' standalone=\"no\"':'')+'?>'; "
    "if(n!==null)s+=this.serialize(n,[],[]);if(dst.writer!==null){dst.writer.write(s);"
    "dst.writer.flush();}else{dst.output.write($utfBytes(s,false));dst.output.flush();}"
    "return;} "
    "let target=dst.getNode();if(target===null){target=new "
    "$DomNode(null,9,'#document');dst.setNode(target);} "
    "if(n===null)return;let doc=target.kind===9?target:target.doc; "
    "let nodes=n.kind===9||n.kind===11?n.kids.slice():[n]; "
    "for(let "
    "i=0;i<nodes.length;i++)target.insertBefore(doc.importNode(nodes[i],true),dst."
    "getNextSibling());} "
    "} ";
