/* Local JMX values preserve the source, order and distinct filtering rules of
 * notifications. */
static const char *management_type(const char *owner) {
  static const struct {
    const char *source, *target;
  } types[] = {
      {"javax.management.monitor.Monitor", "$MonitorConfig"},
      {"javax.management.monitor.MonitorMBean", "$MonitorConfig"},
      {"javax.management.monitor.CounterMonitor", "$CounterMonitor"},
      {"javax.management.monitor.CounterMonitorMBean", "$CounterMonitor"},
      {"javax.management.monitor.GaugeMonitor", "$GaugeMonitor"},
      {"javax.management.monitor.GaugeMonitorMBean", "$GaugeMonitor"},
      {"javax.management.monitor.StringMonitor", "$StringMonitor"},
      {"javax.management.monitor.StringMonitorMBean", "$StringMonitor"},
      {"javax.management.timer.Timer", "$TimerRecords"},
      {"javax.management.timer.TimerMBean", "$TimerRecords"},
      {"javax.management.timer.TimerNotification", "$TimerNotice"},
      {"java.lang.management.LockInfo", "$LockInfo"},
      {"java.lang.management.MonitorInfo", "$MonitorInfo"},
      {"java.lang.management.MemoryUsage", "$MemoryUsage"},
      {"java.lang.management.MemoryNotificationInfo", "$MemoryNotice"},
      {"javax.management.ValueExp", "$JmxValue"},
      {"javax.management.StringValueExp", "$JmxValue"},
      {"javax.management.QueryExp", "$JmxExpression"},
      {"javax.management.AttributeValueExp", "$JmxAttribute"},
      {"javax.management.MBeanServerNotification", "$ServerNotice"},
      {"javax.management.relation.MBeanServerNotificationFilter", "$ServerFilter"},
      {"javax.management.relation.RelationNotification", "$RelationNotice"},
      {"javax.management.MBeanException", "$MBeanException"},
      {"javax.management.ReflectionException", "$ReflectionException"},
      {"javax.management.MBeanRegistrationException", "$MBeanRegistrationException"},
      {"javax.management.RuntimeMBeanException", "$RuntimeMBeanException"},
      {"javax.management.RuntimeOperationsException", "$RuntimeOperationsException"},
      {"javax.management.RuntimeErrorException", "$RuntimeErrorException"},
      {"javax.management.BadAttributeValueExpException",
       "$BadAttributeValueExpException"},
      {"javax.management.BadStringOperationException", "$BadStringOperationException"},
      {"javax.management.BadBinaryOpValueExpException",
       "$BadBinaryOpValueExpException"},
      {"javax.management.modelmbean.XMLParseException", "$XMLParseException"},
      {"javax.management.modelmbean.InvalidTargetObjectTypeException",
       "$InvalidTargetObjectTypeException"},
      {"javax.management.NotificationBroadcaster", "$NoticeBroadcaster"},
      {"javax.management.NotificationBroadcasterSupport", "$NoticeBroadcaster"},
      {"javax.management.NotificationEmitter", "$NoticeBroadcaster"},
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
      {"javax.management.MBeanFeatureInfo", "$MBeanFeatureInfo"},
      {"javax.management.MBeanAttributeInfo", "$MBeanAttributeInfo"},
      {"javax.management.MBeanParameterInfo", "$MBeanParameterInfo"},
      {"javax.management.MBeanOperationInfo", "$MBeanOperationInfo"},
      {"javax.management.MBeanConstructorInfo", "$MBeanConstructorInfo"},
      {"javax.management.MBeanNotificationInfo", "$MBeanNotificationInfo"},
      {"javax.management.MBeanInfo", "$MBeanInfo"},
      {"javax.management.relation.Role", "$Role"},
      {"javax.management.relation.RoleUnresolved", "$RoleUnresolved"},
      {"javax.management.relation.RoleList", "$RoleList"},
      {"javax.management.relation.RoleUnresolvedList", "$RoleUnresolvedList"},
      {"javax.management.relation.RoleInfo", "$RoleInfo"},
      {"javax.management.relation.RoleResult", "$RoleResult"},
      {"javax.management.relation.RelationType", "$RelationType"},
      {"javax.management.relation.RelationTypeSupport", "$RelationType"},
      {"javax.management.relation.Relation", "$RelationSupport"},
      {"javax.management.relation.RelationSupport", "$RelationSupport"},
      {"javax.management.relation.RelationSupportMBean", "$RelationSupport"},
      {"javax.management.relation.RelationService", "$RelationService"},
      {"javax.management.relation.RelationServiceMBean", "$RelationService"},
      {"javax.management.modelmbean.DescriptorSupport", "$MutableDescriptor"},
      {"javax.management.openmbean.SimpleType", "$jdkSimpleType"},
      {"javax.management.openmbean.OpenType", "any"},
      {"javax.management.openmbean.ArrayType", "$ArrayType"},
      {"javax.management.openmbean.CompositeData", "$CompositeData"},
      {"javax.management.openmbean.CompositeDataSupport", "$CompositeData"},
      {"javax.management.openmbean.CompositeType", "$CompositeType"},
      {"javax.management.openmbean.CompositeDataInvocationHandler", "$DataHandler"},
      {"javax.management.openmbean.TabularType", "$TabularType"},
      {"javax.management.openmbean.TabularData", "$TabularData"},
      {"javax.management.openmbean.TabularDataSupport", "$TabularData"},
      {"javax.management.openmbean.OpenMBeanAttributeInfo", "$OpenMBeanAttributeInfo"},
      {"javax.management.openmbean.OpenMBeanAttributeInfoSupport",
       "$OpenMBeanAttributeInfo"},
      {"javax.management.openmbean.OpenMBeanParameterInfo", "$OpenMBeanParameterInfo"},
      {"javax.management.openmbean.OpenMBeanParameterInfoSupport",
       "$OpenMBeanParameterInfo"},
      {"javax.management.openmbean.OpenMBeanOperationInfo", "$OpenMBeanOperationInfo"},
      {"javax.management.openmbean.OpenMBeanOperationInfoSupport",
       "$OpenMBeanOperationInfo"},
      {"javax.management.openmbean.OpenMBeanConstructorInfo",
       "$OpenMBeanConstructorInfo"},
      {"javax.management.openmbean.OpenMBeanConstructorInfoSupport",
       "$OpenMBeanConstructorInfo"},
      {"javax.management.openmbean.OpenMBeanInfo", "$OpenMBeanInfo"},
      {"javax.management.openmbean.OpenMBeanInfoSupport", "$OpenMBeanInfo"},
      {"javax.management.modelmbean.ModelMBeanAttributeInfo",
       "$ModelMBeanAttributeInfo"},
      {"javax.management.modelmbean.ModelMBeanOperationInfo",
       "$ModelMBeanOperationInfo"},
      {"javax.management.modelmbean.ModelMBeanNotificationInfo",
       "$ModelMBeanNotificationInfo"},
      {"javax.management.modelmbean.ModelMBeanConstructorInfo",
       "$ModelMBeanConstructorInfo"},
      {"javax.management.modelmbean.ModelMBeanInfo", "$ModelMBeanInfo"},
      {"javax.management.modelmbean.ModelMBeanInfoSupport", "$ModelMBeanInfo"},
      {NULL, NULL}};

  for (int i = 0; types[i].source; i++) {
    if (!strcmp(owner, types[i].source)) {
      return types[i].target;
    }
  }
  return NULL;
}

