/* java.util.logging shares the canonical Level constants with JDK field reads.
 * Resolve named loggers by namespace. Filtering precedes handler publication. */
static const char *logging_type(const char *owner) {
  if (strncmp(owner, "java.util.logging.", 18)) {
    return NULL;
  }
  const char *n = owner + 18;
  if (!strcmp(n, "LogRecord")) {
    return "$LogRecord";
  }
  if (!strcmp(n, "Level")) {
    return "$jdkLevel";
  }
  if (!strcmp(n, "Logger")) {
    return "$Logger";
  }
  if (!strcmp(n, "LogManager")) {
    return "$LogRegistry";
  }
  if (!strcmp(n, "Handler") || !strcmp(n, "MemoryHandler") ||
      !strcmp(n, "StreamHandler")) {
    return "$LogHandler";
  }
  if (!strcmp(n, "Formatter") || !strcmp(n, "SimpleFormatter")) {
    return "$LogFormatter";
  }
  if (!strcmp(n, "ErrorManager")) {
    return "$LogErrors";
  }
  return NULL;
}

static const char *sdk_call(Java *j, const char *owner, Lexer *look);
static void arguments(Java *j);

static const char *logging_call(Java *j) {
  if (j->l.token.kind != TOK_NAME || (strcmp(j->l.token.text, "java") &&
                                      !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer look;
  const char *owner = "java.util.logging.Logger";
  const char *name = sdk_call(j, owner, &look);
  if (!name) {
    owner = "java.util.logging.LogManager";
    name = sdk_call(j, owner, &look);
  }
  if (!name) {
    owner = "java.util.logging.Level";
    name = sdk_call(j, owner, &look);
  }
  if (!name || (strcmp(name, "getLogger") && strcmp(name, "getGlobal") &&
                strcmp(name, "getAnonymousLogger") && strcmp(name, "getLogManager") &&
                strcmp(name, "parse"))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->logging = 1;
  write_word(j, format(j, "$logs.%s", name));
  arguments(j);
  return owner;
}

static void logging_levels(Java *j) {
  static const char *names[] = {"OFF",  "SEVERE", "WARNING", "INFO", "CONFIG",
                                "FINE", "FINER",  "FINEST",  "ALL",  NULL};
  const char *list = "";
  for (int i = 0; names[i]; i++) {
    Name *level = sdk_descriptor(j, format(j, "java.util.logging.Level.%s", names[i]));
    list = format(j, "%s%s%s", list, i ? "," : "", level->type);
  }
  wrap(j, 0, format(j, "function $knownLevels():any[]{return [%s];}", list), "");
}

static const char logging_support[] =
    "class $LogRecord { "
    "level:any;message:any;source:any=null;method:any=null;logger:any=null;params:any="
    "null;thrown:any=null;bundle:any=null;bundleName:any=null;sequence:number;thread=1;"
    "millis:number; "
    "constructor(level:any,message:any){this.setLevel(level);this.message=message;this."
    "sequence=$logSequence++;this.millis=Date.now();} "
    "setLevel(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.level=v;}getLevel():any{return this.level;} "
    "setThreadID(id:number){this.thread=id;}getThreadID(){return "
    "this.thread<0||this.thread>2147483647?-2-(this.thread&1073741823):this.thread;} "
    "setLongThreadID(id:number){this.thread=id;return this;}getLongThreadID(){return "
    "this.thread;} "
    "setMessage(v:any){this.message=v;}getMessage():any{return this.message;} "
    "setSourceClassName(v:any){this.source=v;}getSourceClassName():any{return "
    "this.source;} "
    "setSourceMethodName(v:any){this.method=v;}getSourceMethodName():any{return "
    "this.method;} "
    "setLoggerName(v:any){this.logger=v;}getLoggerName():any{return this.logger;} "
    "setParameters(v:any){this.params=v;}getParameters():any{return this.params;} "
    "setThrown(v:any){this.thrown=v;}getThrown():any{return this.thrown;} "
    "setResourceBundle(v:any){this.bundle=v;}getResourceBundle():any{return "
    "this.bundle;} "
    "setResourceBundleName(v:any){this.bundleName=v;}getResourceBundleName():any{"
    "return this.bundleName;} "
    "setSequenceNumber(v:any){this.sequence=v;}getSequenceNumber():any{return "
    "this.sequence;} "
    "setMillis(v:any){this.millis=v;}getMillis():any{return this.millis;} "
    "} "
    "let $logSequence=0; "
    "class $LogFormatter { "
    "two(n:number){return n<10?'0'+n:String(n);} "
    "format(r:any){const t=new $UtilDate(r.getMillis());const h=t.getHours();const "
    "who=r.getSourceClassName()===null?r.getLoggerName():r.getSourceClassName()+(r."
    "getSourceMethodName()===null?'':' '+r.getSourceMethodName());const "
    "months=['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'];"
    "return months[t.getMonth()]+' '+this.two(t.getDate())+', '+(t.getYear()+1900)+' "
    "'+(h%12||12)+':'+this.two(t.getMinutes())+':'+this.two(t.getSeconds())+' "
    "'+(h>=12?'PM':'AM')+' '+who+'\\n'+r.getLevel().getLocalizedName()+': "
    "'+this.formatMessage(r)+'\\n';} "
    "getHead(h:any){return '';}getTail(h:any){return '';} "
    "formatMessage(r:any):any{const m=r.getMessage();const "
    "p=r.getParameters();if(m===null||p===null||!p.length||m.indexOf('{')<0)return "
    "m;let out='';let quoted=false;for(let i=0;i<m.length;i++){const "
    "c=m.charAt(i);if(c===\"'\"){if(m.charAt(i+1)===\"'\"){i++;out+=c;}else "
    "quoted=!quoted;}else if(!quoted&&c==='{'){const "
    "j=m.indexOf('}',i+1);if(j<0)return m;const k=m.substring(i+1,j);const "
    "n=Number(k);if(String(n)!==k||n<0)return "
    "m;out+=n<p.length?String(p[n]):m.substring(i,j+1);i=j;}else out+=c;}return out;}} "
    "class $LogErrors "
    "{reported=false;error(msg:any,e:any,code:number){if(this.reported)return;this."
    "reported=true;$println('java.util.logging.ErrorManager: '+code+(msg===null?'':': "
    "'+msg));}} "
    "class $LogHandler { "
    "kind:string;level:any;filter:any=null;formatter:any=null;errors:any=new "
    "$LogErrors();encoding:any=null;target:any=null;capacity=0;buffer:any[]=[];"
    "threshold:any=null;closed=false; "
    "constructor(k:string,...a:any[]){this.kind=k;this.level=$logs.parse(k==='"
    "MemoryHandler'?'ALL':'INFO');if(k==='MemoryHandler'){if(a.length!==3||a[0]===null|"
    "|a[2]===null)throw new Error('NullPointerException');if(a[1]<=0)throw new "
    "Error('IllegalArgumentException');this.target=a[0];this.capacity=a[1];this."
    "threshold=a[2];}else{this.formatter=a.length?a[1]:new "
    "$LogFormatter();if(a.length)this.target=a[0];}} "
    "getLevel(){return this.level;}setLevel(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.level=v;} "
    "setFilter(v:any){this.filter=v;}getFilter(){return "
    "this.filter;}setErrorManager(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.errors=v;}getErrorManager(){return "
    "this.errors;} "
    "setFormatter(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.formatter=v;}getFormatter(){return "
    "this.formatter;} "
    "setPushLevel(v:any){if(v===null)throw new "
    "Error('NullPointerException');this.threshold=v;}getPushLevel(){return "
    "this.threshold;} "
    "getEncoding(){return "
    "this.encoding;}setEncoding(v:any){if(v!==null&&v.toUpperCase()!=='UTF-8'&&v."
    "toUpperCase()!=='UTF8')throw new "
    "Error('UnsupportedEncodingException');this.encoding=v;} "
    "isLoggable(r:any):boolean{return "
    "!this.closed&&this.target!==null&&r!==null&&this.level.intValue()!==2147483647&&r."
    "getLevel().intValue()>=this.level.intValue()&&(this.filter===null||this.filter."
    "isLoggable(r));} "
    "publish(r:any){if(!this.isLoggable(r))return;if(this.kind==='MemoryHandler'){if("
    "this.buffer.length===this.capacity)this.buffer.shift();this.buffer.push(r);if(r."
    "getLevel().intValue()>=this.threshold.intValue())this.push();}else{const "
    "line=this.formatter.format(r);this.target.write($utfBytes(line,false));}} "
    "push(){const entries=this.buffer;this.buffer=[];for(let "
    "i=0;i<entries.length;i++)this.target.publish(entries[i]);} "
    "flush(){if(this.target!==null&&!this.closed)this.target.flush();}close(){if(!this."
    "closed&&this.target!==null)this.target.close();this.closed=true;if(this.kind==='"
    "MemoryHandler')this.level=$logs.parse('OFF');}} "
    "class $Logger { "
    "name:any;level:any=null;parent:any=null;filter:any=null;handlers:any[]=[];"
    "propagate=true;bundleName:any=null;bundle:any=null; "
    "constructor(name:any,parent:any){this.name=name;this.parent=parent;} "
    "getName(){return this.name;}getParent(){return "
    "this.parent;}setParent(p:any){if(p===null)throw new "
    "Error('NullPointerException');this.parent=p;} "
    "getLevel(){return "
    "this.level;}setLevel(v:any){this.level=v;}setFilter(v:any){this.filter=v;}"
    "getFilter(){return this.filter;} "
    "getHandlers():any[]{return "
    "this.handlers.slice();}addHandler(h:any){if(h===null)throw new "
    "Error('NullPointerException');this.handlers.push(h);}removeHandler(h:any){const "
    "i=this.handlers.indexOf(h);if(i>=0)this.handlers.splice(i,1);} "
    "getUseParentHandlers(){return "
    "this.propagate;}setUseParentHandlers(b:boolean){this.propagate=b;} "
    "getResourceBundleName(){return this.bundleName;}getResourceBundle(){return "
    "this.bundle;} "
    "isLoggable(level:any):boolean{let "
    "p:any=this;while(p!==null&&p.level===null)p=p.parent;const "
    "min=p===null?800:p.level.intValue();return "
    "min!==2147483647&&level.intValue()>=min;} "
    "send(r:any):void{if(!this.isLoggable(r.getLevel())||(this.filter!==null&&!this."
    "filter.isLoggable(r)))return;let p:any=this;while(p!==null){const "
    "list=p.getHandlers();for(let "
    "i=0;i<list.length;i++)list[i].publish(r);p=p.propagate?p.parent:null;}} "
    "record(l:any,c:any,m:any,msg:any,a:any){if(!this.isLoggable(l))return;let "
    "ex:any=null;if(a!==null&&typeof a.get==='function'){ex=msg;msg=a;a=null;}const "
    "r=new $LogRecord(l,msg!==null&&typeof "
    "msg.get==='function'?msg.get():msg);r.setLoggerName(this.name);r."
    "setSourceClassName(c);r.setSourceMethodName(m);if(a!==null){if(a instanceof "
    "Error||typeof a.getMessage==='function')ex=a;else "
    "r.setParameters(Array.isArray(a)?a:[a]);}r.setThrown(ex);this.send(r);} "
    "log(l:any,msg:any=null,a:any=null){if(l instanceof $LogRecord)this.send(l);else "
    "this.record(l,null,null,msg,a);} "
    "logp(l:any,c:any,m:any,msg:any,a:any=null){this.record(l,c,m,msg,a);} "
    "entering(c:any,m:any,v:any=null){let msg='ENTRY';if(v!==null){const "
    "n=Array.isArray(v)?v.length:1;for(let i=0;i<n;i++)msg+=' "
    "{'+i+'}';}this.record($logs.parse('FINER'),c,m,msg,v);} "
    "exiting(c:any,m:any,v:any=null){this.record($logs.parse('FINER'),c,m,v===null?'"
    "RETURN':'RETURN {0}',v);} "
    "throwing(c:any,m:any,e:any){const r=new "
    "$LogRecord($logs.parse('FINER'),'THROW');r.setSourceClassName(c);r."
    "setSourceMethodName(m);r.setLoggerName(this.name);r.setThrown(e);this.send(r);} "
    "severe(msg:any){this.log($logs.parse('SEVERE'),msg);} "
    "warning(msg:any){this.log($logs.parse('WARNING'),msg);} "
    "info(msg:any){this.log($logs.parse('INFO'),msg);} "
    "config(msg:any){this.log($logs.parse('CONFIG'),msg);} "
    "fine(msg:any){this.log($logs.parse('FINE'),msg);} "
    "finer(msg:any){this.log($logs.parse('FINER'),msg);} "
    "finest(msg:any){this.log($logs.parse('FINEST'),msg);} "
    "} "
    "class $LogRegistry {getLogger(n:string):any{return $logs.findLogger(n);}} "
    "class $LogManager { "
    "registry=new $LogRegistry(); "
    "names=new Map<string,any>();levels:any[]=[]; "
    "getLogManager(){return this.registry;} "
    "parse(s:string):any{if(s===null)throw new "
    "Error('NullPointerException');if(!this.levels.length)this.levels=$knownLevels();"
    "for(let i=0;i<this.levels.length;i++){const "
    "l=this.levels[i];if(l.getName()===s||String(l.intValue())===s)return l;}const "
    "n=Number(s);if(s.length&&n===(n|0)&&String(n)===s){const l=new "
    "$jdkLevel(s,n);this.levels.push(l);return l;}throw new "
    "Error('IllegalArgumentException');} "
    "parent(name:string):any{let pos=name.lastIndexOf('.');while(pos>0){const "
    "key=name.substring(0,pos);if(this.names.has(key))return "
    "this.names.get(key);pos=key.lastIndexOf('.');}return this.getLogger('');} "
    "getLogger(name:string,bundle:any=null):any{if(name===null)throw new "
    "Error('NullPointerException');if(bundle!==null)throw new "
    "Error('MissingResourceException');if(!this.names.has(name)){const "
    "p=name===''?null:this.parent(name);const x=new "
    "$Logger(name,p);if(name==='')x.setLevel(this.parse('INFO'));this.names.set(name,x)"
    ";if(name!=='')this.names.forEach((c:any,key:string)=>{if(key.startsWith(name+'.'))"
    "c.setParent(this.parent(key));});}return this.names.get(name);} "
    "findLogger(name:string):any{return "
    "this.names.has(name)?this.names.get(name):null;} "
    "getAnonymousLogger(bundle:any=null){if(bundle!==null)throw new "
    "Error('MissingResourceException');return new "
    "$Logger(null,this.getLogger(''));}getGlobal(){return this.getLogger('global');}} "
    "const $logs=new $LogManager(); ";
