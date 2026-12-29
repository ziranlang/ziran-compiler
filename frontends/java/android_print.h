/* PrintAttributes geometry is independent of the printer service. The resource
 * IDs are from the selected platform, not labels resolved on the host. */
#include "android_media.h"

static const char print_attributes[] = "android.print.PrintAttributes";
static const char media_owner[] = "android.print.PrintAttributes.MediaSize";
static const char margins_owner[] = "android.print.PrintAttributes.Margins";
static const char resolution_owner[] = "android.print.PrintAttributes.Resolution";

enum { PRINT_PAPER = 1, PRINT_DPI = 2, PRINT_MARGINS = 4 };

static int print_geometry(const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strcmp(owner, media_owner)) {
    return PRINT_PAPER;
  }
  if (!strcmp(owner, resolution_owner)) {
    return PRINT_DPI;
  }
  return !strcmp(owner, margins_owner) ? PRINT_MARGINS : 0;
}

static void print_nested_types(Java *j, Name **types) {
  const char *owners[] = {media_owner, resolution_owner, margins_owner};
  for (size_t i = 0; i < sizeof owners / sizeof *owners; i++) {
    const char *name = owners[i] + sizeof print_attributes;
    if (!lookup(*types, name)) {
      declare(j, types, name, owners[i], 0);
    }
  }
}

static const char *print_geometry_type(Java *j, int kind) {
  j->print_geometry |= kind;
  if (kind == PRINT_MARGINS) {
    return "$PrintMargins";
  }
  j->throwables = 1;
  return kind == PRINT_PAPER ? "$PrintPaper" : "$PrintDpi";
}

static void print_geometry_constructor(Java *j, int kind, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  write_word(j, format(j, "new %s", print_geometry_type(j, kind)));
  if (argument_list(j, NULL) != 4) {
    error(j, "print geometry requires four arguments");
  }
}

static const char *print_geometry_member(Java *j, const char *owner, const char *name,
                                         Lexer look) {
  if (!strcmp(owner, margins_owner) && !strcmp(name, "NO_MARGINS")) {
    j->print_geometry |= PRINT_MARGINS;
    write_word(j, "$noMargins");
  } else if (!strcmp(owner, media_owner)) {
    size_t i = 0;
    while (i < sizeof android_media / sizeof *android_media &&
           strcmp(name, android_media[i].name)) {
      i++;
    }
    if (i == sizeof android_media / sizeof *android_media) {
      return NULL;
    }
    if (!lookup(j->paper_sizes, name)) {
      const char *type = print_geometry_type(j, PRINT_PAPER);
      declare(j, &j->paper_sizes, name,
              format(j, "new %s('%s','',%d,%d,%d)", type, android_media[i].id,
                     android_media[i].width, android_media[i].height,
                     android_media[i].resource),
              1);
    }
    write_word(j, format(j, "$paper_%s", name));
  } else {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  return owner;
}

static void emit_print_geometry(Java *j) {
  for (Name *n = j->paper_sizes; n; n = n->next) {
    wrap(j, 0, format(j, "const $paper_%s=%s;", n->name, n->type), "");
  }
  if (j->print_geometry & PRINT_PAPER) {
    wrap(j, 0,
         "class $PrintPaper {id:string;label:string;w:number;h:number;res:number;"
         "constructor(id:string|null,label:string|null,w:number,h:number,res:number=0){"
         "$printRequire(id!==null&&id.length>0,'id cannot be empty.');"
         "$printRequire(w>0,'widthMils cannot be less than or equal to zero.');"
         "$printRequire(h>0,'heightMils cannot be less than or equal to zero.');"
         "$printRequire(res!==0||(label!==null&&label.length>0),'label cannot be "
         "empty.');"
         "this.id=id as string;this.label=label as "
         "string;this.w=w;this.h=h;this.res=res;}"
         "getId(){return this.id;}getWidthMils(){return this.w;}getHeightMils(){return "
         "this.h;}"
         "isPortrait(){return this.h>=this.w;}"
         "asPortrait():$PrintPaper{return this.isPortrait()?this:new "
         "$PrintPaper(this.id,this.label,this.h,this.w,this.res);}"
         "asLandscape():$PrintPaper{return this.isPortrait()?new "
         "$PrintPaper(this.id,this.label,this.h,this.w,this.res):this;}"
         "hashCode(){return (961+31*this.w+this.h)|0;}"
         "equals(o:any):boolean{return o instanceof "
         "$PrintPaper&&o.w===this.w&&o.h===this.h;}"
         "toString(){return 'MediaSize{id: '+this.id+', label: "
         "'+(this.res===0?this.label:'null')+"
         "', packageName: '+(this.res===0?'null':'android')+', heightMils: '+this.h+', "
         "widthMils: '+this.w+"
         "', labelResId: '+this.res+'}';}}",
         "");
  }
  if (j->print_geometry & PRINT_DPI) {
    wrap(j, 0,
         "class $PrintDpi {id:string;label:string;x:number;y:number;"
         "constructor(id:string|null,label:string|null,x:number,y:number){"
         "$printRequire(id!==null&&id.length>0,'id cannot be empty.');"
         "$printRequire(label!==null&&label.length>0,'label cannot be empty.');"
         "$printRequire(x>0,'horizontalDpi cannot be less than or equal to zero.');"
         "$printRequire(y>0,'verticalDpi cannot be less than or equal to zero.');"
         "this.id=id as string;this.label=label as string;this.x=x;this.y=y;}"
         "getId(){return this.id;}getLabel(){return this.label;}"
         "getHorizontalDpi(){return this.x;}getVerticalDpi(){return this.y;}"
         "hashCode(){return (961+31*this.x+this.y)|0;}"
         "equals(o:any):boolean{return o instanceof "
         "$PrintDpi&&o.x===this.x&&o.y===this.y;}"
         "toString(){return 'Resolution{id: '+this.id+', label: '+this.label+', "
         "horizontalDpi: '+this.x+"
         "', verticalDpi: '+this.y+'}';}}",
         "");
  }
  if (j->print_geometry & (PRINT_PAPER | PRINT_DPI)) {
    wrap(j, 0,
         "function $printRequire(ok:boolean,message:string){if(!ok)throw new "
         "$JavaThrowable('java.lang.IllegalArgumentException',message,null);}",
         "");
  }
  if (j->print_geometry & PRINT_MARGINS) {
    wrap(j, 0,
         "class $PrintMargins {l:number;t:number;r:number;b:number;"
         "constructor(l:number,t:number,r:number,b:number){this.l=l;this.t=t;this.r=r;"
         "this.b=b;}"
         "getLeftMils(){return this.l;}getTopMils(){return this.t;}"
         "getRightMils(){return this.r;}getBottomMils(){return this.b;}"
         "hashCode(){return ((((31+this.b)*31+this.l)*31+this.r)*31+this.t)|0;}"
         "equals(o:any):boolean{return o instanceof "
         "$PrintMargins&&o.l===this.l&&o.t===this.t&&o.r===this.r&&o.b===this.b;}"
         "toString(){return 'Margins{leftMils: '+this.l+', topMils: '+this.t+', "
         "rightMils: '+this.r+', bottomMils: '+this.b+'}';}}"
         "const $noMargins=new $PrintMargins(0,0,0,0);",
         "");
  }
}
