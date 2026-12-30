/* TtsSpan builders share their argument bundle with every span they build.
 * Each builder class limits which named setters and constructors are valid.
 * Constructor values correspond to the first setters in declaration order.
 * S = string, J = long, I = int, N = nullable Integer, V = string or long. */
static const char tts_owner[] = "android.text.style.TtsSpan";
static const char bundle_owner[] = "android.os.PersistableBundle";
static const char base_bundle[] = "android.os.BaseBundle";

enum { TTS_NONE, TTS_BUNDLE, TTS_SPAN, TTS_BUILDER, TTS_SEMIOTIC };

typedef struct {
  const char *name, *type, *constructor, *setters;
} SpeechBuilder;

static const SpeechBuilder speech_builders[] = {
    {"Builder", NULL, "S", ""},
    {"SemioticClassBuilder", NULL, "S", "SGender SAnimacy SMultiplicity SCase"},
    {"TextBuilder", "TEXT", "S", "SText"},
    {"CardinalBuilder", "CARDINAL", "V", "VNumber"},
    {"OrdinalBuilder", "ORDINAL", "V", "VNumber"},
    {"DecimalBuilder", "DECIMAL", "SS", "VIntegerPart SFractionalPart"},
    {"FractionBuilder", "FRACTION", "JJJ", "VIntegerPart VNumerator VDenominator"},
    {"MeasureBuilder", "MEASURE", "",
     "VNumber VIntegerPart SFractionalPart VNumerator VDenominator SUnit"},
    {"TimeBuilder", "TIME", "II", "IHours IMinutes ISeconds"},
    {"DurationBuilder", "DURATION", "", "IHours IMinutes ISeconds"},
    {"DateBuilder", "DATE", "NNNN", "IWeekday IDay IMonth IYear"},
    {"MoneyBuilder", "MONEY", "", "VIntegerPart SFractionalPart SCurrency SQuantity"},
    {"TelephoneBuilder", "TELEPHONE", "S", "SNumberParts SCountryCode SExtension"},
    {"ElectronicBuilder", "ELECTRONIC", "",
     "SProtocol SUsername SPassword SDomain IPort SPath SQueryString SFragmentId"},
    {"DigitsBuilder", "DIGITS", "S", "SDigits"},
    {"VerbatimBuilder", "VERBATIM", "S", "SVerbatim"}};
#define TTS_COUNT (sizeof speech_builders / sizeof *speech_builders)

static void speech_imports(Java *j, Name **types, const char *owner) {
  if (java_profile() == JAVA_JDK) {
    return;
  }
  if (!strcmp(owner, "android.text.style") && !lookup(*types, "TtsSpan")) {
    declare(j, types, "TtsSpan", tts_owner, 0);
    speech_imports(j, &(*types)->nested, tts_owner);
  } else if (!strcmp(owner, tts_owner)) {
    for (size_t i = 0; i < TTS_COUNT; i++) {
      const char *name = speech_builders[i].name;
      if (!lookup(*types, name)) {
        declare(j, types, name, format(j, "%s.%s", owner, name), 0);
      }
    }
  } else if (!strcmp(owner, "android.os")) {
    if (!lookup(*types, "BaseBundle")) {
      declare(j, types, "BaseBundle", base_bundle, 0);
    }
    if (!lookup(*types, "PersistableBundle")) {
      declare(j, types, "PersistableBundle", bundle_owner, 0);
    }
  }
}

static int speech_kind(const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return TTS_NONE;
  }
  if (!strcmp(owner, bundle_owner) || !strcmp(owner, base_bundle)) {
    return TTS_BUNDLE;
  }
  if (strncmp(owner, tts_owner, sizeof tts_owner - 1)) {
    return TTS_NONE;
  }
  owner += sizeof tts_owner - 1;
  if (!*owner) {
    return TTS_SPAN;
  }
  if (*owner == '.') {
    for (size_t i = 0; i < TTS_COUNT; i++) {
      if (!strcmp(owner + 1, speech_builders[i].name)) {
        return TTS_BUILDER + (int)i;
      }
    }
  }
  return TTS_NONE;
}

static const char *speech_type(Java *j, int kind) {
  j->speech |= 1u << kind;
  if (kind == TTS_BUNDLE) {
    return "$SpeechBundle";
  }
  if (kind == TTS_SPAN) {
    return "$TtsSpan";
  }
  return format(j, "$Tts%s", speech_builders[kind - TTS_BUILDER].name);
}

/* Derive the SDK field name from a setter, then use its real ConstantValue.
 * For example ARG_CURRENCY has the value "android.arg.money". */
static const char *speech_key(Java *j, const char *field, size_t length) {
  char key[96] = "android.text.style.TtsSpan#ARG_";
  size_t n = strlen(key);
  for (size_t i = 0; i < length && n + 2 < sizeof key; i++) {
    char c = field[i];
    if (i && c >= 'A' && c <= 'Z') {
      key[n++] = '_';
    }
    key[n++] = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
  }
  const char *literal =
      java_sdk_constant(j->l.source->arena, j->frontend->compiler_root, key);
  if (!literal) {
    error(j, "missing TtsSpan argument key");
  }
  return literal;
}

