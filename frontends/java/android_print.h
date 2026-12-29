/* PrintAttributes geometry is independent of the printer service. The resource
 * IDs are from the selected platform, not labels resolved on the host. */
#include "android_media.h"

static const char print_attributes[] = "android.print.PrintAttributes";
static const char print_document[] = "android.print.PrintDocumentInfo";
static const char page_range[] = "android.print.PageRange";
static const char media_owner[] = "android.print.PrintAttributes.MediaSize";
static const char margins_owner[] = "android.print.PrintAttributes.Margins";
static const char resolution_owner[] = "android.print.PrintAttributes.Resolution";

enum {
  PRINT_PAPER = 1,
  PRINT_DPI = 2,
  PRINT_MARGINS = 4,
  PRINT_ATTRIBUTES = 8,
  PRINT_BUILDER = 16,
  PRINT_DOCUMENT = 32,
  PRINT_DOCUMENT_BUILDER = 64,
  PRINT_RANGE = 128
};

static const struct {
  const char *owner;
  int kind;
} print_types[] = {{media_owner, PRINT_PAPER},
                   {resolution_owner, PRINT_DPI},
                   {margins_owner, PRINT_MARGINS},
                   {print_attributes, PRINT_ATTRIBUTES},
                   {"android.print.PrintAttributes.Builder", PRINT_BUILDER},
                   {print_document, PRINT_DOCUMENT},
                   {"android.print.PrintDocumentInfo.Builder", PRINT_DOCUMENT_BUILDER},
                   {page_range, PRINT_RANGE}};

static int print_geometry(const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return 0;
  }
  for (size_t i = 0; i < sizeof print_types / sizeof *print_types; i++) {
    if (!strcmp(owner, print_types[i].owner)) {
      return print_types[i].kind;
    }
  }
  return 0;
}

/* Bind the two Builder types only under their own enclosing classes. */
static void print_nested_types(Java *j, Name **types, const char *owner) {
  size_t length = strlen(owner);
  for (size_t i = 0; i < sizeof print_types / sizeof *print_types; i++) {
    const char *type = print_types[i].owner;
    if (strncmp(type, owner, length) || type[length] != '.') {
      continue;
    }
    const char *name = type + length + 1;
    if (!strchr(name, '.') && !lookup(*types, name)) {
      declare(j, types, name, type, 0);
      if (!strcmp(owner, "android.print")) {
        print_nested_types(j, &(*types)->nested, type);
      }
    }
  }
}

static const char *print_geometry_type(Java *j, int kind) {
  j->print_geometry |= kind;
  if (kind == PRINT_MARGINS) {
    return "$PrintMargins";
  }
  j->throwables = 1;
  if (kind == PRINT_RANGE) {
    return "$PageRange";
  }
  if (kind == PRINT_DOCUMENT || kind == PRINT_DOCUMENT_BUILDER) {
    j->objects = 1;
    j->print_geometry |= PRINT_DOCUMENT;
    return kind == PRINT_DOCUMENT ? "$PrintDocument" : "$PrintDocumentBuilder";
  }
  if (kind == PRINT_ATTRIBUTES || kind == PRINT_BUILDER) {
    j->objects = 1;
    j->print_geometry |= PRINT_ATTRIBUTES | PRINT_PAPER | PRINT_DPI | PRINT_MARGINS;
    return kind == PRINT_ATTRIBUTES ? "$PrintAttributes" : "$PrintBuilder";
  }
  return kind == PRINT_PAPER ? "$PrintPaper" : "$PrintDpi";
}

static void print_geometry_constructor(Java *j, int kind, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  write_word(j, format(j, "new %s", print_geometry_type(j, kind)));
  if (kind == PRINT_DOCUMENT || kind == PRINT_ATTRIBUTES) {
    error(j, "print values require a Builder");
  }
  int count = kind == PRINT_BUILDER            ? 0
              : kind == PRINT_DOCUMENT_BUILDER ? 1
              : kind == PRINT_RANGE            ? 2
                                               : 4;
  if (argument_list(j, NULL) != count) {
    error(j, "invalid print constructor arguments");
  }
}

