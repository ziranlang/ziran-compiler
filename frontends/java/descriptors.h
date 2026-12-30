/* Immutable JDK objects are interned by their canonical field. Aliases share
 * one allocation. Only objects and classes referenced by this unit are emitted. */
typedef struct {
  const char *field, *identity, *kind, *arguments;
} JdkDescriptor;

#include "jdk_descriptors.h"
#include "locale_methods.h"

static const char *class_object(Java *j, const char *name);
static const char *ipp_name(Java *j, const char *kind);

#include "android_camera_keys.h"

static const char *descriptor_class(Java *j, const char *kind) {
  if (!strcmp(kind, "CameraKey")) {
    return "owner:string;name:string;constructor(owner:string,name:string){this.owner="
           "owner;this.name=name;}"
           "getName():string{return this.name;}"
           "toString():string{return this.owner+'.Key('+this.name+')';}";
  }
  if (!strcmp(kind, "IcuBlock")) {
    return "n:string;id:number;constructor(n:string,id:number){this.n=n;this.id=id;}"
           "toString():string{return this.n;}getID():number{return this.id;}"
           "equals(v:unknown):boolean{return this===v;}";
  }
  if (!strcmp(kind, "Block") || !strcmp(kind, "Label") || !strcmp(kind, "Attribute")) {
    return "n:string; constructor(n:string){this.n=n;} toString():string{return "
           "this.n;} equals(v:unknown):boolean{return this===v;}";
  }
  if (!strcmp(kind, "Accessible")) {
    return "k:string;base:string;en:string;fr:string;constructor(k:string,b:string,e:"
           "string,f:string){this.k=k;this.base=b;this.en=e;this.fr=f;}toDisplayString("
           "locale:any):string{const "
           "l=locale.getLanguage();if(l!=='en'&&l!=='fr'&&l!=='')throw new "
           "Error('Unsupported locale');const "
           "value=l==='en'?this.en:l==='fr'?this.fr:this.base;return "
           "value||this.base||this.k;}";
  }
  if (!strcmp(kind, "SystemColor")) {
    return "i:number;constructor(i:number){this.i=i;}toString():string{return "
           "'java.awt.SystemColor[i='+this.i+']';}";
  }
  if (!strcmp(kind, "DigestName")) {
    return "n:string;constructor(n:string){this.n=n;}getDigestAlgorithm():string{"
           "return this.n;}";
  }
  if (!strcmp(kind, "BoxInt") || !strcmp(kind, "BoxFloat")) {
    j->numeric |= 3;
    return "v:number;constructor(v:number){this.v=v;}intValue():number{return "
           "$javaI32(this.v);}floatValue():number{return "
           "$javaF32(this.v);}doubleValue():number{return "
           "this.v;}";
  }
  if (!strcmp(kind, "BoxBoolean")) {
    return "v:boolean;constructor(v:boolean){this.v=v;}booleanValue():boolean{return "
           "this.v;}toString():string{return String(this.v);}";
  }
  if (!strcmp(kind, "TextKey")) {
    return "c:string;n:string;constructor(c:string,n:string){this.c=c;this.n=n;} "
           "getCalendarField():number{return 'era|year|month|week of year|week of "
           "month|day of month|day of year|day of week|day of week in month|am "
           "pm|hour|hour of day|minute|second|millisecond'.split('|').indexOf(this.n);}"
           "toString():string{return this.c+'('+this.n+')';}";
  }
  if (!strcmp(kind, "Tag")) {
    return "n:string;b:boolean;f:boolean;constructor(n:string,b:boolean,f:boolean){"
           "this.n=n;this.b=b;this.f=f;} toString():string{return "
           "this.n;}isBlock():boolean{return this.b;}breaksFlow():boolean{return "
           "this.f;}isPreformatted():boolean{return "
           "this.n==='pre'||this.n==='textarea';}";
  }
  if (!strcmp(kind, "CSS")) {
    return "n:string;i:boolean;d:string|null;constructor(n:string,i:boolean,d:string|"
           "null){this.n=n;this.i=i;this.d=d;}toString():string{return "
           "this.n;}isInherited():boolean{return "
           "this.i;}getDefaultValue():string|null{return this.d;}";
  }
  if (!strcmp(kind, "Region")) {
    return "n:string;s:boolean;constructor(n:string,s:boolean){this.n=n;this.s=s;}"
           "getName():string{return this.n;}toString():string{return "
           "this.n;}isSubregion():boolean{return this.s;}";
  }
  if (!strcmp(kind, "Operator")) {
    return "symbol:string;op:string;flags:number;constructor(s:string,o:string,f:"
           "number){this.symbol=s;this.op=o;this.flags=f;} name():string{return "
           "this.symbol;} operatorName():string{return this.op;}arity():number{return "
           "this.flags&3;}isAssociative():boolean{return "
           "(this.flags&4)!==0;}isBoolean():boolean{return (this.flags&16)!==0;}";
  }
  if (!strcmp(kind, "Page")) {
    return "v:number;n:string;constructor(v:number,n:string){this.v=v;this.n=n;}"
           "hashCode():number{return this.v;}toString():string{return this.n;}";
  }
  if (!strcmp(kind, "PrintEnum")) {
    return "v:number;cat:any;n:string;constructor(v:number,c:any,n:string){this.v=v;"
           "this.cat=c;this.n=n;}getName():string{return "
           "this.n;}getCategory():any{return this.cat;}equals(o:any):boolean{return "
           "this===o;}getValue():number{return "
           "this.v;}hashCode():number{return this.v;}clone():$jdkPrintEnum{return "
           "this;}";
  }
  if (!strcmp(kind, "PrintSize")) {
    j->numeric |= 1;
    return "x:number;y:number;constructor(x:number,y:number){this.x=x;this.y=y;}"
           "convert(v:number,u:number):number{if(u<1)throw new "
           "Error('IllegalArgumentException');return "
           "$javaF32($javaF32(v)/$javaF32(u));}getX(u:number):number{return "
           "this.convert(this.x,u);}getY(u:number):number{return "
           "this.convert(this.y,u);}";
  }
  if (!strcmp(kind, "Color")) {
    return "rgb:number;constructor(rgb:number){this.rgb=rgb;}getRGB():number{return "
           "this.rgb;}getRed():number{return "
           "(this.rgb>>16)&255;}getGreen():number{return "
           "(this.rgb>>8)&255;}getBlue():number{return "
           "this.rgb&255;}getAlpha():number{return "
           "(this.rgb>>24)&255;}getTransparency():number{const "
           "a=this.getAlpha();return a===255?1:a===0?2:3;}hashCode():number{return "
           "this.rgb;}equals(c:unknown):boolean{return c instanceof $jdkColor && "
           "c.rgb===this.rgb;}toString():string{return "
           "'java.awt.Color[r='+this.getRed()+',g='+this.getGreen()+',b='+this.getBlue("
           ")+']';}";
  }
  if (!strcmp(kind, "Composite")) {
    return "rule:number;alpha:number;constructor(r:number,a:number){this.rule=r;this."
           "alpha=a;}getRule():number{return this.rule;}getAlpha():number{return "
           "this.alpha;}";
  }
  if (!strcmp(kind, "Flavor")) {
    return "c:string;t:string;s:string;constructor(c:string,t:string,s:string){this.c="
           "c;this.t=t;this.s=s;}getRepresentationClassName():string{return "
           "this.c;}getMediaType():string{return "
           "this.t;}getMediaSubtype():string{return this.s;}";
  }
  if (!strcmp(kind, "Locale")) {
    if (j->locales) {
      return locale_methods;
    }
    return "l:string;c:string;constructor(l:string,c:string){this.l=l;this.c=c;}"
           "stringHash(s:string):number{let h=0;for(let "
           "i=0;i<s.length;i++)h=(31*h+s.charCodeAt(i))|0;return h;}"
           "hashCode():number{return "
           "(29791*this.stringHash(this.l)+31*this.stringHash(this.c))|0;}"
           "getLanguage():string{return this.l;}getCountry():string{return "
           "this.c;}toString():string{return "
           "this.l+(this.c?'_'+this.c:'');}toLanguageTag():string{return "
           "(this.l||'und')+(this.c?'-'+this.c:'');}";
  }
  if (!strcmp(kind, "ClassDesc")) {
    return "d:string;constructor(d:string){this.d=d;}descriptorString():string{return "
           "this.d;}isPrimitive():boolean{return "
           "this.d.length===1;}isArray():boolean{return "
           "this.d.startsWith('[');}isClassOrInterface():boolean{return "
           "this.d.startsWith('L');}";
  }
  if (!strcmp(kind, "Level")) {
    return "n:string;v:number;constructor(n:string,v:number){this.n=n;this.v=v;}"
           "getName():string{return this.n;}intValue():number{return this.v;}"
           "getLocalizedName():string{return this.n;}"
           "getResourceBundleName():any{return "
           "this.n===String(this.v)?null:'sun.util.logging.resources.logging';}"
           "equals(v:any):boolean{return v instanceof $jdkLevel&&this.v===v.v;}"
           "hashCode():number{return this.v;}toString():string{return this.n;}";
  }
  if (!strcmp(kind, "SocketOption")) {
    return "n:string;constructor(n:string){this.n=n;}name():string{return "
           "this.n;}toString():string{return this.n;}";
  }
  if (!strcmp(kind, "SimpleType")) {
    return "c:string;t:string;d:string;constructor(c:string,t:string,d:string){this.c="
           "c;this.t=t;this.d=d;}getClassName():string{return "
           "this.c;}getTypeName():string{return this.t;}getDescription():string{return "
           "this.d;}isArray():boolean{return this.c.startsWith('[');}"
           "equals(v:any):boolean{return this===v;}readResolve():any{return this;}"
           "hashCode():number{let h=0;for(let "
           "i=0;i<this.c.length;i++)h=(31*h+this.c.charCodeAt(i))|0;return h;}"
           "toString():string{return "
           "'javax.management.openmbean.SimpleType(name='+this.c+')';}"
           "isValue(v:any):boolean{if(v===null)return "
           "false;if(this.c==='java.lang.String')return typeof "
           "v==='string';if(this.c==='java.lang.Boolean')return typeof "
           "v==='boolean';if(this.c==='java.lang.Character')return typeof "
           "v==='string'&&v.length===1;if(this.c==='java.lang.Void')return "
           "false;if(this.c==='javax.management.ObjectName')return typeof "
           "v==='object'&&typeof "
           "v.getCanonicalName==='function';if(this.c==='java.util.Date')return v "
           "&&typeof v.getTime==='function';return typeof v==='number';}";
  }
  if (!strcmp(kind, "QName")) {
    return "u:string;l:string;p:string;constructor(u:string,l:string,p:string){this.u="
           "u;this.l=l;this.p=p;}getNamespaceURI():string{return "
           "this.u;}getLocalPart():string{return this.l;}getPrefix():string{return "
           "this.p;}toString():string{return this.u?'{'+this.u+'}'+this.l:this.l;}";
  }
  error(j, "unknown JDK descriptor family");
  return NULL;
}