static void speech_argument(Java *j, char code) {
  int null = token_is(&j->l, "null");
  size_t start = j->length;
  const char *type = operation(j, 2);
  if (null && strchr("NSVB", code)) {
    return;
  }
  if (code == 'B') {
    Name *n = lookup(j->declared_types, type);
    const char *owner = n ? n->type : type;
    if (owner && !strcmp(owner, bundle_owner)) {
      return;
    }
  }
  if ((code == 'S' || code == 'V') &&
      (!strcmp(type, "String") || !strcmp(type, "java.lang.String"))) {
    return;
  }
  if (code == 'N' && !strcmp(type, "Integer")) {
    return;
  }
  if (strchr("INJV", code) && integral(type)) {
    wrap(j, start, "(", "|0)");
  } else if (!((code == 'J' || code == 'V') && !strcmp(type, "long"))) {
    error(j, "invalid TtsSpan or bundle argument");
  }
  if (code == 'V') {
    wrap(j, start, "String(", ")");
  }
}

/* A trailing optional getter default is supplied at the call site. */
static void speech_arguments(Java *j, const char *signature, const char *fallback) {
  expect(j, "(");
  write_word(j, "(");
  for (int i = 0; signature[i]; i++) {
    if (i) {
      write_word(j, ",");
    }
    if (i && fallback && token_is(&j->l, ")")) {
      write_word(j, fallback);
      break;
    }
    if (i) {
      expect(j, ",");
    }
    speech_argument(j, signature[i]);
  }
  expect(j, ")");
  write_word(j, ")");
}

static void speech_constructor(Java *j, const char *owner, int kind, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  if (!strcmp(owner, base_bundle)) {
    error(j, "BaseBundle is not publicly constructible");
  }
  write_word(j, format(j, "new %s", speech_type(j, kind)));
  if (kind <= TTS_SEMIOTIC) {
    const char *signature = kind == TTS_SPAN     ? "SB"
                            : kind == TTS_BUNDLE ? (after(j, ")") ? "" : "I")
                                                 : "S";
    speech_arguments(j, signature, NULL);
    return;
  }
  const SpeechBuilder *spec = &speech_builders[kind - TTS_BUILDER];
  expect(j, "(");
  write_word(j, "()");
  if (!token_is(&j->l, ")")) {
    const char *field = spec->setters;
    for (int i = 0; spec->constructor[i]; i++) {
      if (i) {
        expect(j, ",");
      }
      char code = spec->constructor[i];
      size_t n = strcspn(field, " ");
      const char *key = speech_key(j, field + 1, n - 1);
      const char *method = code == 'N' ? "optional" : "put";
      write_word(j, format(j, ".%s(%s,", method, key));
      if (code == 'J') {
        write_word(j, "String(");
      }
      speech_argument(j, code);
      write_word(j, code == 'J' ? "))" : ")");
      field += n;
      if (*field) {
        field++;
      }
    }
  }
  expect(j, ")");
}

