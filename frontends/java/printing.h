/* IPP names use lower case with hyphens at word boundaries. Keep acronym
 * runs together, including PDL and the unit prefix in KOctets. */
static const char *ipp_name(Java *j, const char *kind) {
  if (!strcmp(kind, "Destination")) {
    return "spool-data-destination";
  }
  if (!strcmp(kind, "Fidelity")) {
    return "ipp-attribute-fidelity";
  }
  char *s = source_alloc(j->l.source->arena, 2 * strlen(kind) + 1);
  size_t n = 0;
  for (size_t i = 0; kind[i]; i++) {
    char c = kind[i];
    if (c >= 'A' && c <= 'Z') {
      if (i && ((kind[i - 1] >= 'a' && kind[i - 1] <= 'z') ||
                (kind[i + 1] >= 'a' && kind[i + 1] <= 'z'))) {
        s[n++] = '-';
      }
      c += 'a' - 'A';
    }
    s[n++] = c;
  }
  s[n] = 0;
  return s;
}

static int print_set_type(const char *owner) {
  const char *sets[] = {"AttributeSet",
                        "DocAttributeSet",
                        "PrintJobAttributeSet",
                        "PrintRequestAttributeSet",
                        "PrintServiceAttributeSet",
                        "HashAttributeSet",
                        "HashDocAttributeSet",
                        "HashPrintJobAttributeSet",
                        "HashPrintRequestAttributeSet",
                        "HashPrintServiceAttributeSet",
                        NULL};
  if (strncmp(owner, "javax.print.attribute.", 22)) {
    return 0;
  }
  for (int i = 0; sets[i]; i++) {
    if (!strcmp(owner + 22, sets[i])) {
      return 1;
    }
  }
  return 0;
}

static const char *print_value_type(const char *owner) {
  const char *names[] = {
      "URISyntax",          "DateTimeSyntax",   "IntegerSyntax", "TextSyntax",
      "SetOfIntegerSyntax", "ResolutionSyntax", "Size2DSyntax",  NULL};
  if (strncmp(owner, "javax.print.attribute.", 22)) {
    return NULL;
  }
  for (int i = 0; names[i]; i++) {
    if (!strcmp(owner + 22, names[i])) {
      return i < 2    ? "$PrintReference"
             : i == 4 ? "$PrintRanges"
             : i < 5  ? "$PrintValue"
                      : "$PrintDimensions";
    }
  }
  return NULL;
}

