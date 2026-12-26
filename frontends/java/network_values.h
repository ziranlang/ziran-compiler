/* URI and URL component access is local. No connection or name service is
 * involved in parsing paths, form data, or cookie attributes. */
static const char *net_type(const char *owner) {
  if (!strcmp(owner, "java.io.File")) {
    return "$UnixFile";
  }
  if (!strcmp(owner, "java.nio.file.Path")) {
    return "$UnixPath";
  }
  if (!strcmp(owner, "java.net.URI")) {
    return "$JavaURI";
  }
  if (!strcmp(owner, "java.net.URL")) {
    return "$JavaURL";
  }
  if (!strcmp(owner, "java.net.HttpCookie")) {
    return "$JavaCookie";
  }
  if (!strcmp(owner, "java.net.InetAddress")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.Inet6Address")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.Inet4Address")) {
    return "$IP";
  }
  if (!strcmp(owner, "java.net.InetSocketAddress")) {
    return "$Endpoint";
  }
  if (!strcmp(owner, "java.net.SocketAddress")) {
    return "$Endpoint";
  }
  if (!strcmp(owner, "java.net.DatagramPacket")) {
    return "$Packet";
  }
  return NULL;
}

static void enable_network_values(Java *j) {
  j->network_values = j->java_text = j->builders = j->pipelines = 1;
}

static const char *network_call(Java *j) {
  Lexer cast = j->l;
  if (token_take(&cast, "(")) {
    int qualified = token_take(&cast, "java") && token_take(&cast, ".") &&
                    token_take(&cast, "net") && token_take(&cast, ".");
    if (!token_is(&cast, "Inet4Address") && !token_is(&cast, "Inet6Address")) {
      return NULL;
    }
    const char *owner = format(j, "java.net.%s", cast.token.text);
    Name *import = lookup(j->declared_types, cast.token.text);
    if (!qualified && (!import || !import->type || strcmp(import->type, owner))) {
      return NULL;
    }
    lex_next(&cast);
    if (!token_take(&cast, ")")) {
      return NULL;
    }
    while (j->l.token.start < cast.token.start) {
      next(j);
    }
    enable_network_values(j);
    write_word(j, "$ipCast(");
    operation(j, 14);
    write_word(j, !strcmp(owner, "java.net.Inet4Address") ? ",4)" : ",16)");
    return owner;
  }
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }

  Lexer end;
  const char *field = sdk_member(j, "java.io.File", &end);
  if (field) {
    const char *names[] = {"separator", "pathSeparator", "separatorChar",
                           "pathSeparatorChar", NULL};
    const char *values[] = {"'/'", "':'", "47", "58"};
    for (int i = 0; names[i]; i++) {
      if (!strcmp(field, names[i])) {
        while (j->l.token.start < end.token.start) {
          next(j);
        }
        write_word(j, values[i]);
        return i < 2 ? "String" : "char";
      }
    }
  }

  static const struct {
    const char *type, *member, *call, *arg, *result;
  } calls[] = {
      {"java.nio.file.Path", "of", "$pathOf", NULL, "java.nio.file.Path"},
      {"java.nio.file.Paths", "get", "$pathOf", NULL, "java.nio.file.Path"},
      {"java.net.InetAddress", "getByAddress", "$ipBytes", NULL,
       "java.net.InetAddress"},
      {"java.net.InetAddress", "getByName", "$ipParse", NULL, "java.net.InetAddress"},
      {"java.net.InetAddress", "getAllByName", "$ipAll", NULL,
       "java.net.InetAddress[]"},
      {"java.net.InetAddress", "getLoopbackAddress", "$ipLoop", NULL,
       "java.net.InetAddress"},
      {"java.net.Inet6Address", "getByAddress", "$ipSix", NULL,
       "java.net.Inet6Address"},
      {"java.net.InetSocketAddress", "createUnresolved", "$unresolved", NULL,
       "java.net.InetSocketAddress"},
      {"java.net.URI", "create", "new $JavaURI", NULL, "java.net.URI"},
      {"java.net.URL", "of", "$uriURL", NULL, "java.net.URL"},
      {"java.net.HttpCookie", "domainMatches", "$cookieDomain", NULL, "boolean"},
      {"java.net.URLEncoder", "encode", "$urlForm", "true", "String"},
      {"java.net.URLDecoder", "decode", "$urlForm", "false", "String"},
      {NULL, NULL, NULL, NULL, NULL}};

  for (int i = 0; calls[i].type; i++) {
    Lexer look;
    const char *method = sdk_call(j, calls[i].type, &look);
    if (!method || strcmp(method, calls[i].member)) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_network_values(j);
    write_word(j, calls[i].call);
    argument_list(j, calls[i].arg);
    return calls[i].result;
  }
  return NULL;
}