static const char *print_geometry_member(Java *j, const char *owner, const char *name,
                                         Lexer look) {
  if (!strcmp(owner, page_range) && !strcmp(name, "ALL_PAGES")) {
    print_geometry_type(j, PRINT_RANGE);
    write_word(j, "$allPages");
  } else if (!strcmp(owner, margins_owner) && !strcmp(name, "NO_MARGINS")) {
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

/* PrintAttributes.Builder mutates one live value. PrintDocumentInfo.Builder
 * snapshots its fields on every build. Only the print service can set data size. */
static const char print_attributes_support[] =
    "class $PrintAttributes {paper:$PrintPaper|null=null;dpi:$PrintDpi|null=null;"
    "margins:$PrintMargins|null=null;color=0;duplex=0;"
    /* Java reference types permit dereferencing a nullable result. Retain null
     * at runtime without imposing the intermediate checker's union rules. */
    "getMediaSize(){return this.paper as $PrintPaper;}getResolution(){return this.dpi "
    "as $PrintDpi;}"
    "getMinMargins(){return this.margins as $PrintMargins;}getColorMode(){return "
    "this.color;}"
    "getDuplexMode(){return this.duplex;}describeContents(){return 0;}"
    "hashCode(){let h=31*(31+this.color)+this.duplex;"
    "h=(31*h+$objectHash(this.margins))|0;h=(31*h+$objectHash(this.paper))|0;"
    "return (31*h+$objectHash(this.dpi))|0;}"
    "equals(o:any):boolean{return o instanceof $PrintAttributes&&this.color===o.color&&"
    "this.duplex===o.duplex&&$objectEqual(this.margins,o.margins,false)&&"
    "$objectEqual(this.paper,o.paper,false)&&$objectEqual(this.dpi,o.dpi,false);}"
    "toString():string{const p=this.paper;const d=this.dpi;const m=this.margins;"
    "return 'PrintAttributes{mediaSize: '+(p===null?'null':p.toString())+"
    "', orientation: '+(p===null?'null':p.isPortrait()?'portrait':'landscape')+"
    "', resolution: '+(d===null?'null':d.toString())+', minMargins: "
    "'+(m===null?'null':m.toString())+"
    "', colorMode: "
    "COLOR_MODE_'+(this.color===1?'MONOCHROME':this.color===2?'COLOR':'UNKNOWN')+"
    "', duplexMode: DUPLEX_MODE_'+(this.duplex===1?'NONE':this.duplex===2?'LONG_EDGE':"
    "this.duplex===4?'SHORT_EDGE':'UNKNOWN')+'}';}}";

static const char print_builder_support[] =
    "class $PrintBuilder {value=new $PrintAttributes();"
    "setMediaSize(p:$PrintPaper|null):$PrintBuilder{this.value.paper=p;return this;}"
    "setMinMargins(m:$PrintMargins|null):$PrintBuilder{this.value.margins=m;return "
    "this;}"
    "setResolution(d:$PrintDpi|null):$PrintBuilder{this.value.dpi=d;return this;}"
    "setColorMode(c:number):$PrintBuilder{if(c!==1&&c!==2)$printRequire(false,'invalid "
    "color mode: '+c);"
    "this.value.color=c;return this;}"
    "setDuplexMode(d:number):$PrintBuilder{if(d!==1&&d!==2&&d!==4)$printRequire(false,'"
    "invalid duplex mode: '+d);"
    "this.value.duplex=d;return this;}build(){return this.value;}}";

static const char print_document_support[] =
    "class $PrintDocument {name:string;pages:number;kind:number;"
    "constructor(name:string,pages:number,kind:number){this.name=name;this.pages=pages;"
    "this.kind=kind;}"
    "getName(){return this.name;}getPageCount(){return "
    "this.pages;}getContentType(){return this.kind;}"
    "getDataSize(){return 0;}describeContents(){return 0;}"
    "equals(o:any):boolean{return o instanceof $PrintDocument&&this.name===o.name&&"
    "this.pages===o.pages&&this.kind===o.kind;}"
    "hashCode(){let h=(31+$objectHash(this.name))|0;h=(31*h+this.kind)|0;"
    "h=(31*h+this.pages)|0;return (961*h)|0;}"
    "toString(){return 'PrintDocumentInfo{name='+this.name+', pageCount='+this.pages+"
    "', "
    "contentType=CONTENT_TYPE_'+(this.kind===0?'DOCUMENT':this.kind===1?'PHOTO':'"
    "UNKNOWN')+"
    "', dataSize=0}';}}";

static const char print_document_builder_support[] =
    "class $PrintDocumentBuilder {name:string;pages=0;kind=0;"
    "constructor(name:string|null){$printRequire(name!==null&&name.length>0,'name "
    "cannot be empty');"
    "this.name=name as string;}"
    "setPageCount(p:number):$PrintDocumentBuilder{$printRequire(p>=-1,"
    "'pageCount must be greater than or equal to zero or "
    "DocumentInfo#PAGE_COUNT_UNKNOWN');"
    "this.pages=p;return this;}"
    "setContentType(t:number):$PrintDocumentBuilder{this.kind=t;return this;}"
    "build(){if(this.pages===0)this.pages=-1;return new "
    "$PrintDocument(this.name,this.pages,this.kind);}}";

static const char page_range_support[] =
    "class $PageRange {first:number;last:number;constructor(first:number,last:number){"
    "$printRequire(first>=0,'start cannot be less than zero.');"
    "$printRequire(last>=0,'end cannot be less than zero.');"
    "$printRequire(first<=last,'start must be lesser than "
    "end.');this.first=first;this.last=last;}"
    "getStart(){return this.first;}getEnd(){return "
    "this.last;}describeContents(){return 0;}"
    "hashCode(){return (961+31*this.last+this.first)|0;}"
    "equals(o:any):boolean{return o instanceof "
    "$PageRange&&this.first===o.first&&this.last===o.last;}"
    "toString(){return this.first===0&&this.last===2147483647?'PageRange[<all pages>]':"
    "'PageRange['+this.first+' - '+this.last+']';}}"
    "const $allPages=new $PageRange(0,2147483647);";

static void emit_print_geometry(Java *j) {
  if (j->print_geometry & PRINT_BUILDER) {
    wrap(j, 0, print_builder_support, "");
  }
  if (j->print_geometry & PRINT_ATTRIBUTES) {
    wrap(j, 0, print_attributes_support, "");
  }
  if (j->print_geometry & PRINT_DOCUMENT_BUILDER) {
    wrap(j, 0, print_document_builder_support, "");
  }
  if (j->print_geometry & PRINT_DOCUMENT) {
    wrap(j, 0, print_document_support, "");
  }
  if (j->print_geometry & PRINT_RANGE) {
    wrap(j, 0, page_range_support, "");
  }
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
  if (j->print_geometry &
      (PRINT_PAPER | PRINT_DPI | PRINT_RANGE | PRINT_DOCUMENT_BUILDER)) {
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
