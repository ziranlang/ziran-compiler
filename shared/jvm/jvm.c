/* Common JVM lowering support. Neither parser is needed to build this unit. */
#include "jvm.h"
#include "../../../platform/files.h"
#include <stdlib.h>
#include <string.h>
#include "tables.h"
#include "monitors.h"
#include "network_values.h"
#include "java_text.h"
#include "pipelines.h"
#include "builders.h"
#include "amounts.h"
#include "time_enums.h"
#include "chronology.h"
#include "hijrah.h"
#include "japanese_time.h"
#include "zoned_time.h"
#include "util_time.h"
#include "time_fields.h"
#include "time_format.h"
#include "date_format.h"
#include "message_format.h"
#include "calendar.h"

static const char *format(Jvm *j, const char *pattern, ...) {
  va_list args, copy;
  va_start(args, pattern);
  va_copy(copy, args);
  int length = vsnprintf(NULL, 0, pattern, args);
  va_end(args);
  if (length < 0) {
    zx_error("cannot format JVM declaration");
  }
  char *result = source_alloc(j->arena, (size_t)length + 1);
  vsnprintf(result, (size_t)length + 1, pattern, copy);
  va_end(copy);
  return result;
}

typedef struct {
  Arena *arena;
  char *buffer;
  size_t length, capacity;
} Output;

static void append(Output *j, const char *text, size_t n) {
  if (n >= SIZE_MAX - j->length) {
    zx_error("JVM source too large");
  }
  if (j->length + n + 1 > j->capacity) {
    size_t needed = j->length + n + 1;
    j->capacity = needed > SIZE_MAX / 2 ? needed : needed * 2;
    char *p = source_alloc(j->arena, j->capacity);
    if (j->length) {
      memcpy(p, j->buffer, j->length);
    }
    j->buffer = p;
  }
  memcpy(j->buffer + j->length, text, n);
  j->length += n;
  j->buffer[j->length] = 0;
}

static void write_word(Output *j, const char *word) {
  append(j, word, strlen(word));
  append(j, " ", 1);
}

struct JvmEnum {
  JvmEnum *next, *members;
  const char *name, *type;
  int steps;
};

static JvmEnum *lookup(JvmEnum *list, const char *name) {
  for (; list; list = list->next) {
    if (!strcmp(list->name, name)) {
      return list;
    }
  }
  return NULL;
}

static void declare(Jvm *j, JvmEnum **list, const char *name, const char *type) {
  JvmEnum *item = source_alloc(j->arena, sizeof *item);
  *item = (JvmEnum){.next = *list, .name = name, .type = type};
  *list = item;
}

static int time_enum_type(const char *owner) {
  return !strcmp(owner, "java.time.format.TextStyle") ||
         !strcmp(owner, "java.time.Month") || !strcmp(owner, "java.time.DayOfWeek") ||
         !strcmp(owner, "java.time.temporal.ChronoField") ||
         !strcmp(owner, "java.time.temporal.ChronoUnit") ||
         !strncmp(owner, "java.time.chrono.", 17);
}

const char *jvm_enum(Jvm *j, const char *owner) {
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
  return sdk_metadata(j->arena, j->root, android ? 'E' : 'F', owner);
}

const char *jvm_enum_member(Jvm *j, const char *owner, const char *field) {
  const char *names = jvm_enum(j, owner);
  if (!names) {
    return NULL;
  }
  if (time_enum_type(owner)) {
    j->calendar |= 1;
  }
  JvmEnum *type = lookup(j->types, owner);
  if (!type) {
    declare(j, &j->types, owner, format(j, "$jdkEnum%u", j->serial++));
    type = j->types;
    for (const char *p = names; *p;) {
      size_t n = strcspn(p, ",");
      const char *name = source_text(j->arena, p, n);
      declare(j, &type->members, name, NULL);
      type->members->steps = type->steps++;
      p += n;
      if (*p) {
        p++;
      }
    }
  }
  JvmEnum *member = lookup(type->members, field);
  if (member) {
    return format(j, "%s[%d]", type->type, member->steps);
  }
  if (!strcmp(field, "values") || !strcmp(field, "valueOf")) {
    return format(j, "%s_%s", type->type, field);
  }
  return NULL;
}

