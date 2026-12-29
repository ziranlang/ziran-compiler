/* Local JNDI names, references and directory values. No naming provider is opened. */
/* These JNDI exceptions inherit their state and formatting from their parent.
 * Keep the immediate parent for typed catches and the class name for toString. */
static const char *naming_parent(const char *owner) {
  if (strncmp(owner, "javax.naming.", 13)) {
    return NULL;
  }
  const char *name = owner + 13;
  static const char *const direct[] = {"CommunicationException",
                                       "ConfigurationException",
                                       "ContextNotEmptyException",
                                       "InsufficientResourcesException",
                                       "InterruptedNamingException",
                                       "InvalidNameException",
                                       "LimitExceededException",
                                       "NameAlreadyBoundException",
                                       "NameNotFoundException",
                                       "NoInitialContextException",
                                       "NotContextException",
                                       "OperationNotSupportedException",
                                       "PartialResultException",
                                       "ServiceUnavailableException",
                                       "directory.AttributeInUseException",
                                       "directory.InvalidAttributeIdentifierException",
                                       "directory.InvalidAttributeValueException",
                                       "directory.InvalidAttributesException",
                                       "directory.InvalidSearchControlsException",
                                       "directory.InvalidSearchFilterException",
                                       "directory.NoSuchAttributeException",
                                       "directory.SchemaViolationException"};
  for (size_t i = 0; i < sizeof direct / sizeof *direct; i++) {
    if (!strcmp(name, direct[i])) {
      return "javax.naming.NamingException";
    }
  }
  if (!strcmp(name, "AuthenticationException") ||
      !strcmp(name, "AuthenticationNotSupportedException") ||
      !strcmp(name, "NoPermissionException")) {
    return "javax.naming.NamingSecurityException";
  }
  if (!strcmp(name, "TimeLimitExceededException") ||
      !strcmp(name, "SizeLimitExceededException")) {
    return "javax.naming.LimitExceededException";
  }
  if (!strcmp(name, "MalformedLinkException") || !strcmp(name, "LinkLoopException")) {
    return "javax.naming.LinkException";
  }
  return NULL;
}

static int naming_exception(const char *owner) {
  return naming_parent(owner) || !strcmp(owner, "javax.naming.NamingException") ||
         !strcmp(owner, "javax.naming.NamingSecurityException") ||
         !strcmp(owner, "javax.naming.LinkException") ||
         !strcmp(owner, "javax.naming.CannotProceedException") ||
         !strcmp(owner, "javax.naming.directory.AttributeModificationException");
}

static const char *naming_type(const char *owner) {
  if (strncmp(owner, "javax.naming.", 13)) {
    return NULL;
  }
  if (!strcmp(owner + 13, "CompositeName")) {
    return "$Composite";
  }
  if (!strcmp(owner + 13, "Name")) {
    return "$Composite";
  }
  if (!strcmp(owner + 13, "NameClassPair")) {
    return "$NamePair";
  }
  if (!strcmp(owner + 13, "Binding")) {
    return "$Binding";
  }
  if (!strcmp(owner + 13, "Reference")) {
    return "$Ref";
  }
  if (!strcmp(owner + 13, "StringRefAddr")) {
    return "$RefAddr";
  }
  if (!strcmp(owner + 13, "BinaryRefAddr")) {
    return "$RefAddr";
  }
  if (!strcmp(owner + 13, "RefAddr")) {
    return "$RefAddr";
  }
  if (!strcmp(owner + 13, "LinkRef")) {
    return "$LinkRef";
  }
  if (!strcmp(owner + 13, "NamingEnumeration")) {
    return "$Names";
  }
  if (!strcmp(owner + 13, "directory.SearchControls")) {
    return "$Controls";
  }
  if (!strcmp(owner + 13, "directory.SearchResult")) {
    return "$SearchResult";
  }
  if (!strcmp(owner + 13, "directory.ModificationItem")) {
    return "$Change";
  }
  if (!strcmp(owner + 13, "directory.Attribute")) {
    return "$Attr";
  }
  if (!strcmp(owner + 13, "directory.BasicAttribute")) {
    return "$Attr";
  }
  if (!strcmp(owner + 13, "directory.Attributes")) {
    return "$Attrs";
  }
  if (!strcmp(owner + 13, "directory.BasicAttributes")) {
    return "$Attrs";
  }
  if (!strcmp(owner + 13, "spi.ResolveResult")) {
    return "$Resolution";
  }
  const char *parent = naming_parent(owner);
  if (parent) {
    return !strcmp(parent, "javax.naming.LinkException") ? "$LinkProblem"
                                                         : "$NameProblem";
  }
  if (!strcmp(owner + 13, "NamingException") ||
      !strcmp(owner + 13, "NamingSecurityException")) {
    return "$NameProblem";
  }
  if (!strcmp(owner + 13, "LinkException")) {
    return "$LinkProblem";
  }
  if (!strcmp(owner + 13, "CannotProceedException")) {
    return "$CannotProceed";
  }
  if (!strcmp(owner + 13, "directory.AttributeModificationException")) {
    return "$ModificationProblem";
  }
  if (!strcmp(owner + 13, "ldap.Rdn")) {
    return "$Rdn";
  }
  if (!strcmp(owner + 13, "ldap.LdapName")) {
    return "$LdapName";
  }
  if (!strcmp(owner + 13, "ldap.Control")) {
    return "$BasicControl";
  }
  if (!strcmp(owner + 13, "ldap.BasicControl")) {
    return "$BasicControl";
  }
  if (!strcmp(owner + 13, "ldap.SortKey")) {
    return "$SortKey";
  }
  if (!strcmp(owner + 13, "spi.DirStateFactory.Result")) {
    return "$DirResult";
  }
  return NULL;
}

