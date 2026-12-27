#include "../java/parser.h"

/* $JavaURI splits the components and checks escapes, scheme and port. Its
 * registry authority parser also accepts hosts that the JDK server parser
 * rejects. Keep these extra checks local to the Kotlin binding. */
static const char kotlin_uri_checks[] =
    "function $uriIPv4(s:string):boolean{"
    "let dots=0;let value=-1;for(let i=0;i<s.length;i++){"
    "const c=s.charCodeAt(i);if(c===46){if(value<0)return false;dots++;value=-1;}"
    "else{if(c<48||c>57)return false;value=(value<0?0:value*10)+c-48;"
    "if(value>255)return false;}}return dots===3&&value>=0;}"

    /* Count 16-bit groups. A compressed run must replace at least one group,
     * and an IPv4 tail occupies exactly two. */
    "function $uriIPv6(s:string):boolean{"
    "let i=0;let groups=0;let compressed=false;"
    "if(s.startsWith('::')){compressed=true;i=2;}"
    "while(i<s.length){const start=i;while(i<s.length&&s.charAt(i)!==':'){"
    "if(s.charAt(i)==='.'){if(!$uriIPv4(s.substring(start)))return false;"
    "groups+=2;return compressed?groups<8:groups===8;}"
    "if('0123456789abcdefABCDEF'.indexOf(s.charAt(i))<0)return false;i++;}"
    "if(i===start||i-start>4)return false;groups++;if(i===s.length)break;"
    "i++;if(i===s.length)return false;if(s.charAt(i)===':'){"
    "if(compressed)return false;compressed=true;i++;}}"
    "return compressed?groups<8:groups===8;}"

    /* The shared parser already checked ASCII letters, digits, dots and
     * hyphens. A final dot is legal on a hostname, not on an IPv4 literal. */
    "function $uriDNS(s:string):boolean{if($uriIPv4(s))return true;"
    "let start=0;for(let i=0;i<s.length;i++){if(s.charAt(i)==='.'){"
    "if(i===start||s.charAt(i-1)==='-')return false;"
    "if(i+1<s.length)start=i+1;}else if(i===start&&s.charAt(i)==='-')return false;}"
    "const c=s.charCodeAt(start);return start===0||c>=65&&c<=90||c>=97&&c<=122;}"

    /* In a bracketed literal '%' starts a scope ID, not a percent escape.
     * Mask only that delimiter during Java parsing and restore raw fields
     * from the original string using unchanged component lengths. */
    "function $uriScopedInput(s:string):string{const open=s.indexOf('[');"
    "if(open<0)return s;const slash=s.indexOf('/');"
    "if(slash<0||slash>open||s.charAt(slash+1)!=='/'||"
    "(slash!==0&&s.charAt(slash-1)!==':'))return s;"
    "for(let i=0;i<open;i++){const c=s.charAt(i);"
    "if(c==='?'||c==='#'||(c==='/'&&i>slash+1))return s;}"
    "const end=s.indexOf(']',open);const mark=s.indexOf('%',open);"
    "if(mark<0||mark>=end)return s;"
    "if(!$uriIPv6(s.substring(open+1,mark))||mark+1===end)throw new "
    "Error('URISyntaxException');"
    "for(let i=mark+1;i<end;i++){const c=s.charCodeAt(i);"
    "if(!(c>=48&&c<=57||c>=65&&c<=90||c>=97&&c<=122||c===95||c===46))"
    "throw new Error('URISyntaxException');}"
    "return s.substring(0,mark)+'0'+s.substring(mark+1);}"

    "function $uriCheck(u:$JavaURI,text:string):void{"
    "for(let i=0;i<text.length;i++){const c=text.charCodeAt(i);"
    "if(c>=127&&c<=159)throw new Error('URISyntaxException');}"
    "if(u.path!==null&&(u.path.indexOf('[')>=0||u.path.indexOf(']')>=0))"
    "throw new Error('URISyntaxException');"
    "if(u.auth===null)return;"
    "if(u.auth.indexOf('[')>=0||u.auth.indexOf(']')>=0){"
    "if(u.host===null||!u.host.startsWith('[')||u.host.indexOf(']')!==u.host.length-1||"
    "(u.user!==null&&(u.user.indexOf('[')>=0||u.user.indexOf(']')>=0)))"
    "throw new Error('URISyntaxException');"
    "if(u.text!==text){const pos=u.scheme===null?0:u.scheme.length+1;"
    "u.text=text;u.ssp=text.substring(pos,pos+u.ssp.length);"
    "u.auth=u.ssp.substring(2,2+u.auth.length);const offset=u.auth.indexOf('@')+1;"
    "u.host=u.auth.substring(offset,offset+u.host.length);}"
    "const zone=u.host.indexOf('%');"
    "if(!$uriIPv6(u.host.substring(1,zone<0?u.host.length-1:zone)))"
    "throw new Error('URISyntaxException');}"
    "else if(u.host!==null&&!$uriDNS(u.host)){u.host=null;u.user=null;u.port=-1;}}";

/* Kotlin's synthetic properties use Java accessors, including the distinction
 * between raw and percent-decoded components. Parsing remains in java.net. */
static Text uri_support(Parser *p) {
  Text result = "";
  for (const char *const *part = java_network_sources(); *part; part++) {
    result = fmt(p, "%s%s\n", result, *part);
  }
  return fmt(
      p,
      "%s%sclass $KotlinURI extends $JavaURI{"
      "constructor(text:string){super($uriScopedInput(text));$uriCheck(this,text);}"
      "get rawAuthority():any{return this.getRawAuthority();}"
      "get authority():any{return this.getAuthority();}"
      "get userInfo():any{return this.getUserInfo();}"
      "get rawUserInfo():any{return this.getRawUserInfo();}"
      "get fragment():any{return this.getFragment();}"
      "get rawFragment():any{return this.getRawFragment();}"
      "get rawPath():any{return this.getRawPath();}"
      "get rawQuery():any{return this.getRawQuery();}"
      "parseServerAuthority():$KotlinURI{try{super.parseServerAuthority();}"
      "catch(error:any){throw $uriException(error);}return this;}"
      "}\n"
      "function "
      "$uriException(error:any):any{if(error.message==='IllegalArgumentException'||"
      "error.message==='URISyntaxException')return {$exception:'URISyntaxException',"
      "message:'URISyntaxException'};return error;}"
      "function $newURI(text:string):$KotlinURI{try{return new $KotlinURI(text);}"
      "catch(error:any){throw $uriException(error);}}\n",
      result, kotlin_uri_checks);
}