static const char *speech_member(Java *j, int kind, const char *owner,
                                 const char *name) {
  static const struct {
    int kind;
    const char *method, *args, *result, *fallback;
  } methods[] = {{TTS_SPAN, "getType", "", "String", NULL},
                 {TTS_SPAN, "getArgs", "", bundle_owner, NULL},
                 {TTS_SPAN, "describeContents", "", "int", NULL},
                 {TTS_SPAN, "getSpanTypeId", "", "int", NULL},
                 {TTS_BUILDER, "build", "", tts_owner, NULL},
                 {TTS_BUILDER, "setStringArgument", "SS", NULL, NULL},
                 {TTS_BUILDER, "setIntArgument", "SI", NULL, NULL},
                 {TTS_BUILDER, "setLongArgument", "SJ", NULL, NULL},
                 {TTS_BUNDLE, "size", "", "int", NULL},
                 {TTS_BUNDLE, "isEmpty", "", "boolean", NULL},
                 {TTS_BUNDLE, "containsKey", "S", "boolean", NULL},
                 {TTS_BUNDLE, "remove", "S", "void", NULL},
                 {TTS_BUNDLE, "getInt", "SI", "int", "0"},
                 {TTS_BUNDLE, "getLong", "SJ", "long", "0"},
                 {TTS_BUNDLE, "getString", "SS", "String", "null"},
                 {TTS_BUNDLE, "putString", "SS", "void", NULL},
                 {TTS_BUNDLE, "putInt", "SI", "void", NULL},
                 {TTS_BUNDLE, "putLong", "SJ", "void", NULL}};

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if ((kind >= TTS_BUILDER ? TTS_BUILDER : kind) == methods[i].kind &&
        !strcmp(name, methods[i].method)) {
      if (kind == TTS_SPAN && (!strcmp(name, "getArgs") || !strcmp(name, "getType"))) {
        expect(j, "(");
        expect(j, ")");
        write_word(j, !strcmp(name, "getArgs") ? ".args!" : ".type!");
        return methods[i].result;
      }
      if (kind == TTS_BUNDLE && !strcmp(name, "size")) {
        expect(j, "(");
        expect(j, ")");
        write_word(j, ".values.size");
        return methods[i].result;
      }
      if (kind >= TTS_BUILDER &&
          (!strcmp(name, "setStringArgument") || !strcmp(name, "setIntArgument"))) {
        name = "put";
      }
      write_word(j, format(j, ".%s", name));
      speech_arguments(j, methods[i].args, methods[i].fallback);
      return methods[i].result ? methods[i].result : owner;
    }
  }
  if (kind < TTS_SEMIOTIC || strncmp(name, "set", 3)) {
    return NULL;
  }
  const SpeechBuilder *builder = speech_builders + kind - TTS_BUILDER;
  if (!strcmp(builder->name, "ElectronicBuilder") &&
      !strcmp(name, "setEmailArguments")) {
    write_word(j, ".email");
    speech_arguments(j, "SS", NULL);
    return owner;
  }
  for (int pass = 0; pass < 2; pass++, builder = speech_builders + 1) {
    const char *p = builder->setters;
    while (*p) {
      size_t n = strcspn(p, " ");
      if (strlen(name + 3) == n - 1 && !strncmp(p + 1, name + 3, n - 1)) {
        expect(j, "(");
        write_word(j, format(j, ".put(%s,", speech_key(j, p + 1, n - 1)));
        speech_argument(j, *p);
        expect(j, ")");
        write_word(j, ")");
        return owner;
      }
      p += n;
      if (*p) {
        p++;
      }
    }
  }
  error(j, "unsupported TtsSpan setter");
  return NULL;
}

/* Strings and ints already have distinct runtime types. Box only longs so
 * equal numeric values still select different BaseBundle getter defaults. */
static const char speech_bundle_support[] =
    "class $SpeechBundle {values=new "
    "Map<string|null,any>();constructor(capacity:number=0){}"
    "isEmpty(){return this.values.size===0;}"
    "containsKey(k:string|null){return "
    "this.values.has(k);}remove(k:string|null){this.values.delete(k);}"
    "putString(k:string|null,v:string|null){this.values.set(k,v);}"
    "putInt(k:string|null,v:number){this.values.set(k,v);}"
    "putLong(k:string|null,v:number){this.values.set(k,{value:v});}"
    "getString(k:string|null,d:string|null):any{const v=this.values.get(k);return "
    "typeof v==='string'?v:d;}"
    "getInt(k:string|null,d:number):number{const v=this.values.get(k);return typeof "
    "v==='number'?v:d;}"
    "getLong(k:string|null,d:number):number{const v=this.values.get(k);return "
    "v!=null&&typeof v==='object'?v.value:d;}}";
static const char speech_support[] =
    "class "
    "$TtsSpan{type:string|null;args:$SpeechBundle|null;constructor(t:string|null,b:$"
    "SpeechBundle|null){"
    "this.type=t;this.args=b;}"
    "describeContents(){return "
    "0;}getSpanTypeId(){return 24;}}"
    "class $TtsBuilder{type:string|null;args=new "
    "$SpeechBundle();constructor(t:string|null){this.type=t;}"
    "build(){return new $TtsSpan(this.type,this.args);}"
    "put(k:string|null,v:string|number|null){this.args.values.set(k,v);return this;}"
    "optional(k:string|null,v:any){if(v!=null)this.args.values.set(k,typeof "
    "v==='number'?v:v.intValue());return this;}"
    "setLongArgument(k:string|null,v:number){this.args.putLong(k,v);return this;}"
    "email(user:string|null,domain:string|null){this.put('android.arg.domain',domain);"
    "return "
    "this.put('android.arg.username',user);}}"
    "class $TtsSemioticClassBuilder extends $TtsBuilder "
    "{constructor(t:string|null){super(t);}}";

static void emit_speech(Java *j) {
  for (size_t i = 2; i < TTS_COUNT; i++) {
    if (!(j->speech & (1u << (i + TTS_BUILDER)))) {
      continue;
    }
    const SpeechBuilder *spec = speech_builders + i;
    const char *type =
        java_sdk_constant(j->l.source->arena, j->frontend->compiler_root,
                          format(j, "%s#TYPE_%s", tts_owner, spec->type));
    if (!type) {
      error(j, "unknown TtsSpan builder type");
    }
    wrap(
        j, 0,
        format(
            j,
            "class $Tts%s extends $TtsSemioticClassBuilder {constructor(){super(%s);}}",
            spec->name, type),
        "");
  }
  if (j->speech & ~(1u << TTS_BUNDLE)) {
    wrap(j, 0, speech_support, "");
  }
  wrap(j, 0, speech_bundle_support, "");
}
