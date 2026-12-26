/* Locale fields and factories share descriptor types and canonical constants. */
#include "locale_data.h"

static const char *locale_type(const char *owner) {
  if (!strcmp(owner, "java.util.Locale")) {
    return "$jdkLocale";
  }
  if (!strcmp(owner, "java.util.Currency")) {
    return "$Currency";
  }
  if (!strcmp(owner, "java.util.Locale.Builder")) {
    return "$LocaleBuilder";
  }
  if (!strcmp(owner, "java.util.Locale.LanguageRange")) {
    return "$LanguageRange";
  }
  return NULL;
}

static const char *locale_call(Java *j) {
  if (j->l.token.kind != TOK_NAME || (strcmp(j->l.token.text, "java") &&
                                      !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  Lexer look;
  const char *owner = "java.util.Locale";
  const char *name = sdk_call(j, owner, &look);
  if (!name) {
    owner = "java.util.Currency";
    name = sdk_call(j, owner, &look);
    if (!name || strcmp(name, "getInstance")) {
      return NULL;
    }
  } else if (strcmp(name, "of") && strcmp(name, "forLanguageTag") &&
             strcmp(name, "getISOCountries") && strcmp(name, "getISOLanguages") &&
             strcmp(name, "getDefault") && strcmp(name, "setDefault")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->locales = 1;
  write_word(j, format(j, "$locales.%s", name));
  arguments(j);
  return owner;
}

static const char locale_support[] =
    "let $defaultLocale:any=null; "
    "function $labelIndex(loc:any):number{const "
    "lang=loc===null?$locales.getDefault().getLanguage():loc.getLanguage();if(lang==='"
    "en'||lang==='')return 3;if(lang==='fr')return 4;if(lang==='de')return 5;throw new "
    "Error('Unsupported display language');} "
    "function $labelRow(kind:string,code:string):string[]{const "
    "prefix=kind+'|'+code+'|';for(let i=0;i<$localeRows.length;i++){const "
    "r=$localeRows[i];if(r.startsWith(prefix))return r.split('|');}throw new "
    "Error(kind==='c'?'IllegalArgumentException':'MissingResourceException');} "
    "class $Currency { "
    "row:string[];constructor(r:string[]){this.row=r;} "
    "getCurrencyCode(){return this.row[1];}getNumericCode(){return "
    "Number(this.row[2]);}getNumericCodeAsString(){return "
    "this.row[2];}getDefaultFractionDigits(){return "
    "Number(this.row[6]);}getDisplayName(loc:any=null){return "
    "this.row[$labelIndex(loc)];}getSymbol(loc:any=null){return "
    "this.row[4+$labelIndex(loc)];}toString(){return this.getCurrencyCode();}} "
    "class $LocaleFactory { "
    "cache=new Map<string,any>();money=new Map<string,any>(); "
    "of(l:string,c:string='',v:string=''):any{const k=new "
    "$jdkLocale(l,c,v),s=k.toString();if(!this.cache.has(s))this.cache.set(s,k);return "
    "this.cache.get(s);} "
    "getInstance(arg:any):any{if(arg===null)throw new "
    "Error('NullPointerException');const s=typeof "
    "arg==='string'?arg:$labelRow('r',arg.getCountry())[6];if(!s&&typeof "
    "arg!=='string')return null;if(!this.money.has(s))this.money.set(s,new "
    "$Currency($labelRow('c',s)));return this.money.get(s);} "
    "getDefault():any{if($defaultLocale===null)$defaultLocale=this.of('en','US');"
    "return $defaultLocale;}setDefault(l:any){if(l===null)throw new "
    "Error('NullPointerException');$defaultLocale=l;} "
    "getISOCountries(){return this.codes('r');}getISOLanguages(){return "
    "this.codes('l');}codes(kind:string){const a:string[]=[];for(let "
    "i=0;i<$localeRows.length;i++)if($localeRows[i].startsWith(kind+'|'))a.push($"
    "localeRows[i].split('|')[1]);return a;} "
    "forLanguageTag(tag:string){if(tag===null)throw new "
    "Error('NullPointerException');const parts=tag.split('-');const "
    "lang=parts[0].toLowerCase();if(lang.length<2||lang.length>8)return new "
    "$jdkLocale('');let "
    "i=1,script='',country='',variant='',ext='';if(i<parts.length&&parts[i].length===4)"
    "script=parts[i++];if(i<parts.length&&(parts[i].length===2||(parts[i].length===3&&"
    "Number(parts[i])>=0)))country=parts[i++];while(i<parts.length&&parts[i].length>=4)"
    "variant+=(variant?'_':'')+parts[i++];if(i+1<parts.length&&parts[i].length===1)ext="
    "parts.slice(i).join('-');return new "
    "$jdkLocale(lang==='und'?'':lang,country,variant,script,ext);}} "
    "const $locales=new $LocaleFactory(); "
    "class $LocaleBuilder { "
    "value=new $jdkLocale(''); "
    "setLocale(l:any){this.value=l.clone();return "
    "this;}setLanguageTag(s:string){return "
    "this.setLocale($locales.forLanguageTag(s));} "
    "setLanguage(s:any){this.value.l=s===null?'':s.toLowerCase();return "
    "this;}setRegion(s:any){this.value.c=s===null?'':s.toUpperCase();return "
    "this;}setScript(s:any){this.value.script=s===null?'':s;return "
    "this;}setVariant(s:any){this.value.v=s===null?'':s.split('-').join('_');return "
    "this;} "
    "clear(){this.value=new $jdkLocale('');return "
    "this;}clearExtensions(){this.value.ext='';return this;}build(){return "
    "this.value.clone();} "
    "setExtension(k:number,v:any){const key=String.fromCharCode(k).toLowerCase();const "
    "a=this.value.ext.split('-');let keep=false;const b:string[]=[];for(let "
    "i=0;i<a.length;i++){if(a[i].length===1)keep=a[i]!==key;if(keep)b.push(a[i]);}if(v!"
    "==null&&v.length)b.push(key,v.toLowerCase().split('_').join('-'));this.value.ext="
    "b.join('-');return this;} "
    "setUnicodeLocaleKeyword(k:string,v:any){const "
    "a=(this.value.getExtension(117)||'').split('-');let keep=true;const "
    "b:string[]=[];for(let "
    "i=0;i<a.length;i++){if(a[i].length===2)keep=a[i]!==k;if(keep&&a[i])b.push(a[i]);}"
    "if(v!==null){b.push(k);if(v.length)b.push(v);}return "
    "this.setExtension(117,b.join('-'));}} "
    "class $LanguageRange { "
    "r:string;w:number;constructor(r:string,w:number=1){if(w<0||w>1||!r.length)throw "
    "new Error('IllegalArgumentException');this.r=r.toLowerCase();this.w=w;} "
    "getRange(){return this.r;}getWeight(){return this.w;}equals(o:any){return o "
    "instanceof $LanguageRange&&this.r===o.r&&this.w===o.w;}toString(){return "
    "this.r+(this.w===1?'':';q='+String(this.w));}} ";