static const char network_value_support[] =
    "function $percent(v:number):string{const digits='0123456789ABCDEF';return "
    "'%'+digits.charAt((v>>>4)&15)+digits.charAt(v&15);} "
    "function "
    "$uriQuote(s:string,allowed:string,encoding:number,ascii:boolean):string{let "
    "out='';for(let i=0;i<s.length;i++){const c=$javaPoint(s,i,s.length);const "
    "text=s.substring(i,i+(c>65535?2:1));if(c>65535)i++;if(c>=65&&c<=90||c>=97&&c<=122|"
    "|c>=48&&c<=57||allowed.indexOf(text)>=0||!ascii&&c>159&&!$javaSpace(c))out+=text;"
    "else if(c===32&&allowed==='.-*_')out+='+';else{const "
    "bytes=$encodeString(text,encoding);for(let "
    "k=0;k<bytes.length;k++)out+=$percent(bytes[k]);}}return out;} "
    "function "
    "$uriUnquote(s:any,form:boolean=false,encoding:number=8):any{if(s===null)return "
    "null;let out='';let i=0;const "
    "hex='0123456789abcdef';while(i<s.length){if(s.charAt(i)!=='%'){out+=form&&s."
    "charAt(i)==='+'?' ':s.charAt(i);i++;continue;}const "
    "data:number[]=[];while(i<s.length&&s.charAt(i)==='%'){if(i+3>s.length)throw new "
    "Error('IllegalArgumentException');const "
    "hi=hex.indexOf(s.charAt(i+1).toLowerCase());const "
    "lo=hex.indexOf(s.charAt(i+2).toLowerCase());if(hi<0||lo<0)throw new "
    "Error('IllegalArgumentException');data.push(16*hi+lo);i+=3;}out+=$decodeString("
    "data,0,data.length,encoding);}return out;} "
    "function $urlForm(encode:boolean,s:string,encoding:any='UTF-8'):string{const "
    "mode=$stringEncoding(encoding);return "
    "encode?$uriQuote(s,'.-*_',mode,true):$uriUnquote(s,true,mode);} "
    "function $uriPath(s:string):string{const parts=s.split('/');const "
    "out:string[]=[];let changed=false;for(let i=0;i<parts.length;i++){const "
    "part=parts[i];if(!part||part==='.'){if(i>0&&i+1<parts.length||part==='.')changed="
    "true;continue;}if(part==='..'&&out.length&&out[out.length-1]!=='..'){out.pop();"
    "changed=true;}else out.push(part);}if(!changed)return s;const "
    "absolute=s.startsWith('/');let "
    "result=(absolute?'/':'')+out.join('/"
    "');if(!absolute&&out.length&&out[0].indexOf(':')>=0)result='./"
    "'+result;if(result.length&&!result.endsWith('/')&&(s.endsWith('/')||s.endsWith('/"
    ".')||s.endsWith('/..')&&out[out.length-1]!=='..'))result+='/';return result;} "
    "function $uriPart(prefix:string,s:any):string{return s===null?'':prefix+s;} "
    "function $uriBuild(args:any[]):string{if(args.length===1)return args[0];const "
    "scheme=args[0];const legal=\"-_.!~*'();/?:@&=+$,[]\";const "
    "base=scheme===null?'':scheme+':';const fragment=args[args.length-1];const "
    "tail=fragment===null?'':'#'+$uriQuote(fragment,legal,8,false);if(args.length===3)"
    "return base+$uriQuote(args[1],legal,8,false)+tail; "
    "let "
    "authority='';if(args.length===5){if(args[1]!==null)authority='//"
    "'+$uriQuote(args[1],\"-_.!~*'();:@&=+$,[]\",8,false);}else{const "
    "host=args.length===4?args[1]:args[2];if(host!==null){authority='//"
    "';if(args.length===7&&args[1]!==null)authority+=$uriQuote(args[1],\"-_.!~*'();:&=+"
    "$,\",8,false)+'@';authority+=host.indexOf(':')>=0&&!host.startsWith('[')?'['+host+"
    "']':host;if(args.length===7&&args[3]!==-1)authority+=':'+args[3];}} "
    "const path=args.length===7?args[4]:args[2];const "
    "query=args.length===7?args[5]:args.length===5?args[3]:null;if(base&&path&&!path."
    "startsWith('/'))throw new Error('URISyntaxException');return "
    "base+authority+(path===null?'':$uriQuote(path,\"-_.!~*'();/"
    ":@&=+$,\",8,false))+(query===null?'':'?'+$uriQuote(query,legal,8,false))+tail;} "
    "function $validScheme(s:string):boolean{if(!s.length)return false;for(let "
    "i=0;i<s.length;i++){const "
    "c=s.charCodeAt(i);if(c>=65&&c<=90||c>=97&&c<=122)continue;if(!i||!(c>=48&&c<=57||"
    "c===43||c===45||c===46))return false;}return true;} "
    "function $uriCompare(a:any,b:any,fold:boolean):number{if(a===b)return "
    "0;if(a===null)return -1;if(b===null)return 1;let escaped=0;for(let "
    "i=0;i<Math.min(a.length,b.length);i++){const left=a.charAt(i);const "
    "right=b.charAt(i);const x=fold||escaped?left.toLowerCase():left;const "
    "y=fold||escaped?right.toLowerCase():right;if(x!==y)return "
    "x.charCodeAt(0)-y.charCodeAt(0);if(left==='%')escaped=2;else "
    "if(escaped)escaped--;}return a.length-b.length;} "
    "class $JavaURI{ "
    "text:string='';scheme:any=null;auth:any=null;user:any=null;host:any=null;port:"
    "number=-1;path:any=null;query:any=null;frag:any=null;ssp:string=''; "
    "constructor(...args:any[]){this.parse($uriBuild(args));}parse(raw:string):void{if("
    "raw===null)throw new Error('NullPointerException');this.text=raw;const "
    "hash=raw.indexOf('#');if(hash>=0){this.frag=raw.substring(hash+1);raw=raw."
    "substring(0,hash);}for(let i=0;i<this.text.length;i++){const "
    "c=this.text.charAt(i);if(c==='#'&&i!==hash||c.charCodeAt(0)<33||$javaSpace(c."
    "charCodeAt(0))||'<>\"{}|^`'.indexOf(c)>=0||c.charCodeAt(0)===92)throw new "
    "Error('URISyntaxException');if(c==='%')$uriUnquote(this.text.substring(i,i+3));} "
    "const colon=raw.indexOf(':');const slash=raw.indexOf('/');const "
    "mark=raw.indexOf('?');if(colon>=0&&(slash<0||slash>colon)&&(mark<0||mark>colon)){"
    "this.scheme=raw.substring(0,colon);if(!$validScheme(this.scheme))throw new "
    "Error('URISyntaxException');raw=raw.substring(colon+1);if(!raw.length)throw new "
    "Error('URISyntaxException');} "
    "this.ssp=raw;if(this.scheme!==null&&!raw.startsWith('/'))return;const "
    "q=raw.indexOf('?');if(q>=0){this.query=raw.substring(q+1);raw=raw.substring(0,q);}"
    " "
    "if(raw.startsWith('//')){let "
    "cut=raw.indexOf('/"
    "',2);if(cut<0)cut=raw.length;if(cut>2)this.auth=raw.substring(2,cut);else "
    "if(raw.length===2&&this.query===null&&this.frag===null)throw new "
    "Error('URISyntaxException');raw=raw.substring(cut);}this.path=raw;if(this.auth==="
    "null)return; "
    "const at=this.auth.indexOf('@');let host=this.auth.substring(at+1);const "
    "sep=host.lastIndexOf(':');let port=-1;if(sep>=0&&sep>host.lastIndexOf(']')){const "
    "digits=host.substring(sep+1);if(digits.length){port=0;for(let "
    "i=0;i<digits.length;i++){const "
    "c=digits.charCodeAt(i)-48;if(c<0||c>9)return;port=port*10+c;if(port>2147483647)"
    "return;}}host=host.substring(0,sep);} "
    "if(!host.length)return;if(host.startsWith('[')){if(!host.endsWith(']')||host."
    "indexOf(':')<0)throw new Error('URISyntaxException');}else{for(let "
    "i=0;i<host.length;i++){const "
    "c=host.charCodeAt(i);if(!(c===45||c===46||c>=48&&c<=57||c>=65&&c<=90||c>=97&&c<="
    "122))return;}if(host.startsWith('-')||host.endsWith('-')||host.startsWith('.')||"
    "host.indexOf('..')>=0)return;} "
    "if(at>=0)this.user=this.auth.substring(0,at);this.host=host;this.port=port;} "
    "getScheme():any{return this.scheme;}getRawSchemeSpecificPart():string{return "
    "this.ssp;}getSchemeSpecificPart():string{return $uriUnquote(this.ssp);} "
    "getRawAuthority():any{return this.auth;}getAuthority():any{return "
    "$uriUnquote(this.auth);}getRawUserInfo():any{return "
    "this.user;}getUserInfo():any{return $uriUnquote(this.user);} "
    "getHost():any{return this.host;}getPort():number{return "
    "this.port;}getPath():any{return $uriUnquote(this.path);}getRawPath():any{return "
    "this.path;}getRawQuery():any{return this.query;}getQuery():any{return "
    "$uriUnquote(this.query);}getRawFragment():any{return "
    "this.frag;}getFragment():any{return $uriUnquote(this.frag);} "
    "isAbsolute():boolean{return this.scheme!==null;}isOpaque():boolean{return "
    "this.path===null;} "
    "parseServerAuthority():$JavaURI{if(this.auth!==null&&this.host===null)throw new "
    "Error('URISyntaxException');return this;} "
    "toString():string{return this.text;}toASCIIString():string{let out='';for(let "
    "i=0;i<this.text.length;i++){const "
    "c=$javaPoint(this.text,i,this.text.length);if(c<128)out+=this.text.charAt(i);else "
    "out+=$uriQuote($builderPoint(c),'',8,true);if(c>=65536)i++;}return out;} "
    "base():string{return "
    "(this.scheme===null?'':this.scheme+':')+$uriPart('//',this.auth);} "
    "end():string{return $uriPart('?',this.query)+$uriPart('#',this.frag);} "
    "normalize():$JavaURI{if(this.isOpaque())return this;const "
    "path=$uriPath(this.path);return path===this.path?this:new "
    "$JavaURI(this.base()+path+this.end());} "
    "resolve(value:any):$JavaURI{const child=typeof value==='string'?new "
    "$JavaURI(value):value;if(this.isOpaque()||child.isAbsolute())return "
    "child;if(child.auth!==null)return new "
    "$JavaURI((this.scheme===null?'':this.scheme+':')+child.text);if(child.path===''&&"
    "child.query===null&&child.frag!==null)return new "
    "$JavaURI(this.base()+this.path+$uriPart('?',this.query)+child.end());let "
    "path=child.path;if(!path.startsWith('/')){const "
    "i=this.path.lastIndexOf('/');path=$uriPath((i<0&&this.auth!==null?'/"
    "':this.path.substring(0,i+1))+path);}return new "
    "$JavaURI(this.base()+path+child.end());} "
    "relativize(child:$JavaURI):$JavaURI{if(this.isOpaque()||child.isOpaque()||$"
    "uriCompare(this.scheme,child.scheme,true)!==0||$uriCompare(this.auth,child.auth,"
    "false)!==0)return child;let path=$uriPath(this.path);const "
    "other=$uriPath(child.path);if(path!==other){if(!path.endsWith('/'))path+='/"
    "';if(!other.startsWith(path))return child;}return new "
    "$JavaURI(other.substring(path.length)+child.end());} "
    "compareTo(b:$JavaURI):number{let "
    "n=$uriCompare(this.scheme,b.scheme,true);if(n)return "
    "n;if(this.isOpaque()!==b.isOpaque())return "
    "this.isOpaque()?1:-1;if(this.isOpaque())n=$uriCompare(this.ssp,b.ssp,false);else{"
    "if(this.host!==null&&b.host!==null){n=$uriCompare(this.user,b.user,false);if(!n)n="
    "$uriCompare(this.host,b.host,true);if(!n)n=this.port-b.port;}else "
    "n=$uriCompare(this.auth,b.auth,false);if(!n)n=$uriCompare(this.path,b.path,false);"
    "if(!n)n=$uriCompare(this.query,b.query,false);}return "
    "n?n:$uriCompare(this.frag,b.frag,false);} "
    "equals(b:any):boolean{return b instanceof $JavaURI&&this.compareTo(b)===0;} "
    "toURL():any{if(!this.isAbsolute())throw new "
    "Error('IllegalArgumentException');return new $JavaURL(this.text);}} "
    "class $JavaURL{ "
    "u:$JavaURI;protocol:string; "
    "constructor(...args:any[]){let uri:any=null;if(args.length===1)uri=new "
    "$JavaURI(args[0]);else if(args[0] instanceof "
    "$JavaURL||args[0]===null){if(args.length>2&&args[2]!==null)throw new "
    "Error('Unsupported URLStreamHandler');uri=args[0]===null?new "
    "$JavaURI(args[1]):args[0].u.resolve(args[1]);} "
    "else{if(args.length>4&&args[4]!==null)throw new Error('Unsupported "
    "URLStreamHandler');const port=args.length>=4?args[2]:-1;if(port< -1)throw new "
    "Error('MalformedURLException');const host=args[1];const "
    "authority=host===null?'':'//"
    "'+(host.indexOf(':')>=0&&!host.startsWith('[')?'['+host+']':host)+(port===-1?'':':"
    "'+port);uri=new $JavaURI(args[0]+':'+authority+args[args.length>=4?3:2]);} "
    "if(uri.scheme===null)throw new "
    "Error('MalformedURLException');this.u=uri;this.protocol=uri.scheme.toLowerCase();"
    "if(this.protocol!=='http'&&this.protocol!=='https'&&this.protocol!=='file'&&this."
    "protocol!=='ftp')throw new Error('MalformedURLException');} "
    "getProtocol():string{return this.protocol;}getAuthority():any{return "
    "this.u.auth;}getUserInfo():any{return this.u.user;}getHost():string{return "
    "this.u.host===null?'':this.u.host;}getPort():number{return this.u.port;} "
    "getDefaultPort():number{return "
    "this.protocol==='https'?443:this.protocol==='http'?80:this.protocol==='ftp'?21:-1;"
    "} "
    "getPath():string{return "
    "this.u.isOpaque()?this.u.ssp:this.u.path;}getQuery():any{return "
    "this.u.query;}getRef():any{return this.u.frag;}getFile():string{return "
    "this.getPath()+$uriPart('?',this.u.query);} "
    "toExternalForm():string{return "
    "this.protocol+':'+this.u.ssp+$uriPart('#',this.u.frag);}toString():string{return "
    "this.toExternalForm();}toURI():$JavaURI{return new "
    "$JavaURI(this.toExternalForm());} "
    "effectivePort():number{return "
    "this.u.port===-1?this.getDefaultPort():this.u.port;}sameFile(b:$JavaURL):boolean{"
    "return "
    "this.protocol===b.protocol&&this.getHost().toLowerCase()===b.getHost()."
    "toLowerCase()&&this.effectivePort()===b.effectivePort()&&this.getFile()===b."
    "getFile();}equals(b:any):boolean{return b instanceof "
    "$JavaURL&&this.getRef()===b.getRef()&&this.sameFile(b);}} "
    "function $uriURL(u:$JavaURI,handler:any):$JavaURL{if(handler!==null)throw new "
    "Error('Unsupported URLStreamHandler');return u.toURL();} "
    "function "
    "$cookieDomain(domain:any,host:any):boolean{if(domain===null||host===null)return "
    "false;const d=domain.toLowerCase();const h=host.toLowerCase();const "
    "dot=d.indexOf('.',d.startsWith('.')?1:0);if(d!=='.local'&&(dot<0||dot===d.length-"
    "1))return false;if(h.indexOf('.')<0&&(d==='.local'||d===h+'.local'))return "
    "true;if(h===d||d==='.'+h)return true;return "
    "h.length>d.length&&h.endsWith(d)&&h.substring(0,h.length-d.length).indexOf('.')<0;"
    "} "
    "function $cookieHash(s:any):number{let h=0;if(s!==null)for(let "
    "i=0;i<s.length;i++)h=(31*h+s.charCodeAt(i))|0;return h;} "
    "class $JavaCookie{ "
    "name:string;value:any;comment:any=null;commentURL:any=null;portlist:any=null;"
    "domain:any=null;path:any=null;secure:boolean=false;httpOnly:boolean=false;version:"
    "number=1;age:number=-1;discard:boolean=false;time:number; "
    "constructor(name:string,value:any){this.name=name.trim();this.value=value;this."
    "time=Date.now();if(!this.name.length||this.name.startsWith('$'))throw new "
    "Error('IllegalArgumentException');for(let i=0;i<this.name.length;i++){const "
    "c=this.name.charCodeAt(i);if(c<32||c>=127||c===44||c===59||c===32)throw new "
    "Error('IllegalArgumentException');}} "
    "getName():string{return this.name;}getValue():any{return "
    "this.value;}setValue(v:any):void{this.value=v;} "
    "getDomain():any{return "
    "this.domain;}setDomain(d:any):void{this.domain=d===null?null:d.toLowerCase();}"
    "getPath():any{return this.path;}setPath(p:any):void{this.path=p;} "
    "getComment():any{return "
    "this.comment;}setComment(c:any):void{this.comment=c;}getCommentURL():any{return "
    "this.commentURL;}setCommentURL(c:any):void{this.commentURL=c;} "
    "getDiscard():boolean{return "
    "this.discard;}setDiscard(v:boolean):void{this.discard=v;}getPortlist():any{return "
    "this.portlist;}setPortlist(v:any):void{this.portlist=v;} "
    "getSecure():boolean{return "
    "this.secure;}setSecure(v:boolean):void{this.secure=v;}isHttpOnly():boolean{return "
    "this.httpOnly;}setHttpOnly(v:boolean):void{this.httpOnly=v;} "
    "getVersion():number{return "
    "this.version;}setVersion(v:number):void{if(v!==0&&v!==1)throw new "
    "Error('IllegalArgumentException');this.version=v;} "
    "getMaxAge():number{return "
    "this.age;}setMaxAge(v:number):void{this.age=v;}hasExpired():boolean{return "
    "this.age===0||this.age>0&&Math.floor((Date.now()-this.time)/1000)>this.age;} "
    "clone():$JavaCookie{const c=new "
    "$JavaCookie(this.name,this.value);c.time=this.time;c.comment=this.comment;c."
    "commentURL=this.commentURL;c.portlist=this.portlist;c.domain=this.domain;c.path="
    "this.path;c.secure=this.secure;c.httpOnly=this.httpOnly;c.version=this.version;c."
    "age=this.age;c.discard=this.discard;return c;} "
    "equals(b:any):boolean{return b instanceof "
    "$JavaCookie&&this.name.toLowerCase()===b.name.toLowerCase()&&this.domain===b."
    "domain&&this.path===b.path;} "
    "hashCode():number{return "
    "($cookieHash(this.name.toLowerCase())+$cookieHash(this.domain)+$cookieHash(this."
    "path))|0;} "
    "toString():string{if(!this.version)return this.name+'='+this.value;let "
    "s=this.name+'=\"'+this.value+'\"';if(this.path!==null)s+=';$Path=\"'+this.path+'"
    "\"';if(this.domain!==null)s+=';$Domain=\"'+this.domain+'\"';if(this.portlist!=="
    "null)s+=';$Port=\"'+this.portlist+'\"';return s;}} "
#include "addresses.h"
#include "file_paths.h"
    ;