const char *jvm_enum_source(Jvm *j) {
  if (!j->types) {
    return NULL;
  }
  Output out = {.arena = j->arena};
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
  for (JvmEnum *type = j->types; type; type = type->next) {
    const char *id = type->type;
    const char *kind = time_enum_type(type->name) ? "$TimeEnum" : "$JdkEnum";
    /* Preserve enum identity across structurally typed callback parameters. */
    const char *marker = sdk_metadata(j->arena, j->root, 'M', type->name);
    if (marker) {
      kind = format(j, "%sValue", id);
      write_word(&out,
                 format(j,
                        "class %s extends $JdkEnum { constructor(n:string,i:number) "
                        "{ super(n,i); } %s():void {} }",
                        kind, marker));
    }
    write_word(&out, format(j, "const %s: %s[] = [];", id, kind));
    for (JvmEnum *m = type->members; m; m = m->next) {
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
  return out.buffer;
}

const char *jvm_calendar(Jvm *j, int epoch_only) {
  if (epoch_only) {
    return format(j, "%s%s%s}%sreturn new $Calendar(days,s,n);}", calendar_text,
                  epoch_fields, calendar_epoch, calendar_instant);
  }
  const char *calendar = format(
      j, "%s%s%s%s%s%s%s%s%s%s%s%s%s", calendar_text, calendar_fields, calendar_epoch,
      calendar_zones, calendar_hash, calendar_dates, calendar_arithmetic,
      calendar_temporal, calendar_comparison, calendar_parsing, calendar_instant,
      calendar_instant_civil, calendar_factories);
  const char *months = jvm_enum_member(j, "java.time.Month", "values");
  const char *days = jvm_enum_member(j, "java.time.DayOfWeek", "values");
  const char *units = jvm_enum_member(j, "java.time.temporal.ChronoUnit", "valueOf");
  const char *iso = jvm_enum_member(j, "java.time.chrono.IsoEra", "values");
  const char *roc = jvm_enum_member(j, "java.time.chrono.MinguoEra", "values");
  const char *thai = jvm_enum_member(j, "java.time.chrono.ThaiBuddhistEra", "values");
  const char *fields = jvm_enum_member(j, "java.time.temporal.ChronoField", "valueOf");
  const char *hijrah = jvm_enum_member(j, "java.time.chrono.HijrahEra", "values");
  const char *styles = jvm_enum_member(j, "java.time.format.TextStyle", "values");
  const char *resolver =
      (j->calendar & 32)
          ? jvm_enum_member(j, "java.time.format.ResolverStyle", "valueOf")
          : NULL;
  return format(
      j,
      "function $textStyles():any[]{return %s();} %s "
      "function $months():any[]{return %s();} function $weekdays():any[]{return %s();} "
      "function $chronoUnit(n:string):any{return %s(n);} "
      "function $eraValues(s:number):any[]{return s===0?%s():s<0?%s():%s();} "
      "function $chronoField(n:string):any{return %s(n);} function "
      "$hijrahEras():any[]{return %s();} %s %s %s %s %s %s %s %s %s %s %s",
      styles,
      resolver ? format(j, "function $resolveStyle(n:string):any{return %s(n);} %s",
                        resolver, time_format_support)
               : "",
      months, days, units, iso, roc, thai, fields, hijrah, time_field_support,
      chronology_support, calendar, zoned_support, japanese_support,
      (j->calendar & 64) ? hijrah_support : "",
      (j->calendar & 2) ? "function $currentZone():any{if($userZone!=null)return "
                          "$userZone.toZoneId();return $systemOffset();}"
                        : "function $currentZone():any{return $systemOffset();}",
      j->amounts ? "" : jvm_amount_support, (j->calendar & 2) ? util_time_support : "",
      (j->calendar & 4) ? date_format_support : "",
      (j->calendar & 8) ? message_format_support : "");
}

const char *jvm_calendar_source(Source *source, const char *root) {
  if (!root || !*root) {
    source_error(source, 0, "calendar conversions require the compiler root");
  }
  Jvm j = {.arena = source->arena, .root = root, .calendar = 1};
  const char *body = jvm_calendar(&j, 0);
  return format(&j,
                "%simport {java_epoch as $epoch,java_civil as $civil,java_month_length "
                "as $monthLength} from \"%s/src/compiler/shared/jvm/calendar.c\"; %s  ",
                jvm_enum_source(&j), root, body);
}

const char *const *jvm_network_sources(void) {
  static const char *const parts[] = {jvm_network_value_support, jvm_java_point_support,
                                      jvm_java_text_support,     jvm_pipeline_support,
                                      jvm_builder_support,       NULL};
  return parts;
}
