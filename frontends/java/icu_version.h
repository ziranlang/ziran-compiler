/* VersionInfo is an immutable Android SDK value. Route constants and all five
 * factory overloads through the same per-image intern table. */
#include "android_versions.h"

static const char icu_version_owner[] = "android.icu.util.VersionInfo";
static const char icu_version_support[] =
    "class $IcuVersion {v:number;constructor(v:number){this.v=v;}"
    "getMajor(){return this.v>>>24;}getMinor(){return (this.v>>>16)&255;}"
    "getMilli(){return (this.v>>>8)&255;}getMicro(){return this.v&255;}"
    "hashCode(){return this.v;}equals(other:unknown){return this===other;}"
    "compareTo(other:$IcuVersion){if(other===null)throw new "
    "Error('NullPointerException');"
    "const d=(this.v>>>1)-(other.v>>>1);return d!==0?d:(this.v&1)-(other.v&1);}"
    "toString(){return "
    "this.getMajor()+'.'+this.getMinor()+'.'+this.getMilli()+'.'+this.getMicro();}}"
    "const $icuCache=new Map<number,$IcuVersion>();"
    "function $icuVersion(a:any,b:number=0,c:number=0,d:number=0):$IcuVersion {"
    "if(a===null)throw new Error('NullPointerException');"
    "if(typeof a==='string'){const parts=[0,0,0,0];let pos=0;"
    "for(let i=0;i<a.length;i++){if(pos===4)throw new "
    "Error('IllegalArgumentException');"
    "const ch=a.charCodeAt(i);if(ch===46){pos++;continue;}"
    "if(ch<48||ch>57)throw new Error('IllegalArgumentException');"
    "parts[pos]=(parts[pos]*10+ch-48)|0;}"
    "a=parts[0];b=parts[1];c=parts[2];d=parts[3];}"
    "if(a<0||a>255||b<0||b>255||c<0||c>255||d<0||d>255)throw new "
    "Error('IllegalArgumentException');"
    "const key=(a<<24)|(b<<16)|(c<<8)|d;const found=$icuCache.get(key);"
    "if(found!==undefined)return found;const value=new $IcuVersion(key);"
    "$icuCache.set(key,value);return value;}";

static const char *icu_version_member(Java *j, const char *name, Lexer look) {
  const char *args = NULL;
  int factory = !strcmp(name, "getInstance") && token_is(&look, "(");
  if (!factory) {
    for (size_t i = 0; i < sizeof android_versions / sizeof *android_versions; i++) {
      if (!strcmp(name, android_versions[i].name)) {
        args = android_versions[i].components;
        break;
      }
    }
    if (!args) {
      return NULL;
    }
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->icu_versions = 1;
  if (factory) {
    write_word(j, "$icuVersion");
    int count = argument_list(j, NULL);
    if (count < 1 || count > 4) {
      error(j, "VersionInfo.getInstance requires one to four arguments");
    }
  } else {
    write_word(j, format(j, "$icuVersion(%s)", args));
  }
  return icu_version_owner;
}