static const char *print_view(Java *j) {
  if (j->l.token.kind != TOK_NAME) {
    return NULL;
  }
  Lexer look;
  const char *member =
      sdk_call(j, "javax.print.attribute.AttributeSetUtilities", &look);
  if (!member ||
      (strcmp(member, "unmodifiableView") && strcmp(member, "synchronizedView"))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->printing = 1;
  write_word(j, "new $AttributeView(");
  expect(j, "(");
  operation(j, 2);
  expect(j, ")");
  write_word(j, !strcmp(member, "unmodifiableView") ? ",true)" : ",false)");
  return "javax.print.attribute.AttributeSet";
}

static const char *print_constructor(Java *j, const char *owner, Lexer look) {
  if (!strncmp(owner, "javax.print.attribute.", 22) && token_take(&look, "[") &&
      token_take(&look, "]") && token_is(&look, "{")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    array_initializer(j, owner);
    return format(j, "%s[]", owner);
  }
  if (!token_is(&look, "(")) {
    return NULL;
  }
  int set = print_set_type(owner);
  const char *kind = strrchr(owner, '.');
  if (!kind) {
    return NULL;
  }
  kind++;
  const char *numbers[] = {"Copies",
                           "JobImpressions",
                           "JobImpressionsCompleted",
                           "JobKOctets",
                           "JobKOctetsProcessed",
                           "JobMediaSheets",
                           "JobMediaSheetsCompleted",
                           "JobPriority",
                           "JobPrioritySupported",
                           "NumberOfDocuments",
                           "NumberOfInterveningJobs",
                           "NumberUp",
                           "PagesPerMinute",
                           "PagesPerMinuteColor",
                           "QueuedJobCount",
                           NULL};
  const char *texts[] = {"DocumentName",
                         "JobMessageFromOperator",
                         "JobName",
                         "JobOriginatingUserName",
                         "OutputDeviceAssigned",
                         "PrinterInfo",
                         "PrinterLocation",
                         "PrinterMakeAndModel",
                         "PrinterMessageFromOperator",
                         "PrinterName",
                         "RequestingUserName",
                         NULL};
  const char *ranges[] = {"CopiesSupported",
                          "JobImpressionsSupported",
                          "JobKOctetsSupported",
                          "JobMediaSheetsSupported",
                          "NumberUpSupported",
                          "PageRanges",
                          NULL};
  const char *uris[] = {"Destination", "PrinterMoreInfo", "PrinterMoreInfoManufacturer",
                        "PrinterURI", NULL};
  const char *dates[] = {"DateTimeAtCompleted", "DateTimeAtCreation",
                         "DateTimeAtProcessing", "JobHoldUntil", NULL};
  const char *dialogs[] = {"DialogOwner", NULL},
             *areas[] = {"MediaPrintableArea", NULL}, *sizes[] = {"MediaSize", NULL},
             *resolutions[] = {"PrinterResolution", NULL};
  const char **groups[] = {numbers, texts, ranges, uris,        dates,
                           dialogs, areas, sizes,  resolutions, NULL};
  int group = -1;
  if (!set) {
    if (strncmp(owner, "javax.print.attribute.standard.", 31)) {
      return NULL;
    }
    for (int i = 0; groups[i]; i++) {
      for (int k = 0; groups[i][k]; k++) {
        if (!strcmp(kind, groups[i][k])) {
          group = i;
        }
      }
    }
    if (group < 0) {
      return NULL;
    }
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->printing = 1;
  if (set) {
    write_word(j, "new $PrintSet");
    arguments(j);
  } else {
    if (group >= 6) {
      j->numeric |= 7;
      j->builders = 1;
    }
    write_word(j, group >= 6   ? "new $PrintDimensions"
                  : group >= 3 ? "new $PrintReference"
                  : group == 2 ? "new $PrintRanges"
                               : "new $PrintValue");
    argument_list(
        j, format(j, "%s,'%s',%d", class_object(j, owner), ipp_name(j, kind), group));
  }
  return owner;
}

static const char printing_support[] =
#include "print_media.h"
    "class $PrintValue { "
    "cat:any;name:string;group:number;value:any;extra:any; "
    "constructor(c:any,n:string,g:number,v:any,...a:any[]){this.cat=c;this.name=n;this."
    "group=g;this.value=v;this.extra=a.length?a[0]:v; "
    "if(g===1){if(v==null)throw new Error('NullPointerException');} "
    "else{const "
    "min=n==='copies'||n==='number-up'||"
    "n==='job-priority'||n==='job-priority-supported'?1:"
    "0; "
    "if(typeof "
    "v!=='number'||v<min||((n==='job-priority'||n==='job-priority-"
    "supported')&&v>100))throw new Error('IllegalArgumentException');}} "
    "getName():string{return this.name;}getCategory():any{return "
    "this.cat;}getValue():any{return this.value;}getLocale():any{return this.extra;} "
    "equals(b:any):boolean{return "
    "b!=null&&this.cat===b.cat&&this.value===b.value&&this.extra===b.extra;} "
    "hashCode():number{if(this.group===0)return this.value;let h=0;for(let "
    "i=0;i<this.value.length;i++)h=(31*h+this.value.charCodeAt(i))|0;return "
    "h^this.extra.hashCode();} "
    "toString():string{return String(this.value);}} "
    "class $PrintSet { "
    "values:any[];constructor(...a:any[]){this.values=[];if(a.length&&a[0]!=null){"
    "const v=a[0];if(v instanceof $PrintSet)this.addAll(v);else "
    "if(Array.isArray(v)){for(let i=0;i<v.length;i++)this.add(v[i]);}else "
    "this.add(v);}} "
    "size():number{return this.values.length;}isEmpty():boolean{return "
    "this.values.length===0;}clear():void{this.values=[];} "
    "index(c:any):number{for(let "
    "i=0;i<this.values.length;i++)if(this.values[i].getCategory()===c)return i;return "
    "-1;} "
    "get(c:any):any{const i=this.index(c);return i<0?null:this.values[i];} "
    "containsKey(c:any):boolean{return this.index(c)>=0;} "
    "containsValue(v:any):boolean{return "
    "v!=null&&v.equals(this.get(v.getCategory()));} "
    "add(v:any):boolean{if(v==null)throw new Error('NullPointerException');const "
    "i=this.index(v.getCategory());if(i<0)this.values.push(v);else{const "
    "old=this.values[i];this.values[i]=v;return !v.equals(old);}return true;} "
    "addAll(other:any):boolean{let changed=false;const a=other.toArray();for(let "
    "i=0;i<a.length;i++)if(this.add(a[i]))changed=true;return changed;} "
    "remove(v:any):boolean{if(v==null)return false;const i=this.index(v instanceof "
    "$JavaClass?v:v.getCategory());if(i<0)return false;this.values.splice(i,1);return "
    "true;} "
    "toArray():any[]{return this.values.slice();}hashCode():number{let h=0;for(let "
    "i=0;i<this.values.length;i++)h=(h+this.values[i].hashCode())|0;return h;} "
    "equals(b:any):boolean{if(!(b instanceof $PrintSet)||this.size()!==b.size())return "
    "false;for(let i=0;i<this.size();i++)if(!b.containsValue(this.values[i]))return "
    "false;return true;} "
    "} ";
