#ifndef ZIRAN_C99_TIMEZONE_H
#define ZIRAN_C99_TIMEZONE_H
#include <stdlib.h>
#include <__tzif.h>

struct __c_zone_name {
  struct __c_zone_name *next;
  char text[256];
};

struct __timezone_t {
  zx_value data;
  struct __c_zone_name *names;
};
typedef struct __timezone_t *timezone_t;

static inline zx_value __c_tz_get(zx_value obj, const char *key) {
  return zxv_get(obj, zxv_string(key));
}

/* Calendar strings remain live across later conversions with this handle. */
static inline char *__c_tz_name(timezone_t z, zx_value type) {
  zx_value name = __c_tz_get(type, "name");
  int n = (int)zxv_length(name);
  if (n >= 256) {
    errno = EOVERFLOW;
    return NULL;
  }
  char buf[256];
  for (int i = 0; i < n; i++) {
    buf[i] = (char)zxv_char_code(name, i);
  }
  buf[n] = 0;
  for (struct __c_zone_name *it = z->names; it; it = it->next) {
    if (!strcmp(it->text, buf)) {
      return it->text;
    }
  }
  struct __c_zone_name *entry = malloc(sizeof *entry);
  if (!entry) {
    errno = ENOMEM;
    return NULL;
  }
  strcpy(entry->text, buf);
  entry->next = z->names;
  z->names = entry;
  return entry->text;
}

/* Explicit POSIX offsets and transition rules are self-contained. Keep
 * database lookup for names, including legacy IDs such as EST5EDT. */
static inline int __c_tz_explicit(const char *id) {
  if (!id) {
    return 0;
  }
  if (!*id || *id == '<' || strchr(id, ',') || strchr(id, ':')) {
    return 1;
  }
  const char *p = id;
  while ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')) {
    p++;
  }
  if (p - id < 3) {
    return 0;
  }
  if (*p == '+' || *p == '-') {
    p++;
  }
  if (*p < '0' || *p > '9') {
    return 0;
  }
  while (*p >= '0' && *p <= '9') {
    p++;
  }
  return !*p;
}

static inline timezone_t tzalloc(const char *id) {
  /* A null ID selects the system zone independently of the C image's TZ. */
  if (!id) {
    id = __c_inherited_value("TZ");
  }
  zx_value key = id ? zxv_string(*id ? id : "UTC0") : zxv_locale(8, zxv_array());
  if (!zxv_is_string(key)) {
    errno = ENOENT;
    return NULL;
  }
  zx_value bytes = zxv_undefined();
  if (!__c_tz_explicit(id)) {
    bytes = zxv_call1(zxv_native("time.zoneFile"), key);
  }
  int file = zxv_is_string(bytes);
  zx_value parsed = __zxv_protect_call(zxv_callback(__c_tz_parse), file ? bytes : key,
                                       zxv_boolean(file));
  if (!zxv_truth(zxv_get(parsed, zxv_number(0)))) {
    errno = ENOENT;
    return NULL;
  }
  timezone_t z = calloc(1, sizeof *z);
  if (!z) {
    errno = ENOMEM;
    return NULL;
  }
  z->data = zxv_get(parsed, zxv_number(1));
  return z;
}

static inline void tzfree(timezone_t z) {
  if (z) {
    while (z->names) {
      struct __c_zone_name *it = z->names;
      z->names = it->next;
      free(it);
    }
    z->data = zxv_undefined();
    free(z);
  }
}

static inline int __c_tz_dst(zx_value type) {
  zx_value saving = __c_tz_get(type, "saving");
  return zxv_truth(__c_tz_tz_missing(saving) ? __c_tz_get(type, "dst") : saving);
}

static inline struct tm *localtime_rz(timezone_t z, const time_t *timer,
                                      struct tm *out) {
  /* Reject instants beyond the struct tm year range before applying an offset. */
  if (*timer < (__year_start(INT_MIN + 1900L) - 8) * 86400L ||
      *timer > (__year_start(INT_MAX + 1901L) + 8) * 86400L) {
    errno = EOVERFLOW;
    return NULL;
  }
  zx_value type = __c_tz_type_at(z->data, *timer);
  int offset = __c_tz_field(type, "offset");
  time_t shifted = *timer + offset;
  if (!__c_gmtime(&shifted, out)) {
    errno = EOVERFLOW;
    return NULL;
  }
  out->tm_zone = __c_tz_name(z, type);
  out->tm_gmtoff = offset;
  out->tm_isdst = __c_tz_dst(type);
  return out->tm_zone ? out : NULL;
}

/* POSIX rules may switch twice within a day. Enumerate both declared
 * offsets and project each candidate back to the requested wall time. */
