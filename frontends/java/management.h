/* Local JMX values preserve the source, order and distinct filtering rules of
 * notifications. */
static const char *management_type(const char *owner) {
  static const struct {
    const char *source, *target;
  } types[] = {
      {"javax.management.Notification", "$ManagedNotice"},
      {"javax.management.AttributeChangeNotification", "$AttributeNotice"},
      {"javax.management.NotificationFilterSupport", "$TypeFilter"},
      {"javax.management.AttributeChangeNotificationFilter", "$AttributeFilter"},
      {"javax.management.Attribute", "$ManagedAttribute"},
      {"javax.management.ObjectName", "$ManagedName"},
      {"javax.management.ObjectInstance", "$ManagedInstance"},
      {"javax.management.ImmutableDescriptor", "$ManagedDescriptor"},
      {"javax.management.Descriptor", "$ManagedDescriptor"},
      {"javax.management.AttributeList", "$ManagedAttributes"},
      {NULL, NULL}};

  for (int i = 0; types[i].source; i++) {
    if (!strcmp(owner, types[i].source)) {
      return types[i].target;
    }
  }
  return NULL;
}

static void enable_management(Java *j) {
  j->management = j->maps = j->sequences = 1;
}

static const char *management_call(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;
  const char *descriptor = "javax.management.ImmutableDescriptor";
  const char *method = sdk_member(j, descriptor, &look);
  if (method && (!strcmp(method, "EMPTY_DESCRIPTOR") ||
                 (!strcmp(method, "union") && token_is(&look, "(")))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_management(j);
    if (!strcmp(method, "union")) {
      write_word(j, "$descriptorUnion");
      arguments(j);
    } else {
      write_word(j, "$emptyDescriptor");
    }
    return descriptor;
  }
  const char *owner = "javax.management.ObjectName";
  const char *name = sdk_member(j, owner, &look);
  if (!name) {
    return NULL;
  }
  int field = !strcmp(name, "WILDCARD"), factory = !strcmp(name, "getInstance");
  if (!field && (!token_is(&look, "(") ||
                 (!factory && strcmp(name, "quote") && strcmp(name, "unquote")))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  enable_management(j);
  if (field) {
    write_word(j, "$wildcardName");
  } else {
    write_word(j, factory                  ? "$managedInstance"
                  : !strcmp(name, "quote") ? "$managedQuote"
                                           : "$managedUnquote");
    arguments(j);
  }
  return field || factory ? owner : "String";
}

static const char management_support[] =
    "class "
    "$ManagedNotice{type:string;source:any;sequence:number;time:number;message:string;"
    "data:any=null; "
    "constructor(type:string,source:any,n:number,t:any=Date.now(),m:string=''){if("
    "source===null)throw new "
    "Error('IllegalArgumentException');this.type=type;this.source=source;this.sequence="
    "n;this.time=typeof t==='number'?t:Date.now();this.message=typeof "
    "t==='number'?m:t;} "
    "getType():string{return this.type;}getSequenceNumber():number{return "
    "this.sequence;}setSequenceNumber(n:number):void{this.sequence=n;}getTimeStamp():"
    "number{return "
    "this.time;}setTimeStamp(t:number):void{this.time=t;}getMessage():string{return "
    "this.message;}getUserData():any{return "
    "this.data;}setUserData(v:any):void{this.data=v;}getSource():any{return "
    "this.source;}setSource(s:any):void{this.source=s;} "
    "toString():string{return "
    "'javax.management.Notification[source='+this.source+'][type='+this.type+']["
    "message='+this.message+']';}} "
    "class $AttributeNotice extends "
    "$ManagedNotice{key:string;kind:string;oldValue:any;newValue:any; "
    "constructor(src:any,n:number,t:number,m:string,key:string,kind:string,before:any,"
    "after:any){super('jmx.attribute.change',src,n,t,m);this.key=key;this.kind=kind;"
    "this.oldValue=before;this.newValue=after;} "
    "getAttributeName():string{return this.key;}getAttributeType():string{return "
    "this.kind;}getOldValue():any{return this.oldValue;}getNewValue():any{return "
    "this.newValue;}} "
    "class $TypeFilter{enabled:any=new "
    "$Sequence('Vector');enableType(s:string):void{if(s===null)throw new "
    "Error('IllegalArgumentException');if(this.enabled.a.indexOf(s)<0)this.enabled.a."
    "push(s);}disableType(s:string):void{const "
    "i=this.enabled.a.indexOf(s);if(i>=0)this.enabled.a.splice(i,1);}disableAllTypes():"
    "void{this.enabled.a.length=0;}getEnabledTypes():any{return this.enabled;} "
    "isNotificationEnabled(n:any):boolean{if(n.type===null)return false;for(let "
    "i=0;i<this.enabled.a.length;i++)if(n.type.startsWith(this.enabled.a[i]))return "
    "true;return false;}} "
    "class $AttributeFilter extends "
    "$TypeFilter{enableAttribute(s:string):void{this.enableType(s);}disableAttribute(s:"
    "string):void{this.disableType(s);}disableAllAttributes():void{this."
    "disableAllTypes();}getEnabledAttributes():any{return "
    "this.enabled;}isNotificationEnabled(n:any):boolean{return n instanceof "
    "$AttributeNotice&&this.enabled.a.indexOf(n.key)>=0;}} "
    "class "
    "$ManagedAttribute{key:string;v:any;constructor(key:string,v:any){if(key===null)"
    "throw new "
    "Error('RuntimeOperationsException');this.key=key;this.v=v;}getName():string{"
    "return this.key;}getValue():any{return this.v;}equals(a:any):boolean{return a "
    "instanceof "
    "$ManagedAttribute&&this.key===a.key&&this.v===a.v;}hashCode():number{return "
    "$keyHash(this.key)^(typeof "
    "this.v==='number'?this.v:$keyHash(this.v));}toString():string{return this.key+' = "
    "'+this.v;}} "
    "function $managedQuote(s:string):string{let out='\"';for(let "
    "i=0;i<s.length;i++){const "
    "c=s.charAt(i);if(c==='\\n')out+='\\\\n';else{if('\"\\\\*?'.indexOf(c)>=0)out+='"
    "\\\\';out+=c;}}return out+'\"';} "
    "function "
    "$managedUnquote(s:string):string{if(s.length<2||s.charAt(0)!=='\"'||s.charAt(s."
    "length-1)!=='\"')throw new Error('IllegalArgumentException');let out='';for(let "
    "i=1;i<s.length-1;i++){let "
    "c=s.charAt(i);if(c==='\\\\'){c=s.charAt(++i);if(i>=s.length-1||'\"\\\\*?n'."
    "indexOf(c)<0)throw new Error('IllegalArgumentException');if(c==='n')c='\\n';}else "
    "if('\"*?\\n'.indexOf(c)>=0)throw new "
    "Error('IllegalArgumentException');out+=c;}return out;} "
    "function $managedMatch(p:string,s:string):boolean{let "
    "i=0,j=0,star=-1,retry=0;while(j<s.length){if(p.charAt(i)==='*'){star=i++;retry=j;}"
    "else if(p.charAt(i)==='?'||p.charAt(i)===s.charAt(j)){i++;j++;}else "
    "if(star<0)return "
    "false;else{i=star+1;j=++retry;}}while(p.charAt(i)==='*')i++;return i===p.length;} "
    "function $managedOrder(a:string,b:string):number{for(let "
    "i=0;i<Math.min(a.length,b.length);i++){const "
    "d=a.charCodeAt(i)-b.charCodeAt(i);if(d)return d;}return a.length-b.length;} "
    "class $ManagedName{domain:string;keys:string[]=[];fields:any=new "
    "$StringMap('Hashtable');valuePatterns:string[]=[];all:boolean=false; "
    "constructor(src:string,...args:any[]){let "
    "text=src;if(args.length===2)text=src+':'+args[0]+'='+args[1];else "
    "if(args.length===1){const parts:string[]=[];const items=args[0].items;for(let "
    "i=0;i<items.length;i++)parts.push(items[i].k+'='+items[i].v);text=src+':'+parts."
    "join(',');}if(!text.length)text='*:*';const "
    "sep=text.indexOf(':');if(sep<0||sep===text.length-1||text.indexOf('\\n')>=0)throw "
    "new Error('MalformedObjectNameException');this.domain=text.substring(0,sep);let "
    "i=sep+1; "
    "while(i<text.length){if(text.charAt(i)==='*'){if(this.all)throw new "
    "Error('MalformedObjectNameException');this.all=true;i++;}else{const "
    "start=i;while(i<text.length&&text.charAt(i)!=='='){if(',:*?'.indexOf(text.charAt("
    "i))>=0)throw new Error('MalformedObjectNameException');i++;}const "
    "k=text.substring(start,i);if(k.length===0||i>=text.length||this.fields."
    "containsKey(k))throw new Error('MalformedObjectNameException');i++;const "
    "offset=i;const quoted=text.charAt(i)==='\"';if(quoted)i++;let pattern=false;let "
    "closed=!quoted;while(i<text.length){const "
    "c=text.charAt(i);if(!quoted&&c===',')break;i++;if(quoted&&c==='\"'){closed=true;"
    "break;}if(quoted&&c==='\\\\'){if(i>=text.length||'\"\\\\*?n'.indexOf(text.charAt("
    "i++))<0)throw new Error('MalformedObjectNameException');}else "
    "if(c==='?'||c==='*')pattern=true;else if(!quoted&&'\"=:'.indexOf(c)>=0)throw new "
    "Error('MalformedObjectNameException');}if(!closed)throw new "
    "Error('MalformedObjectNameException');if(pattern)this.valuePatterns.push(k);this."
    "keys.push(k);this.fields.put(k,text.substring(offset,i));}if(i<text.length&&(text."
    "charAt(i++)!==','||i===text.length))throw new "
    "Error('MalformedObjectNameException');}} "
    "getDomain():string{return this.domain;}getKeyProperty(k:string):any{return "
    "this.fields.get(k);}getKeyPropertyList():any{return new "
    "$StringMap('Hashtable',this.fields);} "
    "list(sorted:boolean):string{const "
    "names=this.keys.slice();if(sorted)names.sort();const parts:string[]=[];for(let "
    "i=0;i<names.length;i++)parts.push(names[i]+'='+this.fields.get(names[i]));return "
    "parts.join(',');} "
    "getKeyPropertyListString():string{return "
    "this.list(false);}getCanonicalKeyPropertyListString():string{return "
    "this.list(true);}suffix():string{return "
    "this.all?(this.keys.length?',*':'*'):'';}getCanonicalName():string{return "
    "this.domain+':'+this.list(true)+this.suffix();}toString():string{return "
    "this.domain+':'+this.list(false)+this.suffix();} "
    "isDomainPattern():boolean{return "
    "this.domain.indexOf('*')>=0||this.domain.indexOf('?')>=0;}isPropertyListPattern():"
    "boolean{return "
    "this.all;}isPropertyValuePattern(...key:string[]):boolean{if(!key.length)return "
    "this.valuePatterns.length>0;if(!this.fields.containsKey(key[0]))throw new "
    "Error('IllegalArgumentException');return "
    "this.valuePatterns.indexOf(key[0])>=0;}isPropertyPattern():boolean{return "
    "this.all||this.valuePatterns.length>0;}isPattern():boolean{return "
    "this.isDomainPattern()||this.isPropertyPattern();} "
    "apply(n:$ManagedName):boolean{if(n.isPattern()||!$managedMatch(this.domain,n."
    "domain)||!this.all&&this.keys.length!==n.keys.length)return false;for(let "
    "i=0;i<this.keys.length;i++){const k=this.keys[i];const "
    "value=n.fields.get(k);if(value===null)return false;const "
    "expected=this.fields.get(k);if(this.isPropertyValuePattern(k)?!$managedMatch("
    "expected,value):expected!==value)return false;}return true;} "
    "equals(other:any):boolean{return other instanceof "
    "$ManagedName&&this.getCanonicalName()===other.getCanonicalName();}hashCode():"
    "number{return "
    "$keyHash(this.getCanonicalName());}compareTo(other:$ManagedName):number{let "
    "d=$managedOrder(this.domain,other.domain);if(!d)d=$managedOrder(this.fields.get('"
    "type')||'',other.fields.get('type')||'');return "
    "d?d:$managedOrder(this.getCanonicalName(),other.getCanonicalName());}} "
    "const $wildcardName=new $ManagedName('*:*');function "
    "$managedInstance(s:any,...args:any[]):$ManagedName{if(s instanceof "
    "$ManagedName)return s;if(args.length===2)return new "
    "$ManagedName(s,args[0],args[1]);if(args.length===1)return new "
    "$ManagedName(s,args[0]);return new $ManagedName(s);} "
    "class "
    "$ManagedInstance{obj:$ManagedName;type:string;constructor(name:any,type:string){"
    "this.obj=$managedInstance(name);if(this.obj.isPattern())throw new "
    "Error('RuntimeOperationsException');this.type=type;}getObjectName():$ManagedName{"
    "return this.obj;}getClassName():string{return "
    "this.type;}equals(x:any):boolean{return x instanceof "
    "$ManagedInstance&&this.obj.equals(x.obj)&&this.type===x.type;}toString():string{"
    "return this.type+'['+this.obj.toString()+']';}hashCode():number{return "
    "this.obj.hashCode()^$keyHash(this.type);}} "
    "class $ManagedAttributes extends "
    "$Sequence{typed:boolean=false;constructor(...args:any[]){super('ArrayList');if("
    "args.length){const x=args[0];if(typeof x==='number'){if(x<0)throw new "
    "Error('IllegalArgumentException');this.cap=x;}else this.a=x.a.slice();}} "
    "validate(v:any):void{if(v!==null&&!(v instanceof $ManagedAttribute))throw new "
    "Error('IllegalArgumentException');}asList():any{for(let "
    "i=0;i<this.a.length;i++)this.validate(this.a[i]);this.typed=true;return this;} "
    "add(...args:any[]):boolean{const "
    "v=args[args.length-1];if(this.typed)this.validate(v);this.insert(args.length===1?"
    "this.a.length:args[0],v);return true;} "
    "set(i:number,v:any):any{if(this.typed)this.validate(v);const "
    "old=this.get(i);this.a[i]=v;return old;}addAll(...args:any[]):boolean{const "
    "data=args[args.length-1].a.slice();let "
    "at=args.length===1?this.a.length:args[0];if(this.typed)for(let "
    "i=0;i<data.length;i++)this.validate(data[i]);for(let "
    "i=0;i<data.length;i++)this.insert(at++,data[i]);return data.length>0;}} "
    "class "
    "$ManagedDescriptor{names:string[]=[];values:any[]=[];constructor(...args:any[]){"
    "if(args.length===2){if(args[0].length!==args[1].length)throw new "
    "Error('IllegalArgumentException');for(let "
    "i=0;i<args[0].length;i++)this.put(args[0][i],args[1][i]);}else "
    "if(args.length===1&&args[0] instanceof $StringMap){const "
    "pairs=args[0].items;for(let "
    "i=0;i<pairs.length;i++)this.put(pairs[i].k,pairs[i].v);}else{const "
    "a=args.length===1&&typeof args[0]!=='string'?args[0]:args;for(let "
    "i=0;i<a.length;i++){const sep=a[i].indexOf('=');if(sep<1)throw new "
    "Error('IllegalArgumentException');this.put(a[i].substring(0,sep),a[i].substring("
    "sep+1));}}} "
    "find(k:string):number{if(!k)throw new Error('RuntimeOperationsException');for(let "
    "i=0;i<this.names.length;i++)if(this.names[i].toLowerCase()===k.toLowerCase())"
    "return i;return -1;} "
    "put(k:string,v:any):void{if(!k||this.find(k)>=0)throw new "
    "Error('IllegalArgumentException');let "
    "i=0;while(i<this.names.length&&this.names[i].toLowerCase()<k.toLowerCase())i++;"
    "this.names.splice(i,0,k);this.values.splice(i,0,v);} "
    "clone():any{return this;}isValid():boolean{return "
    "true;}getFieldNames():string[]{return "
    "this.names.slice();}getFieldValue(k:string):any{const i=this.find(k);return "
    "i<0?null:this.values[i];} "
    "getFields():string[]{const fields:string[]=[];for(let "
    "i=0;i<this.names.length;i++){const "
    "x=this.values[i];fields.push(this.names[i]+'='+(x===null?'':typeof "
    "x==='string'?x:'('+x+')'));}return fields;} "
    "getFieldValues(...args:any[]):any[]{if(args.length===1&&args[0]===null)return "
    "this.values.slice();const keys=args.length===1&&typeof "
    "args[0]!=='string'?args[0]:args;const out:any[]=[];for(let "
    "i=0;i<keys.length;i++)out.push(keys[i]?this.getFieldValue(keys[i]):null);return "
    "out;} "
    "removeField(s:string):void{if(s&&this.find(s)>=0)throw new "
    "Error('RuntimeOperationsException');}setField(s:string,x:any):void{const "
    "i=this.find(s);if(i<0||this.values[i]!==x)throw new "
    "Error('RuntimeOperationsException');}setFields(keys:string[],values:any[]):void{"
    "if(keys.length!==values.length)throw new "
    "Error('RuntimeOperationsException');for(let "
    "i=0;i<keys.length;i++)this.setField(keys[i],values[i]);} "
    "equals(a:any):boolean{if(!(a instanceof "
    "$ManagedDescriptor)||this.names.length!==a.names.length)return false;for(let "
    "i=0;i<this.names.length;i++)if(this.names[i].toLowerCase()!==a.names[i]."
    "toLowerCase()||this.values[i]!==a.values[i])return false;return true;} "
    "hashCode():number{let h=0;for(let i=0;i<this.names.length;i++){const "
    "value=this.values[i];h=(h+($keyHash(this.names[i].toLowerCase())^(typeof "
    "value==='number'?value:$keyHash(value))))|0;}return h;} "
    "toString():string{const fields:string[]=[];for(let "
    "i=0;i<this.names.length;i++)fields.push(this.names[i]+'='+this.values[i]);return "
    "'{'+fields.join(', ')+'}';}} "
    "const $emptyDescriptor=new $ManagedDescriptor();function "
    "$descriptorUnion(...args:any[]):$ManagedDescriptor{const "
    "ds=args.length===1&&Array.isArray(args[0])?args[0]:args;const out=new "
    "$ManagedDescriptor();for(let i=0;i<ds.length;i++){const "
    "d=ds[i];if(d!==null)for(let k=0;k<d.names.length;k++){const "
    "name=d.names[k];if(out.find(name)<0)out.put(name,d.values[k]);else "
    "if(out.getFieldValue(name)!==d.values[k])throw new "
    "Error('IllegalArgumentException');}}return "
    "out.names.length?out:$emptyDescriptor;} ";