/* Android 17 includes newer Unicode blocks than the JDK 21 descriptor table.
 * ICU has a separate object family. Its public *_ID constants supply the IDs,
 * but equal IDs need not imply identical objects (the two Cyrillic names). */
static Name *android_block(Java *j, const char *key) {
  static const char icu[] = "android.icu.lang.UCharacter.UnicodeBlock.";
  static const char java[] = "java.lang.Character.UnicodeBlock.";
  const char *name, *id = NULL;
  if (!strncmp(key, icu, sizeof icu - 1)) {
    name = key + sizeof icu - 1;
    if (!strcmp(name, "PRIVATE_USE")) {
      name = "PRIVATE_USE_AREA";
      key = "android.icu.lang.UCharacter.UnicodeBlock.PRIVATE_USE_AREA";
    }
    id = !strcmp(name, "NO_BLOCK")
             ? "0"
             : java_sdk_constant(
                   j->l.source->arena, j->frontend->compiler_root,
                   format(j, "android.icu.lang.UCharacter.UnicodeBlock#%s_ID", name));
    if (!id) {
      return NULL;
    }
  } else if (!strncmp(key, java, sizeof java - 1) && java_profile() != JAVA_JDK) {
    static const char *const added[] = {"CJK_UNIFIED_IDEOGRAPHS_EXTENSION_I",
                                        "EGYPTIAN_HIEROGLYPHS_EXTENDED_A",
                                        "GARAY",
                                        "GURUNG_KHEMA",
                                        "KIRAT_RAI",
                                        "MYANMAR_EXTENDED_C",
                                        "OL_ONAL",
                                        "SUNUWAR",
                                        "SYMBOLS_FOR_LEGACY_COMPUTING_SUPPLEMENT",
                                        "TODHRI",
                                        "TULU_TIGALARI",
                                        NULL};
    name = key + sizeof java - 1;
    size_t i = 0;
    while (added[i] && strcmp(name, added[i])) {
      i++;
    }
    if (!added[i]) {
      return NULL;
    }
  } else {
    return NULL;
  }
  Name *item = lookup(j->sdk_objects, key);
  if (!item) {
    declare(j, &j->sdk_objects, key, format(j, "$jdkObject%u", ++j->serial), 1);
    item = j->sdk_objects;
    item->base = id ? "IcuBlock" : "Block";
    item->parameter = id ? format(j, "'%s',%s", name, id) : format(j, "'%s'", name);
  }
  return item;
}

