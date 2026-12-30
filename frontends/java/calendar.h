#include "chronology.h"
#include "hijrah.h"
#include "japanese_time.h"
#include "zoned_time.h"
#include "util_time.h"
#include "time_fields.h"

/* java.time immutable components. Keep seconds and nanos separate to preserve
 * nanosecond differences across day and offset boundaries. */
static const char *calendar_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !token_is(&j->l, "new") &&
       !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  const char *util = util_time_call(j);
  if (util || token_is(&j->l, "new")) {
    return util;
  }
  const char *zoned = zoned_time_call(j);
  if (zoned) {
    return zoned;
  }
  const char *field = time_field_call(j);
  if (field) {
    return field;
  }
  const char *lunar = hijrah_call(j);
  if (lunar) {
    return lunar;
  }
  const char *jp = japanese_call(j);
  if (jp) {
    return jp;
  }
  const char *chrono = chronology_call(j);
  if (chrono) {
    return chrono;
  }
  for (int period = 0; period < 2; period++) {
    Lexer look;
    const char *owner = period ? "java.time.Period" : "java.time.Duration";
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    if (!strcmp(name, "ZERO")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->amounts = 1;
      j->calendar |= 1;
      write_word(j, period ? "$zeroPeriod" : "$zeroDuration");
      return owner;
    }
    if (!token_is(&look, "(")) {
      continue;
    }
    int common = !strcmp(name, "parse") || !strcmp(name, "of") ||
                 !strcmp(name, "between") || !strcmp(name, "ofDays") ||
                 !strcmp(name, "from");
    int extra = period ? (!strcmp(name, "ofWeeks") || !strcmp(name, "ofMonths") ||
                          !strcmp(name, "ofYears"))
                       : (!strcmp(name, "ofHours") || !strcmp(name, "ofSeconds") ||
                          !strcmp(name, "ofMinutes") || !strcmp(name, "ofMillis") ||
                          !strcmp(name, "ofNanos"));
    if (!common && !extra) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->amounts = 1;
    j->calendar |= 1;
    write_word(j, period ? "$period" : "$duration");
    argument_list(j, format(j, "'%s'", name));
    return owner;
  }
  const char *types[] = {"Year",       "YearMonth",     "MonthDay",   "LocalDate",
                         "LocalTime",  "LocalDateTime", "OffsetTime", "OffsetDateTime",
                         "ZoneOffset", "Instant",       NULL};
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (name && i >= 4 &&
        (!strcmp(name, "MIN") || !strcmp(name, "MAX") ||
         (i == 4 && (!strcmp(name, "NOON") || !strcmp(name, "MIDNIGHT"))) ||
         (i == 8 && !strcmp(name, "UTC")) || (i == 9 && !strcmp(name, "EPOCH")))) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, format(j, "$calendarLimit('%s','%s')", types[i], name));
      return owner;
    }
    if (name && i == 3 &&
        (!strcmp(name, "MIN") || !strcmp(name, "MAX") || !strcmp(name, "EPOCH"))) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, format(j, "$date%s", name));
      return owner;
    }
    if (!token_is(&look, "(")) {
      continue;
    }
    if (name && i == 0 && !strcmp(name, "isLeap")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, "$isLeap");
      arguments(j);
      return "boolean";
    }
    if (!name || (strcmp(name, "now") && strcmp(name, "ofEpochMilli") &&
                  strcmp(name, "ofInstant") && strcmp(name, "parse") &&
                  strcmp(name, "ofTotalSeconds") && strcmp(name, "ofEpochSecond") &&
                  strcmp(name, "ofHoursMinutesSeconds") && strcmp(name, "of") &&
                  strcmp(name, "from") && strcmp(name, "ofEpochDay") &&
                  strcmp(name, "ofNanoOfDay") && strcmp(name, "ofSecondOfDay") &&
                  strcmp(name, "ofYearDay") && strcmp(name, "ofHours") &&
                  strcmp(name, "ofHoursMinutes"))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    if (i == 9 && (!strcmp(name, "ofEpochMilli") || !strcmp(name, "ofEpochSecond"))) {
      j->calendar |= JAVA_EPOCH_INSTANT;
      write_word(j, !strcmp(name, "ofEpochMilli") ? "$instantMillis" : "$instant");
      arguments(j);
      return owner;
    }
    j->calendar |= 1;
    write_word(j, "$calendar");
    argument_list(j, format(j, "'%s','%s'", types[i], name));
    return owner;
  }
  return NULL;
}

/* Instant methods taking temporal objects can be called through a parameter
 * even if the file never constructs a unit, zone, adjuster or field. Check
 * all selectors conservatively, including callers with erased receiver types. */
static int epoch_only(Java *j) {
  if (j->calendar != JAVA_EPOCH_INSTANT || j->sdk_enums || j->amounts) {
    return 0;
  }
  static const char *const extended[] = {
      "adjustInto",  "atOffset", "atZone", "get",   "getLong",
      "isSupported", "minus",    "plus",   "query", "range",
      "truncatedTo", "until",    "with"};
  Lexer scan = {.source = j->l.source, .java_literals = 1};
  lex_next(&scan);
  while (scan.token.kind != TOK_END) {
    if (token_take(&scan, ".") || token_take(&scan, ":")) {
      for (size_t i = 0; i < sizeof extended / sizeof *extended; ++i) {
        if (token_is(&scan, extended[i])) {
          return 0;
        }
      }
    } else {
      lex_next(&scan);
    }
  }
  return 1;
}

/* Reuse the enum objects emitted for explicit enum references so identity
 * comparisons also work for date fields and TemporalAmount.getUnits(). */
static const char *calendar_source(Java *j) {
  Jvm state = jvm_context(j);
  const char *source = jvm_calendar(&state, epoch_only(j));
  save_enums(j, &state);
  return source;
}
