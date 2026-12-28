#include "android_enums.h"
#include "jdk_enums.h"
#include "time_enums.h"

static int time_enum_type(const char *owner) {
  return !strcmp(owner, "java.time.format.TextStyle") ||
         !strcmp(owner, "java.time.Month") || !strcmp(owner, "java.time.DayOfWeek") ||
         !strcmp(owner, "java.time.temporal.ChronoField") ||
         !strcmp(owner, "java.time.temporal.ChronoUnit") ||
         !strncmp(owner, "java.time.chrono.", 17);
}

typedef enum { JAVA_JDK, JAVA_ANDROID_JAR, JAVA_ANDROID_SOURCE } JavaProfile;

static JavaProfile java_profile(void) {
  const char *sdk = getenv("ZIRAN_JAVA_ENUM_SDK");
  if (!sdk || !strcmp(sdk, "jdk-21")) {
    return JAVA_JDK;
  }
  if (!strcmp(sdk, "android-37.0")) {
    return JAVA_ANDROID_JAR;
  }
  if (!strcmp(sdk, "android-37.0-source")) {
    return JAVA_ANDROID_SOURCE;
  }
  zx_error("ZIRAN_JAVA_ENUM_SDK must be android-37.0, android-37.0-source or jdk-21");
  return JAVA_JDK;
}

static const char *sdk_enum(const char *owner) {
  JavaProfile profile = java_profile();
  int android = !strncmp(owner, "android.", 8) || profile != JAVA_JDK;
  /* The jar alphabetizes these fields. orders.py checks every shared order
   * against the pinned libcore declarations before measuring source behavior. */
  if (profile == JAVA_ANDROID_SOURCE &&
      (time_enum_type(owner) || !strcmp(owner, "java.time.format.FormatStyle") ||
       !strcmp(owner, "java.time.format.ResolverStyle") ||
       !strcmp(owner, "java.time.format.SignStyle") ||
       !strcmp(owner, "java.time.zone.ZoneOffsetTransitionRule.TimeDefinition") ||
       !strcmp(owner, "java.math.RoundingMode") ||
       !strcmp(owner, "java.util.concurrent.TimeUnit"))) {
    android = 0;
  }
  const char *const *table = android ? android_enums : jdk_enums;
  size_t lo = 0, hi = android ? sizeof android_enums / sizeof *android_enums
                              : sizeof jdk_enums / sizeof *jdk_enums;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = strcmp(owner, table[mid]);
    if (!order) {
      return table[mid] + strlen(owner) + 1;
    }
    if (order < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return NULL;
}

static const char *sdk_enum_member(Java *j, const char *owner, const char *field) {
  const char *names = sdk_enum(owner);
  if (!names) {
    return NULL;
  }
  if (!strcmp(owner, "java.time.format.TextStyle") && strcmp(field, "values")) {
    j->calendar |= 38;
    j->text_format = j->locales = j->builders = 1;
  }
  if (time_enum_type(owner)) {
    j->calendar |= 1;
  }
  Name *type = lookup(j->sdk_enums, owner);
  if (!type) {
    declare(j, &j->sdk_enums, owner, format(j, "$jdkEnum%u", j->serial++), 1);
    type = j->sdk_enums;
    for (const char *p = names; *p;) {
      size_t n = strcspn(p, ",");
      const char *name = source_text(j->l.source->arena, p, n);
      declare(j, &type->members, name, NULL, 1);
      type->members->steps = type->steps++;
      p += n;
      if (*p) {
        p++;
      }
    }
  }
  Name *member = lookup(type->members, field);
  if (member) {
    return format(j, "%s[%d]", type->type, member->steps);
  }
  if (!strcmp(field, "values") || !strcmp(field, "valueOf")) {
    return format(j, "%s_%s", type->type, field);
  }
  return NULL;
}

static void emit_sdk_enums(Java *j) {
  if (!j->sdk_enums) {
    return;
  }
  Java out = {.l = j->l};
  write_word(&out, "class $JdkEnum { $n: string; $i: number; constructor(n: string, i: "
                   "number) { this.$n=n; this.$i=i; } name(): string { return this.$n; "
                   "} ordinal(): number { return this.$i; } }");
  if (j->calendar) {
    write_word(&out, "class $TimeEnum extends $JdkEnum{ ");
    if (j->calendar & 32) {
      write_word(&out, "display(e:any,l:any):string{return "
                       "$fieldText($chronoField(e.field()),e.getValue(),[4,4,3,3,5,5]["
                       "this.ordinal()],l);} ");
    }
    write_word(&out, time_enum_support);
  }
  for (Name *type = j->sdk_enums; type; type = type->next) {
    const char *id = type->type;
    const char *kind = time_enum_type(type->name) ? "$TimeEnum" : "$JdkEnum";
    /* Preserve enum identity across structurally typed callback parameters. */
    for (size_t i = 0;
         i < sizeof android_callback_enums / sizeof *android_callback_enums; ++i) {
      if (!strcmp(type->name, android_callback_enums[i].owner)) {
        kind = format(j, "%sValue", id);
        write_word(&out,
                   format(j,
                          "class %s extends $JdkEnum { constructor(n:string,i:number) "
                          "{ super(n,i); } %s():void {} }",
                          kind, android_callback_enums[i].marker));
        break;
      }
    }
    write_word(&out, format(j, "const %s: %s[] = [];", id, kind));
    for (Name *m = type->members; m; m = m->next) {
      if (time_enum_type(type->name)) {
        write_word(&out,
                   format(j, "%s[%d] = new $TimeEnum('%s', %d, '%s');", id, m->steps,
                          m->name, m->steps, strrchr(type->name, '.') + 1));
        continue;
      }
      write_word(&out, format(j, "%s[%d] = new %s('%s', %d);", id, m->steps, kind,
                              m->name, m->steps));
    }
    write_word(
        &out,
        format(j,
               "function %s_values(): %s[] { const a: %s[] = []; for(let "
               "i=0;i<%s.length;i++) a[i]=%s[i]; return a; } function %s_valueOf(n: "
               "string): %s { for(let i=0;i<%s.length;i++) if(%s[i].name()===n) "
               "return %s[i]; throw new Error('No enum constant'); }",
               id, kind, kind, id, id, id, kind, id, id, id));
  }
  wrap(j, 0, out.buffer, "");
}