static void enable_management(Java *j) {
  j->throwables = j->management = j->maps = j->sequences = 1;
}

static const char *management_call(Java *j) {
  Lexer path = j->l;
  int array = token_take(&path, "new");
  if ((array || token_take(&path, "(")) && token_is(&path, "javax")) {
    const char *type = path.token.text;
    lex_next(&path);
    while (token_take(&path, ".") && path.token.kind == TOK_NAME) {
      type = format(j, "%s.%s", type, path.token.text);
      lex_next(&path);
    }
    if (management_type(type) &&
        (array ? (token_take(&path, "[") && token_take(&path, "]") &&
                  token_is(&path, "{"))
               : token_take(&path, ")"))) {
      while (j->l.token.start < path.token.start) {
        next(j);
      }
      enable_management(j);
      if (array) {
        array_initializer(j, type);
        return format(j, "%s[]", type);
      }
      operation(j, 14);
      return type;
    }
  }
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;

  static const struct {
    const char *owner, *method, *fn, *result;
  } calls[] = {
      {"javax.management.openmbean.ArrayType", "getArrayType", "$arrayType",
       "javax.management.openmbean.ArrayType"},
      {"javax.management.relation.RoleStatus", "isRoleStatus", "$roleStatus",
       "boolean"},
      {"javax.management.relation.Role", "roleValueToString", "$roleText", "String"}};

  for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
    const char *member = sdk_member(j, calls[i].owner, &look);
    if (member && !strcmp(member, calls[i].method) && token_is(&look, "(")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      enable_management(j);
      write_word(j, calls[i].fn);
      arguments(j);
      return calls[i].result;
    }
  }
  const char *query = sdk_member(j, "javax.management.Query", &look);
  if (query && token_is(&look, "(")) {
    static const struct {
      const char *name, *op, *result;
    } expressions[] = {
        {"value", "value", "javax.management.ValueExp"},
        {"attr", "attr", "javax.management.AttributeValueExp"},
        {"classattr", "classattr", "javax.management.AttributeValueExp"},
        {"isInstanceOf", "isInstanceOf", "javax.management.QueryExp"},
        {"match", "match", "javax.management.QueryExp"},
        {"initialSubString", "initialSubString", "javax.management.QueryExp"},
        {"finalSubString", "finalSubString", "javax.management.QueryExp"},
        {"anySubString", "anySubString", "javax.management.QueryExp"},
        {"in", "in", "javax.management.QueryExp"},
        {"between", "between", "javax.management.QueryExp"},
        {"not", "not", "javax.management.QueryExp"},
        {"and", "and", "javax.management.QueryExp"},
        {"or", "or", "javax.management.QueryExp"},
        {"eq", "=", "javax.management.QueryExp"},
        {"gt", ">", "javax.management.QueryExp"},
        {"lt", "<", "javax.management.QueryExp"},
        {"leq", "<=", "javax.management.QueryExp"},
        {"geq", ">=", "javax.management.QueryExp"},
        {"plus", "+", "javax.management.ValueExp"},
        {"minus", "-", "javax.management.ValueExp"},
        {"times", "*", "javax.management.ValueExp"},
        {"div", "/", "javax.management.ValueExp"},
    };

    for (size_t i = 0; i < sizeof expressions / sizeof *expressions; i++) {
      if (!strcmp(query, expressions[i].name)) {
        while (j->l.token.start < look.token.start) {
          next(j);
        }
        enable_management(j);
        write_word(j, "$jmxQuery");
        argument_list(j, format(j, "'%s'", expressions[i].op));
        return expressions[i].result;
      }
    }
  }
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
    "out.names.length?out:$emptyDescriptor;} "
    "function $metaArrayHash(a:any[]):number{let h=1;for(let "
    "i=0;i<a.length;i++)h=(31*h+a[i].hashCode())|0;return h;} "
    "function $metaText(a:any[]):string{const out:string[]=[];for(let "
    "i=0;i<a.length;i++)out.push(a[i].toString());return '['+out.join(', ')+']';} "
    "function $sameMeta(a:any[],b:any[]):boolean{if(a.length!==b.length)return "
    "false;for(let i=0;i<a.length;i++){if(a[i]===b[i])continue;if(typeof "
    "a[i]==='string'||!a[i].equals(b[i]))return false;}return true;} "
    "class "
    "$Metadata{kind:string;name:string;description:string;descriptor:any;type:string=''"
    ";access:number=0;signature:any[]=[];attributes:any[]=[];constructors:any[]=[];"
    "operations:any[]=[];notifications:any[]=[]; "
    "constructor(kind:string,args:any[]){this.kind=kind;this.name=args[0];this."
    "description=args[1];const last=args[args.length-1];this.descriptor=last "
    "instanceof $ManagedDescriptor?last:$emptyDescriptor; "
    "if(kind==='Parameter'||kind==='Attribute'){this.type=args[1];this.description="
    "args[2];if(kind==='Attribute'){if(args[5]&&(!args[3]||this.type!=='boolean'&&this."
    "type!=='java.lang.Boolean'))throw new "
    "Error('IllegalArgumentException');this.access=(args[3]?1:0)+(args[4]?2:0)+(args[5]"
    "?4:0);}} "
    "if(kind==='Notification'){this.name=args[1];this.description=args[2];this."
    "signature=args[0]===null?[]:args[0].slice();} "
    "if(kind==='Constructor'||kind==='Operation'){this.signature=args[2]===null?[]:"
    "args[2].slice();if(kind==='Operation'){this.type=args[3];this.access=args[4];if("
    "this.access<0||this.access>3)throw new Error('IllegalArgumentException');}} "
    "if(kind===''){this.attributes=args[2]===null?[]:args[2].slice();this.constructors="
    "args[3]===null?[]:args[3].slice();this.operations=args[4]===null?[]:args[4].slice("
    ");this.notifications=args[5]===null?[]:args[5].slice();}} "
    "getName():string{return this.name;}getClassName():string{return "
    "this.name;}getDescription():string{return "
    "this.description;}getDescriptor():any{return "
    "this.descriptor;}getType():string{return this.type;}getReturnType():string{return "
    "this.type;}isReadable():boolean{return "
    "(this.access&1)!==0;}isWritable():boolean{return "
    "(this.access&2)!==0;}isIs():boolean{return "
    "(this.access&4)!==0;}getImpact():number{return "
    "this.access;}getSignature():any[]{return "
    "this.signature.slice();}getNotifTypes():any[]{return "
    "this.signature.slice();}getAttributes():any[]{return "
    "this.attributes.slice();}getConstructors():any[]{return "
    "this.constructors.slice();}getOperations():any[]{return "
    "this.operations.slice();}getNotifications():any[]{return "
    "this.notifications.slice();} "
    "equals(o:any):boolean{return o instanceof "
    "$Metadata&&this.kind===o.kind&&this.name===o.name&&this.type===o.type&&this."
    "description===o.description&&this.access===o.access&&this.descriptor.equals(o."
    "descriptor)&&$sameMeta(this.signature,o.signature)&&$sameMeta(this.attributes,o."
    "attributes)&&$sameMeta(this.constructors,o.constructors)&&$sameMeta(this."
    "operations,o.operations)&&$sameMeta(this.notifications,o.notifications);} "
    "hashCode():number{let h=$keyHash(this.name);if(this.kind==='Feature')return "
    "h^$keyHash(this.description)^this.descriptor.hashCode();if(this.kind==='"
    "Constructor')return "
    "(h+31)^$metaArrayHash(this.signature);if(this.kind==='Notification'){for(let "
    "i=0;i<this.signature.length;i++)h^=$keyHash(this.signature[i]);return "
    "h;}if(this.kind==='')return "
    "((31*(31+h)+this.descriptor.hashCode())|0)^$metaArrayHash(this.attributes)^$"
    "metaArrayHash(this.constructors)^$metaArrayHash(this.operations)^$metaArrayHash("
    "this.notifications);return (31*(31+h)+$keyHash(this.type))|0;} "
    "toString():string{let "
    "text='javax.management.MBean'+this.kind+'Info[description='+this.description;if("
    "this.kind!=='')text+=', name='+this.name; "
    "if(this.kind==='Attribute'||this.kind==='Parameter')text+=', type='+this.type; "
    "if(this.kind==='Attribute')text+=', "
    "'+(this.isReadable()?(this.isWritable()?'read/"
    "write':'read-only'):(this.isWritable()?'write-only':'no-access'))+(this.isIs()?', "
    "isIs':''); "
    "if(this.kind==='Notification')text+=', notifTypes='+$metaText(this.signature); "
    "if(this.kind==='Operation')text+=', returnType='+this.type; "
    "if(this.kind==='Operation'||this.kind==='Constructor')text+=', "
    "signature='+$metaText(this.signature); "
    "if(this.kind==='Operation')text+=', "
    "impact='+['info','action','action/info','unknown'][this.access]; "
    "if(this.kind==='')text+=', attributes='+$metaText(this.attributes)+', "
    "constructors='+$metaText(this.constructors)+', "
    "operations='+$metaText(this.operations)+', "
    "notifications='+$metaText(this.notifications); "
    "return text+', descriptor='+this.descriptor.toString()+']';}} "
    "class $MBeanFeatureInfo extends "
    "$Metadata{constructor(...args:any[]){super('Feature',args);} "
    "clone():any{return new "
    "$MBeanFeatureInfo(this.name,this.description,this.descriptor);}} "
    "class $MBeanAttributeInfo extends "
    "$Metadata{constructor(...args:any[]){super('Attribute',args);} "
    "clone():any{return new "
    "$MBeanAttributeInfo(this.name,this.type,this.description,this.isReadable(),this."
    "isWritable(),this.isIs(),this.descriptor);}} "
    "class $MBeanParameterInfo extends "
    "$Metadata{constructor(...args:any[]){super('Parameter',args);} "
    "clone():any{return new "
    "$MBeanParameterInfo(this.name,this.type,this.description,this.descriptor);}} "
    "class $MBeanOperationInfo extends "
    "$Metadata{constructor(...args:any[]){super('Operation',args);} "
    "clone():any{return new "
    "$MBeanOperationInfo(this.name,this.description,this.signature,this.type,this."
    "access,this.descriptor);}} "
    "class $MBeanConstructorInfo extends "
    "$Metadata{constructor(...args:any[]){super('Constructor',args);} "
    "clone():any{return new "
    "$MBeanConstructorInfo(this.name,this.description,this.signature,this.descriptor);}"
    "} "
    "class $MBeanNotificationInfo extends "
    "$Metadata{constructor(...args:any[]){super('Notification',args);} "
    "clone():any{return new "
    "$MBeanNotificationInfo(this.signature,this.name,this.description,this.descriptor);"
    "}} "
    "class $MBeanInfo extends $Metadata{constructor(...args:any[]){super('',args);} "
    "clone():any{return new "
    "$MBeanInfo(this.name,this.description,this.attributes,this.constructors,this."
    "operations,this.notifications,this.descriptor);}} "
#include "management_values.h"
#include "monitor_values.h"
#include "management_expressions.h"
    ;
