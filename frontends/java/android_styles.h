/* Android text spans are identity-bearing tags. Keep one concrete class per
 * referenced tag so Class filters still work across SpannedString snapshots.
 * Constructor overloads omit trailing fields with defaults. */
typedef struct {
  const char *name;
  unsigned id;
  const char *signature;
  const char *getters[3];
  const char *defaults[3];
  const char *description;
} StyleSpan;

enum { STYLE_BULLET = 8, STYLE_QUOTE = 9, STYLE_SUGGESTION = 21 };

static const StyleSpan style_spans[] = {
    {"ForegroundColorSpan",
     2,
     "I",
     {"getForegroundColor"},
     {NULL},
     "'color=#'+$spanHex(this.a)"},
    {"RelativeSizeSpan",
     3,
     "F",
     {"getSizeChange"},
     {NULL},
     "'proportion='+$coordText(this.a)"},
    {"ScaleXSpan", 4, "F", {"getScaleX"}, {NULL}, "'scaleX='+$coordText(this.a)"},
    {"StrikethroughSpan", 5, "", {NULL}, {NULL}, "''"},
    {"UnderlineSpan", 6, "", {NULL}, {NULL}, "''"},
    {"StyleSpan",
     7,
     "II",
     {"getStyle", "getFontWeightAdjustment"},
     {NULL, "2147483647"},
     "'style='+this.a+', fontWeightAdjustment='+this.b"},
    {"BulletSpan",
     STYLE_BULLET,
     "III",
     {"getGapWidth", "getColor", "getBulletRadius"},
     {"2", "0", "4"},
     "'gapWidth='+this.a+', bulletRadius='+this.c+', color='+$spanHex(this.b)"},
    {"QuoteSpan",
     STYLE_QUOTE,
     "III",
     {"getColor", "getStripeWidth", "getGapWidth"},
     {"-16776961", "2", "2"},
     "'color=#'+$spanHex(this.a)+', stripeWidth='+this.b+', gapWidth='+this.c"},
    {"URLSpan", 11, "S", {"getURL"}, {NULL}, "\"URL='\"+this.a+\"'\""},
    {"BackgroundColorSpan",
     12,
     "I",
     {"getBackgroundColor"},
     {NULL},
     "'color=#'+$spanHex(this.a)"},
    {"SuperscriptSpan", 14, "", {NULL}, {NULL}, "''"},
    {"SubscriptSpan", 15, "", {NULL}, {NULL}, "''"},
    {"AbsoluteSizeSpan",
     16,
     "IZ",
     {"getSize", "getDip"},
     {NULL, "false"},
     "'size='+this.a+', isDip='+this.b"},
    {"Annotation", 18, "SS", {"getKey", "getValue"}, {NULL}, NULL},
    {"SuggestionRangeSpan", STYLE_SUGGESTION, "", {NULL}, {NULL}, NULL},
    {"NoWritingToolsSpan", 31, "", {NULL}, {NULL}, "''"}};

static const StyleSpan *style_span(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return NULL;
  }
  Name *binding = lookup(j->declared_types, owner);
  if (binding) {
    owner = binding->type;
    if (!owner) {
      return NULL;
    }
  }
  const char *simple = strrchr(owner, '.');
  simple = simple ? simple + 1 : owner;
  const char *package =
      !strcmp(simple, "Annotation") ? "android.text" : "android.text.style";
  if (simple == owner) {
    if (!lookup(j->imports, package)) {
      return NULL;
    }
  } else if ((size_t)(simple - owner) != strlen(package) + 1 ||
             strncmp(owner, package, strlen(package))) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof style_spans / sizeof *style_spans; i++) {
    if (!strcmp(style_spans[i].name, simple)) {
      return &style_spans[i];
    }
  }
  return NULL;
}

static const char *style_type(Java *j, const StyleSpan *span) {
  j->style_spans |= 1u << span->id;
  if (*span->signature == 'F') {
    j->builders = j->math_calls = 1;
    j->numeric |= 3;
  }
  return format(j, "$Text%s", span->name);
}

static void style_argument(Java *j, char type) {
  size_t start = j->length;
  const char *arg = operation(j, 2);
  if (type == 'I' && integral(arg)) {
    wrap(j, start, "(", "|0)");
  } else if (type == 'F' &&
             (integral(arg) || !strcmp(arg, "float") || !strcmp(arg, "long"))) {
    wrap(j, start, "$javaF32(", ")");
  } else if (!(type == 'S' &&
               (!strcmp(arg, "String") || !strcmp(arg, "java.lang.String") || !*arg)) &&
             !(type == 'Z' && !strcmp(arg, "boolean"))) {
    error(j, "invalid Android text span argument");
  }
}