static inline int __c_tz_instants(timezone_t z, time_t wall, double *early,
                                  double *late) {
  zx_value rules = __c_tz_get(z->data, "rules");
  if (__c_tz_tz_missing(rules)) {
    rules = z->data;
    if (zxv_length(__c_tz_get(rules, "at")) ||
        __c_tz_tz_missing(__c_tz_get(rules, "summer"))) {
      return ziran_zone_instants(wall, __c_tz_zone_offset, &z->data, early, late);
    }
  }
  int count = 0;
  for (int i = 0; i < 2; i++) {
    int offset = __c_tz_field(__c_tz_get(rules, i ? "summer" : "standard"), "offset");
    time_t utc = wall - offset;
    if (__c_tz_zone_offset(&z->data, utc) == offset && (!count || utc != *early)) {
      if (!count || utc < *early) {
        *early = utc;
      }
      if (!count || utc > *late) {
        *late = utc;
      }
      count++;
    }
  }
  return count;
}

static inline time_t mktime_z(timezone_t z, struct tm *t) {
  time_t wall = __c_wall_seconds(t);
  double early, late;
  int count = __c_tz_instants(z, wall, &early, &late);
  struct tm result;
  time_t utc;
  for (int i = 0; i < count; i++) {
    utc = (time_t)(i ? late : early);
    if (!localtime_rz(z, &utc, &result)) {
      return -1;
    }
    if (t->tm_isdst < 0 || !!t->tm_isdst == result.tm_isdst) {
      *t = result;
      return utc;
    }
  }
  /* Bionic rejects a skipped wall time unless the caller supplied a side
   * of the transition. Normalize with that side's offset, then project it. */
  if (t->tm_isdst < 0) {
    return -1;
  }
  int dst = !!t->tm_isdst;
  zx_value side = __c_tz_type_at(z->data, wall - 86400);
  if (__c_tz_dst(side) != dst) {
    side = __c_tz_type_at(z->data, wall + 86400);
  }
  if (__c_tz_dst(side) != dst) {
    side = __c_tz_get(z->data, dst ? "summer" : "standard");
  }
  if (__c_tz_tz_missing(side)) {
    errno = EOVERFLOW;
    return -1;
  }
  utc = wall - __c_tz_field(side, "offset");
  if (!localtime_rz(z, &utc, &result)) {
    return -1;
  }
  *t = result;
  return utc;
}

timezone_t __c_process_zone;
int __c_tz_error;

struct __c_zone_names {
  char *text[2];
};
struct __c_zone_names __c_tz_names;

static inline struct __c_zone_names *__c_get_zone_names(void) {
  if (!__c_tz_names.text[0]) {
    __c_tz_names.text[0] = "";
    __c_tz_names.text[1] = "";
  }
  return &__c_tz_names;
}

#define tzname (__c_get_zone_names()->text)
char *__c_tz_spec;
int daylight;
long timezone;

static inline void __c_zone_select(const char *id) {
  if (!__c_tz_error && __c_process_zone && id && __c_tz_spec &&
      !strcmp(id, __c_tz_spec)) {
    return;
  }
  char *spec = NULL;
  if (id) {
    spec = malloc(strlen(id) + 1);
    if (!spec) {
      __c_tz_error = ENOMEM;
      return;
    }
    strcpy(spec, id);
  }
  timezone_t z = tzalloc(spec);
  free(__c_tz_spec);
  __c_tz_spec = spec;
  __c_tz_error = z ? 0 : errno;
  tzfree(__c_process_zone);
  __c_process_zone = z;
  tzname[0] = "";
  tzname[1] = "";
  daylight = 0;
  timezone = 0;
  if (!z || (spec && !*spec)) {
    return;
  }
  zx_value standard = __c_tz_get(z->data, "standard"),
           summer = __c_tz_get(z->data, "summer");
  if (__c_tz_tz_missing(standard)) {
    zx_value trans = __c_tz_get(z->data, "trans");
    for (int i = (int)zxv_length(trans) - 1; i >= 0; i--) {
      zx_value type = zxv_get(trans, zxv_number(i));
      if (__c_tz_dst(type)) {
        if (__c_tz_tz_missing(summer)) {
          summer = type;
        }
      } else if (__c_tz_tz_missing(standard)) {
        standard = type;
      }
    }
    if (__c_tz_tz_missing(standard)) {
      standard = __c_tz_get(z->data, "before");
    }
  }
  tzname[0] = __c_tz_name(z, standard);
  timezone = -__c_tz_field(standard, "offset");
  if (!__c_tz_tz_missing(summer)) {
    daylight = 1;
    tzname[1] = __c_tz_name(z, summer);
  }
}

static inline void tzset(void) {
  __c_zone_select(getenv("TZ"));
}

/* localtime and mktime observe edits, including in-place putenv changes. */
static inline void __c_zone_refresh(void) {
  const char *id = getenv("TZ");
  if (id || __c_tz_spec || __c_tz_error) {
    __c_zone_select(id);
  }
}

static inline void __c_tz_observe(const struct tm *t) {
  if (t && t->tm_zone && t->tm_isdst >= 0) {
    tzname[!!t->tm_isdst] = (char *)t->tm_zone;
  }
}
#endif