static const char naming_support[] =
    "function $nameHash(v:any):number{if(v===null)return 0;if(typeof "
    "v==='number')return v|0;if(typeof v==='boolean')return v?1231:1237;if(typeof "
    "v!=='string')return v.hashCode();let h=0;for(let "
    "i=0;i<v.length;i++)h=(31*h+v.charCodeAt(i))|0;return h;} "
    "function $nameEq(a:any,b:any):boolean{if(a===b)return "
    "true;if(a===null||b===null||typeof a!=='object')return "
    "false;if(!Array.isArray(a))return "
    "a.equals(b);if(!Array.isArray(b)||a.length!==b.length)return false;for(let "
    "i=0;i<a.length;i++)if(a[i]!==b[i])return false;return true;} "
    "function $nameIndex(i:number,n:number){if(i<0||i>=n)throw new "
    "Error('ArrayIndexOutOfBoundsException');return i;} "
    "class $Names "
    "{a:any[];i=0;closed=false;constructor(a:any[]){this.a=a;}hasMore(){if(this.closed)"
    "throw new Error('NullPointerException');return "
    "this.i<this.a.length;}hasMoreElements(){return "
    "this.hasMore();}next(){if(!this.hasMore())throw new "
    "Error('NoSuchElementException');return this.a[this.i++];}nextElement(){return "
    "this.next();}close(){this.closed=true;}} "
    "class $Attr {id:string;ordered:boolean;values:any[]=[]; "
    "constructor(id:string,...args:any[]){this.id=id;this.ordered=args.length===2?args["
    "1]:args.length===1&&args[0]===true;if(args.length===2||args.length===1&&typeof "
    "args[0]!=='boolean')this.values.push(args[0]);} "
    "getID(){return this.id;}isOrdered(){return this.ordered;}size(){return "
    "this.values.length;}getAll(){return new "
    "$Names(this.values);}get(...args:number[]){if(!args.length&&!this.size())throw "
    "new Error('NoSuchElementException');return "
    "this.values[$nameIndex(args.length?args[0]:0,this.size())];} "
    "find(v:any){for(let i=0;i<this.size();i++)if($nameEq(this.values[i],v))return "
    "i;return -1;}contains(v:any){return this.find(v)>=0;} "
    "add(...args:any[]){const "
    "v=args[args.length-1];if(!this.ordered&&this.contains(v)){if(args.length>1)throw "
    "new Error('IllegalStateException');return "
    "false;}if(args.length===1)this.values.push(v);else "
    "this.values.splice($nameIndex(args[0],this.size()+1),0,v);return true;} "
    "set(i:number,v:any){if(!this.ordered&&this.contains(v))throw new "
    "Error('IllegalStateException');const old=this.get(i);this.values[i]=v;return "
    "old;} "
    "remove(v:any):any{if(typeof v==='number')return "
    "this.values.splice($nameIndex(v,this.size()),1)[0];const "
    "i=this.find(v);if(i<0)return false;this.values.splice(i,1);return "
    "true;}clear(){this.values=[];} "
    "clone(){const b=new "
    "$Attr(this.id,this.ordered);b.values=this.values.slice();return b;} "
    "equals(b:any){if(!(b instanceof "
    "$Attr)||this.id!==b.id||this.ordered!==b.ordered||this.size()!==b.size())return "
    "false;for(let "
    "i=0;i<this.size();i++)if(this.ordered?!$nameEq(this.values[i],b.values[i]):!b."
    "contains(this.values[i]))return false;return true;} "
    "hashCode(){let h=$nameHash(this.id);for(let i=0;i<this.size();i++){const "
    "v=this.values[i];if(Array.isArray(v)){for(let "
    "j=0;j<v.length;j++)h=(h+$nameHash(v[j]))|0;}else h=(h+$nameHash(v))|0;}return h;} "
    "toString(){let s=this.id+': ';if(!this.size())return s+'No values';for(let "
    "i=0;i<this.size();i++)s+=(i?', ':'')+this.values[i];return s;} "
    "getAttributeDefinition(){throw "
    "$namingProblem('javax.naming.OperationNotSupportedException','javax.naming."
    "NamingException');}getAttributeSyntaxDefinition(){throw "
    "$namingProblem('javax.naming.OperationNotSupportedException','javax.naming."
    "NamingException');}} "
    "class $Attrs "
    "{ignore:boolean;items:any[]=[];constructor(...a:any[]){this.ignore=a.length===1?a["
    "0]:a.length===3&&a[2];if(a.length>1)this.put(a[0],a[1]);} "
    "key(s:string){return this.ignore?s.toLowerCase():s;}isCaseIgnored(){return "
    "this.ignore;}size(){return this.items.length;} "
    "find(s:string){const k=this.key(s);for(let "
    "i=0;i<this.size();i++)if(this.key(this.items[i].id)===k)return i;return -1;} "
    "get(s:string){const i=this.find(s);return "
    "i<0?null:this.items[i];}remove(s:string){const i=this.find(s);return "
    "i<0?null:this.items.splice(i,1)[0];} "
    "put(...a:any[]):any{const v=a.length===1?a[0]:new $Attr(a[0],a[1],false);const "
    "i=this.find(v.id);if(i<0){this.items.push(v);return null;}const "
    "old=this.items[i];this.items[i]=v;return old;} "
    "getAll(){return new $Names(this.items);}getIDs(){const ids:string[]=[];for(let "
    "i=0;i<this.size();i++)ids.push(this.items[i].id);return new $Names(ids);} "
    "clone(){const b=new $Attrs(this.ignore);b.items=this.items.slice();return b;} "
    "equals(b:any){if(!(b instanceof "
    "$Attrs)||b.ignore!==this.ignore||b.size()!==this.size())return false;for(let "
    "i=0;i<this.size();i++)if(!this.items[i].equals(b.get(this.items[i].id)))return "
    "false;return true;} "
    "hashCode(){let h=this.ignore?1:0;for(let "
    "i=0;i<this.size();i++)h=(h+this.items[i].hashCode())|0;return h;} "
    "toString(){if(!this.size())return 'No attributes';let s='{';for(let "
    "i=0;i<this.size();i++)s+=(i?', "
    "':'')+this.key(this.items[i].id)+'='+this.items[i].toString();return s+'}';}} "
    "class $Change "
    "{op:number;attr:any;constructor(op:number,v:any){if(op<1||op>3||v===null)throw "
    "new "
    "Error('IllegalArgumentException');this.op=op;this.attr=v;}getAttribute(){return "
    "this.attr;}getModificationOp(){return this.op;}toString(){return "
    "(this.op===1?'Add':this.op===2?'Replace':'Remove')+' attribute: "
    "'+this.attr.toString();}} "
    "class $Controls "
    "{scope:number;count:number;time:number;attrs:any;obj:boolean;deref:boolean;"
    "constructor(s:number=1,c:number=0,t:number=0,a:any=null,o:boolean=false,d:boolean="
    "false){this.scope=s;this.count=c;this.time=t;this.attrs=a;this.obj=o;this.deref=d;"
    "} "
    "getSearchScope(){return "
    "this.scope;}setSearchScope(s:number){this.scope=s;}getCountLimit(){return "
    "this.count;}setCountLimit(n:number){this.count=n;}getTimeLimit(){return "
    "this.time;}setTimeLimit(n:number){this.time=n;}getReturningAttributes(){return "
    "this.attrs;}setReturningAttributes(a:any){this.attrs=a;}getReturningObjFlag(){"
    "return "
    "this.obj;}setReturningObjFlag(v:boolean){this.obj=v;}getDerefLinkFlag(){return "
    "this.deref;}setDerefLinkFlag(v:boolean){this.deref=v;}} "
    "class $NamePair "
    "{name:string;kind:any;relative:boolean;full:any=null;constructor(n:string,k:any,r:"
    "boolean=true){this.name=n;this.kind=k;this.relative=r;}getName(){return "
    "this.name;}setName(n:string){this.name=n;}getClassName():any{return "
    "this.kind;}setClassName(k:any){this.kind=k;}isRelative(){return "
    "this.relative;}setRelative(v:boolean){this.relative=v;}getNameInNamespace(){if("
    "this.full===null)throw new Error('UnsupportedOperationException');return "
    "this.full;}setNameInNamespace(n:string){this.full=n;}toString():string{return "
    "(this.relative?'':'(not relative)')+this.name+': '+this.getClassName();}} "
    "class $Binding extends $NamePair "
    "{obj:any;constructor(n:string,...args:any[]){super(n,null);if(typeof "
    "args[args.length-1]==='boolean')this.relative=args.pop();this.obj=args.pop();if("
    "args.length)this.kind=args[0];}getObject(){return "
    "this.obj;}setObject(v:any){this.obj=v;}getClassName():any{if(this.kind!==null||"
    "this.obj===null)return this.kind;if(typeof this.obj==='string')return "
    "'java.lang.String';if(typeof this.obj==='boolean')return "
    "'java.lang.Boolean';return "
    "this.obj.getClass().getName();}toString():string{return "
    "super.toString()+':'+this.obj;}} "
    "class $SearchResult extends $Binding "
    "{attrs:any;constructor(n:string,...args:any[]){super(n,null);if(typeof "
    "args[args.length-1]==='boolean')this.relative=args.pop();this.attrs=args.pop();"
    "this.obj=args.pop();if(args.length)this.kind=args[0];}getAttributes(){return "
    "this.attrs;}setAttributes(a:any){this.attrs=a;}toString():string{return "
    "super.toString()+':'+this.attrs;}} "
    "class $Composite {parts:string[]=[];constructor(s:string=''){let "
    "i=0,empty=true;while(i<s.length){let piece='';const c=s.charAt(i);const "
    "q=c==='\"'||c===\"'\"?c:'';if(q)i++;let closed=false;while(i<s.length){const "
    "x=s.charAt(i);if(q&&x===q){closed=true;i++;break;}if(!q&&x==='/"
    "')break;i++;if(x==='\\\\'){if(i===s.length)throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";const "
    "y=s.charAt(i);if(q?y===q:y==='/"
    "'||y==='\\\\'||y==='\"'||y===\"'\"){piece+=y;i++;continue;}}piece+=x;}if(q&&!"
    "closed||i<s.length&&s.charAt(i)!=='/')throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";this.parts.push(piece);if(piece.length)empty=false;"
    "if(i<s.length&&++i===s.length&&!empty)this.parts.push('');}} "
    "size(){return this.parts.length;}isEmpty(){return "
    "this.size()===0;}get(i:number){return "
    "this.parts[$nameIndex(i,this.size())];}getAll(){return new $Names(this.parts);} "
    "getPrefix(i:number){const r=new "
    "$Composite();r.parts=this.parts.slice(0,$nameIndex(i,this.size()+1));return "
    "r;}getSuffix(i:number){const r=new "
    "$Composite();r.parts=this.parts.slice($nameIndex(i,this.size()+1));return r;} "
    "add(...args:any[]){if(args.length===1)this.parts.push(args[0]);else "
    "this.parts.splice($nameIndex(args[0],this.size()+1),0,args[1]);return this;} "
    "addAll(...args:any[]){const v=args[args.length-1];if(!(v instanceof "
    "$Composite))throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";const "
    "pos=args.length===1?this.size():$nameIndex(args[0],this.size()+1);this.parts=this."
    "parts.slice(0,pos).concat(v.parts).concat(this.parts.slice(pos));return this;} "
    "remove(i:number){return "
    "this.parts.splice($nameIndex(i,this.size()),1)[0];}clone(){return "
    "this.getPrefix(this.size());} "
    "startsWith(v:any){return v instanceof "
    "$Composite&&v.size()<=this.size()&&this.getPrefix(v.size()).equals(v);}endsWith(v:"
    "any){return v instanceof "
    "$Composite&&v.size()<=this.size()&&this.getSuffix(this.size()-v.size()).equals(v);"
    "} "
    "compareTo(v:any){if(!(v instanceof $Composite))throw new "
    "Error('ClassCastException');for(let "
    "i=0;i<Math.min(this.size(),v.size());i++){const "
    "a=this.parts[i],b=v.parts[i];if(a===b)continue;for(let "
    "j=0;j<Math.min(a.length,b.length);j++)if(a.charCodeAt(j)!==b.charCodeAt(j))return "
    "a.charCodeAt(j)-b.charCodeAt(j);return a.length-b.length;}return "
    "this.size()-v.size();} "
    "equals(v:any){return v instanceof "
    "$Composite&&this.compareTo(v)===0;}hashCode(){let h=0;for(let "
    "i=0;i<this.size();i++)h=(h+$nameHash(this.parts[i]))|0;return h;} "
    "toString(){let s='',empty=true;for(let i=0;i<this.size();i++){if(i)s+='/';const "
    "part=this.parts[i];if(!part)continue;empty=false;const "
    "quoted=part.indexOf('/')>=0;if(quoted)s+='\"';for(let "
    "j=0;j<part.length;j++){const "
    "c=part.charAt(j);if(quoted?c==='\"':j===0&&(c==='\"'||c===\"'\")||c==='\\\\'&&(j+"
    "1===part.length||'\\\\\"\\''.indexOf(part.charAt(j+1))>=0))s+='\\\\';s+=c;}if("
    "quoted)s+='\"';}return empty&&this.size()?s+'/':s;}} "
    "class $RefAddr "
    "{kind:string;value:any;constructor(t:string,v:any,start:number=0,n:number=-1){"
    "this.kind=t;if(typeof "
    "v==='string'||v===null)this.value=v;else{if(n===-1)n=v.length;if(start<0||n<0||"
    "start+n>v.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');this.value=v.slice(start,start+n);}} "
    "getType(){return this.kind;}getContent(){return this.value;}equals(b:any){return "
    "b instanceof "
    "$RefAddr&&this.kind===b.kind&&$nameEq(this.value,b.value);}hashCode(){let "
    "h=$nameHash(this.kind);if(!Array.isArray(this.value))return "
    "(h+$nameHash(this.value))|0;for(let "
    "i=0;i<this.value.length;i++)h=(h+this.value[i])|0;return h;} "
    "toString(){let s='Type: '+this.kind+'\\n';if(!Array.isArray(this.value))return "
    "s+'Content: '+this.value+'\\n';s='Address '+s+'AddressContents: ';for(let "
    "i=0;i<Math.min(32,this.value.length);i++)s+=(this.value[i]>>>0).toString(16)+' "
    "';return s+(this.value.length>=32?' ...\\n':'');}} "
    "class $Ref "
    "{name:string;factory:any=null;location:any=null;items:any[]=[];constructor(n:"
    "string,...args:any[]){this.name=n;if(args.length===1||args.length===3)this.items."
    "push(args.shift());if(args.length){this.factory=args[0];this.location=args[1];}} "
    "getClassName(){return this.name;}getFactoryClassName(){return "
    "this.factory;}getFactoryClassLocation(){return this.location;}getAll(){return new "
    "$Names(this.items);}size(){return this.items.length;} "
    "add(...args:any[]){if(args.length===1)this.items.push(args[0]);else "
    "this.items.splice($nameIndex(args[0],this.size()+1),0,args[1]);}remove(i:number){"
    "return "
    "this.items.splice($nameIndex(i,this.size()),1)[0];}clear(){this.items=[];}get(key:"
    "any):any{if(typeof key==='number')return "
    "this.items[$nameIndex(key,this.size())];for(let "
    "i=0;i<this.size();i++)if(this.items[i].kind===key)return this.items[i];return "
    "null;} "
    "clone(){const r=new "
    "$Ref(this.name,this.factory,this.location);r.items=this.items.slice();return "
    "r;}equals(v:any){if(!(v instanceof "
    "$Ref)||this.name!==v.name||this.size()!==v.size())return false;for(let "
    "i=0;i<this.size();i++)if(!this.items[i].equals(v.items[i]))return false;return "
    "true;} "
    "hashCode(){let h=$nameHash(this.name);for(let "
    "i=0;i<this.size();i++)h=(h+this.items[i].hashCode())|0;return h;}toString(){let "
    "s='Reference Class Name: '+this.name+'\\n';for(let "
    "i=0;i<this.size();i++)s+=this.items[i].toString();return s;}} "
    "class $LinkRef extends $Ref {constructor(n:any){super('javax.naming.LinkRef',new "
    "$RefAddr('LinkAddress',n.toString()));}getLinkName(){const "
    "a=this.get('LinkAddress');if(!a||typeof a.value!=='string')throw "
    "$namingProblem('javax.naming.MalformedLinkException','javax.naming.LinkException')"
    ";return a.value;}} "
    /* Resolution records and local naming errors. */
    "class $Resolution "
    "{obj:any=null;tail:any=null;constructor(o:any=null,n:any=null){this.obj=o;this."
    "setRemainingName(typeof n==='string'?new "
    "$Composite(n):n);}getResolvedObj():any{return "
    "this.obj;}setResolvedObj(v:any){this.obj=v;}getRemainingName():any{return "
    "this.tail;}setRemainingName(v:any){this.tail=v===null?null:v.clone();}"
    "appendRemainingName(n:any){if(n===null)return;if(this.tail===null)this."
    "setRemainingName(n);else "
    "this.tail.addAll(n);}appendRemainingComponent(s:any){if(s!==null)this."
    "appendRemainingName(new $Composite().add(s));}} "
    "class $NameProblem extends $Resolution "
    "{message:any;resolved:any=null;cause:any=null;causeSet=false;typeName='javax."
    "naming.NamingException';parent='javax.naming.NamingException';constructor(s:any="
    "null){super();this.message=s;}"
    "matches(t:string):boolean{return "
    "t==='javax.naming.NamingException'||t===this.parent||t===this.typeName;}"
    "getMessage():any{return this.message;}getExplanation():any{return "
    "this.message;}getResolvedName():any{return "
    "this.resolved;}setResolvedName(n:any){this.resolved=n===null?null:n.clone();}"
    "getRootCause():any{return this.cause;}getCause():any{return "
    "this.cause;}setRootCause(c:any){if(c!==this)this.cause=c;}initCause(c:any){if("
    "this.causeSet)throw new Error('IllegalStateException');if(c===this)throw new "
    "Error('IllegalArgumentException');this.causeSet=true;this.cause=c;return this;} "
    "toString(detail:boolean=false):string{let "
    "s=this.typeName;if(this.message!==null)s+=': "
    "'+this.message;if(this.cause!==null)s+=' [Root exception is "
    "'+this.cause.toString()+']';if(this.tail!==null)s+=\"; remaining name "
    "'\"+this.tail.toString()+\"'\";if(detail&&this.obj!==null)s+='; resolved object "
    "'+this.obj;return s;}} "
    "class $LinkProblem extends $NameProblem "
    "{ex:any=null;left:any=null;found:any=null;value:any=null;constructor(s:any=null){"
    "super(s);this.typeName='javax.naming.LinkException';}getLinkExplanation():any{"
    "return "
    "this.ex;}setLinkExplanation(t:any){this.ex=t;}getLinkRemainingName():any{return "
    "this.left;}setLinkRemainingName(n:any){this.left=n===null?null:n.clone();}"
    "getLinkResolvedName():any{return "
    "this.found;}setLinkResolvedName(n:any){this.found=n===null?null:n.clone();}"
    "getLinkResolvedObj():any{return "
    "this.value;}setLinkResolvedObj(v:any){this.value=v;}toString(detail:boolean=false)"
    ":string{let s=super.toString(detail)+\"; Link Remaining Name: "
    "'\"+(this.left===null?'null':this.left.toString())+\"'\";if(detail&&this.value!=="
    "null)s+='; Link Resolved Object: '+this.value;return s;}} "
    "function $namingProblem(type:string,parent:string,message:any=null):any{"
    "const e=parent==='javax.naming.LinkException'?new $LinkProblem(message):new "
    "$NameProblem(message);"
    "e.typeName=type;e.parent=parent;return e;}"
    "class $CannotProceed extends $NameProblem "
    "{alt:any=null;ctx:any=null;env:any=null;remaining:any=null;constructor(s:any=null)"
    "{super(s);this.typeName='javax.naming.CannotProceedException';}getAltName():any{"
    "return this.alt;}setAltName(a:any){this.alt=a;}getAltNameCtx():any{return "
    "this.ctx;}setAltNameCtx(a:any){this.ctx=a;}getEnvironment():any{return "
    "this.env;}setEnvironment(a:any){this.env=a;}getRemainingNewName():any{return "
    "this.remaining;}setRemainingNewName(a:any){this.remaining=a===null?null:a.clone();"
    "}} "
    "class $ModificationProblem extends $NameProblem "
    "{mods:any=null;constructor(s:any=null){super(s);this.typeName='javax.naming."
    "directory.AttributeModificationException';}getUnexecutedModifications():any{"
    "return "
    "this.mods;}setUnexecutedModifications(v:any){this.mods=v;}toString(detail:boolean="
    "false):string{const s=super.toString(detail);return "
    "this.mods===null||!this.mods.length?s:s+'First unexecuted modification: "
    "'+this.mods[0].toString();}} "
    "class $BasicControl "
    "{id:string;critical:boolean;value:any;constructor(id:string,critical:boolean="
    "false,value:any=null){this.id=id;this.critical=critical;this.value=value;}getID(){"
    "return this.id;}isCritical(){return this.critical;}getEncodedValue():any{return "
    "this.value;}} "
    "class $SortKey "
    "{id:string;asc:boolean;rule:any;constructor(id:string,asc:boolean=true,rule:any="
    "null){this.id=id;this.asc=asc;this.rule=rule;}getAttributeID(){return "
    "this.id;}isAscending(){return this.asc;}getMatchingRuleID():any{return "
    "this.rule;}} "
    "class $DirResult "
    "{obj:any;attrs:any;constructor(o:any,a:any){this.obj=o;this.attrs=a;}getObject():"
    "any{return this.obj;}getAttributes():any{return this.attrs;}} "
    /* LDAP distinguished names are indexed from the root. */
    "function $dnSplit(s:string,delim:string):string[]{let "
    "a:string[]=[],start=0,q=false;for(let i=0;i<s.length;i++){const "
    "c=s[i];if(c==='\\\\'){i++;if(i===s.length)throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";}else if(c==='\"')q=!q;else "
    "if(!q&&delim.indexOf(c)>=0){a.push(s.slice(start,i));start=i+1;}}if(q)throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";a.push(s.slice(start));return a;} "
    "function $dnEscape(v:any):string{const "
    "hex='0123456789abcdef';if(Array.isArray(v)){let h='#';for(let "
    "i=0;i<v.length;i++)h+=hex[(v[i]>>4)&15]+hex[v[i]&15];return h;}let "
    "s='',lo=0,hi=v.length;while(lo<hi&&(v[lo]===' "
    "'||v[lo]==='\\r'))lo++;while(hi>lo&&(v[hi-1]===' '||v[hi-1]==='\\r'))hi--;for(let "
    "i=0;i<v.length;i++){if(i<lo||i>=hi||',=+<>#;\"\\\\'.indexOf(v[i])>=0)s+='\\\\';s+="
    "v[i];}return s;} "
    "function $dnValue(raw:string):any{let v=raw.trim();if(raw.endsWith(' "
    "')&&v.endsWith('\\\\'))v+=' ';if(v.startsWith('#')){let "
    "bytes:number[]=[];if(v.length%2===0)throw new "
    "Error('IllegalArgumentException');for(let i=1;i<v.length;i+=2){const "
    "b=parseInt(v.slice(i,i+2),16);if(b!==b)throw new "
    "Error('IllegalArgumentException');bytes.push(b>127?b-256:b);}return "
    "bytes;}if(v.startsWith('\"')&&v.endsWith('\"'))v=v.slice(1,-1);let "
    "s='',need=0,n=0;for(let "
    "i=0;i<v.length;i++){if(v[i]!=='\\\\'){s+=v[i];continue;}i++;const "
    "hex='0123456789abcdef',a=hex.indexOf(v.charAt(i).toLowerCase());if(a<0){s+=v[i];"
    "continue;}const "
    "b=hex.indexOf(v.charAt(++i).toLowerCase());if(b<0||i>=v.length)throw new "
    "Error('IllegalArgumentException');const "
    "c=16*a+b;if(need){n=n*64+(c&63);need--;}else "
    "if(c<128)n=c;else{need=c<224?1:c<240?2:3;n=c&(127>>(need+1));}if(!need){if(n>"
    "65535){n-=65536;s+=String.fromCharCode(55296+(n>>10),56320+(n&1023));}else "
    "s+=String.fromCharCode(n);}}if(need)throw new "
    "Error('IllegalArgumentException');return s;} "
    "function $dnCmp(a:string,b:string):number{for(let "
    "i=0;i<Math.min(a.length,b.length);i++){const "
    "d=a.charCodeAt(i)-b.charCodeAt(i);if(d)return d;}return a.length-b.length;} "
    "class $Rdn "
    "{items:any[]=[];constructor(x:any,...args:any[]){if(args.length)this.insert(x,"
    "args[0]);else if(x instanceof $Rdn)this.items=x.items.slice();else if(x "
    "instanceof $Attrs){if(!x.size())throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";for(let "
    "i=0;i<x.size();i++)this.insert(x.items[i].id,x.items[i].get());}else "
    "if(x!==''){const a=$dnSplit(x,'+');for(let i=0;i<a.length;i++){const "
    "k=a[i].indexOf('=');if(k<1)throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";this.insert(a[i].slice(0,k).trim(),$dnValue(a[i]."
    "slice(k+1)));}}} "
    "insert(t:string,v:any){if(!t.length||v===null)throw "
    "$namingProblem('javax.naming.InvalidNameException','javax.naming.NamingException')"
    ";const "
    "item={t:t,v:Array.isArray(v)?v.slice():v,key:t.toUpperCase(),value:typeof "
    "v==='string'?v.toUpperCase():$dnEscape(v)};let "
    "i=0;while(i<this.items.length&&this.cmp(item,this.items[i])>=0)i++;this.items."
    "splice(i,0,item);} "
    "cmp(a:any,b:any):number{return "
    "$dnCmp(a.key,b.key)||$dnCmp(a.value,b.value);}size(){return "
    "this.items.length;}getType(){return this.items[0].t;}getValue():any{const "
    "v=this.items[0].v;return Array.isArray(v)?v.slice():v;} "
    "compareTo(b:any):number{if(!(b instanceof $Rdn))throw new "
    "Error('ClassCastException');for(let "
    "i=0;i<Math.min(this.size(),b.size());i++){const "
    "d=this.cmp(this.items[i],b.items[i]);if(d)return d;}return "
    "this.size()-b.size();}equals(b:any){return b instanceof "
    "$Rdn&&this.compareTo(b)===0;}hashCode(){let h=0;for(let "
    "i=0;i<this.size();i++){const "
    "p=this.items[i];h=(h+$nameHash(p.key)+$nameHash(p.value))|0;}return h;} "
    "toAttributes(){const a=new $Attrs(true);for(let i=0;i<this.size();i++){const "
    "p=this.items[i],old=a.get(p.t);if(old===null)a.put(p.t,p.v);else "
    "old.add(p.v);}return a;}toString(){let s='';for(let i=0;i<this.size();i++){const "
    "p=this.items[i];s+=(i?'+':'')+p.t+'='+$dnEscape(p.v);}return s;}} "
    "class $LdapName {parts:any[]=[];raw:any=null;constructor(v:any){if(typeof "
    "v==='string'){this.raw=v;if(v.length){const a=$dnSplit(v,',;');for(let "
    "i=a.length-1;i>=0;i--)this.parts.push(new $Rdn(a[i]));}}else this.addAll(v);} "
    "size(){return this.parts.length;}isEmpty(){return "
    "!this.size();}getRdn(i:number):any{return "
    "this.parts[$nameIndex(i,this.size())];}get(i:number):string{return "
    "this.getRdn(i).toString();}getAll(){let a:string[]=[];for(let "
    "i=0;i<this.size();i++)a.push(this.get(i));return new $Names(a);}getRdns(){const "
    "r=new $Sequence('ArrayList');r.a=this.parts;r.frozen=true;return r;} "
    "getPrefix(i:number){const a=new "
    "$LdapName('');a.raw=null;a.parts=this.parts.slice(0,$nameIndex(i,this.size()+1));"
    "return a;}getSuffix(i:number){const a=new "
    "$LdapName('');a.raw=null;a.parts=this.parts.slice($nameIndex(i,this.size()+1));"
    "return a;}clone(){const a=this.getPrefix(this.size());a.raw=this.raw;return a;} "
    "add(...args:any[]){const "
    "v=args[args.length-1],i=args.length===1?this.size():$nameIndex(args[0],this.size()"
    "+1);this.parts.splice(i,0,v instanceof $Rdn?v:new $Rdn(v));this.raw=null;return "
    "this;} "
    "addAll(...args:any[]){const "
    "v=args[args.length-1],pos=args.length===1?this.size():$nameIndex(args[0],this."
    "size()+1),n=v.size();const a:any[]=[];for(let i=0;i<n;i++){const r=v instanceof "
    "$LdapName?v.getRdn(i):v.get(i);a.push(r instanceof $Rdn?r:new $Rdn(r));}for(let "
    "i=0;i<n;i++)this.parts.splice(pos+i,0,a[i]);this.raw=null;return this;} "
    "remove(i:number){this.raw=null;return "
    "this.parts.splice($nameIndex(i,this.size()),1)[0].toString();}startsWith(v:any){"
    "return v.size()<=this.size()&&this.getPrefix(v.size()).equals(new "
    "$LdapName(v));}endsWith(v:any){return "
    "v.size()<=this.size()&&this.getSuffix(this.size()-v.size()).equals(new "
    "$LdapName(v));} "
    "compareTo(v:any):number{if(!(v instanceof $LdapName))throw new "
    "Error('ClassCastException');for(let "
    "i=0;i<Math.min(this.size(),v.size());i++){const "
    "d=this.getRdn(i).compareTo(v.getRdn(i));if(d)return d;}return "
    "this.size()-v.size();}equals(v:any){return v instanceof "
    "$LdapName&&this.compareTo(v)===0;}hashCode(){let h=0;for(let "
    "i=0;i<this.size();i++)h=(h+this.getRdn(i).hashCode())|0;return h;} "
    "toString():string{if(this.raw!==null)return this.raw;let s='';for(let "
    "i=this.size()-1;i>=0;i--)s+=(i===this.size()-1?'':',')+this.get(i);return s;}} ";
