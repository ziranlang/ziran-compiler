/* Certificate decisions made by Kotlin code, as Android's TLS stack asks for
 * them. The HTTP module reads the peer's key in a handshake that sends no
 * request. The program's X509TrustManager then accepts or rejects that key,
 * and the request goes only to a peer that proves it holds the same key. */
static Text named_lambda(Parser *, int, Text);

static int tls_symbol(Parser *p, Text n, Text imported, Text path) {
  if (imported) {
    return !strcmp(imported, path);
  }
  Text simple = strrchr(path, '.') + 1;
  return !strcmp(n, simple) && !lookup(p->source_types, n) &&
         has(p->wildcards, fmt(p, "%.*s", (int)(simple - path), path));
}

static Text tls_type(Parser *p, Text n, Text imported) {
  static Text const types[][2] = {
      {"javax.net.ssl.SSLContext", "$KSSLContext"},
      {"javax.net.ssl.X509TrustManager", "$KX509TrustManager"},
      {"java.security.cert.X509Certificate", "$KX509Certificate"},
  };
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (tls_symbol(p, n, imported, types[i][0])) {
      p->https_used |= 3;
      return types[i][1];
    }
  }
  return NULL;
}

static Text tls_expression(Parser *p, Text n, Text imported) {
  if (at(p, "(") &&
      tls_symbol(p, n, imported, "java.security.cert.CertificateException")) {
    Text message = arguments(p);
    return fmt(p, "({$exception:'CertificateException',message:%s})",
               *message ? message : "null");
  }
  if (at(p, "{") && tls_symbol(p, n, imported, "javax.net.ssl.HostnameVerifier")) {
    return named_lambda(p, 0, n);
  }
  if (at(p, "(") && tls_symbol(p, n, imported, "java.net.URL")) {
    p->uri = 1;
    return fmt(p, "$newURI(%s).toURL()", arguments(p));
  }
  if (at(p, ".") && tls_symbol(p, n, imported, "java.net.Proxy")) {
    p->https_used |= 1;
    return "$KProxy";
  }
  if (!at(p, ".") || !tls_symbol(p, n, imported, "javax.net.ssl.SSLContext")) {
    return NULL;
  }
  p->https_used |= 3;
  need(p, ".");
  need(p, "getInstance");
  Text context = fmt(p, "$KSSLContext.getInstance(%s)", arguments(p));
  Parser look = *p;
  if (take(&look, ".") && take(&look, "apply") && at(&look, "{")) {
    *p = look;
    Name *saved = p->locals;
    Text receiver = fmt(p, "$tls%u", p->serial++);
    static Text const members[] = {"init", "socketFactory", NULL};
    for (int i = 0; members[i]; i++) {
      bind_name(p, &p->locals, members[i]);
      p->locals->access = fmt(p, "%s.%s", receiver, members[i]);
    }
    Text work = named_lambda(p, 0, "apply");
    p->locals = saved;
    return fmt(p, "((%s:$KSSLContext)=>{(%s)(%s);return %s;})(%s)", receiver, work,
               receiver, receiver, context);
  }
  return context;
}

static const char kotlin_tls_support[] =
    "import {deviceKey as $tlsKey,executeDevice as $tlsExecute} from "
    "'ziran/http/text';\n"
    "import {digestSha256 as $tlsDigest} from 'ziran/crypto/sha256';\n"
    "class $KX509Certificate{publicKey:{encoded:number[]};\n"
    "constructor(key:number[]){this.publicKey={encoded:key};}}\n"
    "interface $KX509TrustManager{getAcceptedIssuers():any;\n"
    "checkClientTrusted(chain:$KX509Certificate[],auth:string):void;\n"
    "checkServerTrusted(chain:$KX509Certificate[],auth:string):void;}\n"
    "class $KSSLContext{socketFactory:$KX509TrustManager|null=null;\n"
    "static getInstance(name:string):$KSSLContext{if(name!=='TLS')throw "
    "{$exception:'NoSuchAlgorithmException',message:name};return new "
    "$KSSLContext();}\n"
    "init(keys:any,managers:$KX509TrustManager[]|null,random:any){\n"
    "if(keys!==null||random!==null||managers===null||managers.length!==1)throw "
    "{$exception:'IllegalArgumentException',message:'Unsupported TLS settings'};\n"
    "this.socketFactory=managers[0];}}\n"
    "function $kTlsExecute(c:any,request:any):any{\n"
    "const failed=(message:string)=>({$exception:'IOException',message});\n"
    "const at=c.url.indexOf('/',8);const origin=c.url.slice(0,at<0?c.url.length:at);\n"
    "if(!c.direct||c.hostnameVerifier===null)throw "
    "{$exception:'IllegalArgumentException',message:'Unsupported HTTPS connection "
    "settings'};\n"
    "const peer:any=$tlsKey({url:origin+'/',timeout:c.connectTimeout});\n"
    "if(peer.state!=='key')return peer;\n"
    "const spki:number[]=peer.spki;const leaf=new "
    "$KX509Certificate(spki.map((v:number)=>(v<<24)>>24));\n"
    "try{c.sslSocketFactory.checkServerTrusted([leaf],'UNKNOWN');}catch(e:any){if(e."
    "$exception===undefined)throw e;throw failed(e.message);}\n"
    "const host=c.host;if(!c.hostnameVerifier(host,null))throw failed('Hostname "
    "'+host+' not verified');\n"
    "const digest:any=$tlsDigest(spki);if(digest===undefined)throw "
    "failed('digest');\n"
    "const hex='0123456789abcdef';let pin='';for(const v of "
    "digest)pin+=hex.charAt(v>>4)+hex.charAt(v&15);\n"
    "return $tlsExecute({url:request.url,method:request.method,headers:request."
    "headers,body:request.body,maxBytes:request.maxBytes,spkiSha256:pin,\n"
    "timeout:Math.min(120000,c.connectTimeout+c.readTimeout)});}\n";

/* A connection without its own TLS socket factory uses the system's trust. */
static const char kotlin_system_tls[] =
    "function $kTlsExecute(c:any,request:any):any{throw "
    "{$exception:'IllegalArgumentException',message:'Unsupported HTTPS connection "
    "settings'};}\n";