static void style_constructor(Java *j, const StyleSpan *span, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  write_word(j, format(j, "new %s(", style_type(j, span)));
  int count = 0;
  if (!token_is(&j->l, ")")) {
    do {
      if (!span->signature[count]) {
        error(j, "too many Android text span arguments");
      }
      if (count) {
        write_word(j, ",");
      }
      style_argument(j, span->signature[count++]);
    } while (take(j, ","));
  }
  expect(j, ")");
  /* QuoteSpan has no two-argument overload. */
  if (span->id == STYLE_QUOTE && count == 2) {
    error(j, "invalid QuoteSpan constructor");
  }
  for (; span->signature[count]; count++) {
    if (!span->defaults[count]) {
      error(j, "missing Android text span argument");
    }
    if (count) {
      write_word(j, ",");
    }
    write_word(j, span->defaults[count]);
  }
  write_word(j, ")");
}

static const char *style_member(Java *j, const StyleSpan *span, const char *name) {
  const char *result = NULL;
  char argument = 0;
  if (!strcmp(name, "getSpanTypeId") || !strcmp(name, "describeContents")) {
    result = "int";
  }
  if (span->description && !strcmp(name, "toString")) {
    result = "String";
  }
  if ((span->id == STYLE_BULLET || span->id == STYLE_QUOTE) &&
      !strcmp(name, "getLeadingMargin")) {
    result = "int";
    argument = 'Z';
  }
  if (span->id == STYLE_SUGGESTION && !strcmp(name, "setBackgroundColor")) {
    result = "void";
    argument = 'I';
  }
  if (span->id == STYLE_SUGGESTION && !strcmp(name, "getBackgroundColor")) {
    result = "int";
  }
  for (int i = 0; span->signature[i]; i++) {
    if (!strcmp(name, span->getters[i])) {
      char code = span->signature[i];
      result = code == 'S'   ? "String"
               : code == 'F' ? "float"
               : code == 'Z' ? "boolean"
                             : "int";
    }
  }
  if (!result) {
    return NULL;
  }
  expect(j, "(");
  write_word(j, format(j, ".%s(", name));
  if (argument) {
    style_argument(j, argument);
  }
  expect(j, ")");
  write_word(j, ")");
  return result;
}

static void emit_style_spans(Java *j) {
  int hex = 0, decimal = 0;
  for (size_t i = 0; i < sizeof style_spans / sizeof *style_spans; i++) {
    const StyleSpan *s = &style_spans[i];
    if (!(j->style_spans & (1u << s->id))) {
      continue;
    }
    const char *fields = "", *args = "", *init = "", *methods = "";
    for (int k = 0; s->signature[k]; k++) {
      char code = s->signature[k], field = 'a' + k;
      const char *type = code == 'S' ? "string" : code == 'Z' ? "boolean" : "number";
      fields = format(j, "%s%c:%s;%s(){return this.%c;}", fields, field, type,
                      s->getters[k], field);
      args = format(j, "%s%s%c:%s", args, k ? "," : "", field, type);
      init = format(j, "%sthis.%c=%c;", init, field, field);
    }
    if (s->id == STYLE_BULLET || s->id == STYLE_QUOTE) {
      methods = format(j, "getLeadingMargin(first:boolean){return (%s)|0;}",
                       s->id == STYLE_BULLET ? "2*this.c+this.a" : "this.b+this.c");
    }
    if (s->id == STYLE_SUGGESTION) {
      methods = "color=0;getBackgroundColor(){return "
                "this.color;}setBackgroundColor(value:number){this.color=value;}";
    }
    if (s->description) {
      hex |= strstr(s->description, "$spanHex") != NULL;
      decimal |= *s->signature == 'F';
      methods = format(j, "%stoString(){return '%s{'+%s+'}';}", methods, s->name,
                       s->description);
    }
    wrap(j, 0,
         format(j,
                "class %s {%s constructor(%s){%s}getSpanTypeId(){return "
                "%u;}describeContents(){return 0;}%s}",
                style_type(j, s), fields, args, init, s->id, methods),
         "");
  }
  if (hex) {
    wrap(j, 0,
         "function $spanHex(color:number){let out='';for(let "
         "i=28;i>=0;i-=4)out+='0123456789ABCDEF'.charAt((color>>>i)&15);return out;}",
         "");
  }
  if (decimal && !(j->graphics & GRAPH_FLOAT) && !j->half) {
    wrap(j, 0, graphics_float_support, "");
  }
}