static Name *sdk_descriptor(Java *j, const char *key) {
  size_t lo = 0, hi = sizeof jdk_descriptors / sizeof *jdk_descriptors;
  const JdkDescriptor *table = jdk_descriptors;
  static const char camera[] = "android.hardware.camera2.";
  if (java_profile() != JAVA_JDK && !strncmp(key, camera, sizeof camera - 1)) {
    table = android_camera_keys;
    hi = sizeof android_camera_keys / sizeof *android_camera_keys;
  }
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    const JdkDescriptor *row = &table[mid];
    int order = strcmp(key, row->field);
    if (order < 0) {
      hi = mid;
    } else if (order > 0) {
      lo = mid + 1;
    } else {
      Name *item = lookup(j->sdk_objects, row->identity);
      if (!item) {
        declare(j, &j->sdk_objects, row->identity,
                format(j, "$jdkObject%u", ++j->serial), 1);
        item = j->sdk_objects;
        item->base = row->kind;
        item->parameter = row->arguments;
        if (!strcmp(row->kind, "PrintEnum")) {
          const char *category =
              source_text(j->l.source->arena, key, strrchr(key, '.') - key);
          if (!strncmp(category, "javax.print.attribute.standard.Media", 36)) {
            category = "javax.print.attribute.standard.Media";
          }
          item->parameter =
              format(j, "%s,%s,'%s'", row->arguments, class_object(j, category),
                     ipp_name(j, strrchr(category, '.') + 1));
        }
      }
      return item;
    }
  }
  return android_block(j, key);
}

static void emit_descriptors(Java *j) {
  if (!j->sdk_objects) {
    return;
  }
  Name *classes = NULL;
  Java out = {.l = j->l};
  for (Name *item = j->sdk_objects; item; item = item->next) {
    if (!lookup(classes, item->base)) {
      declare(j, &classes, item->base, NULL, 1);
      write_word(&out, format(j, "class $jdk%s { %s }", item->base,
                              descriptor_class(j, item->base)));
    }
    write_word(&out, format(j, "const %s = new $jdk%s(%s);", item->type, item->base,
                            item->parameter));
  }
  wrap(j, 0, out.buffer, "");
}
