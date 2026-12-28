#ifndef ZIRAN_C99_TIME64_H
#define ZIRAN_C99_TIME64_H
#include <stdint.h>
#include <time.h>
#include <errno.h>

/* Android's LP32 calendar API. The image already has wide calendar arithmetic,
 * but these entry points have their own static results and const inputs. */
typedef int64_t time64_t;
static struct tm __c_time64_date;
static char __c_time64_text[26];

static inline time64_t timegm64(const struct tm *date) {
  return __c_wall_seconds(date);
}

static inline struct tm *gmtime64_r(const time64_t *timer, struct tm *out) {
  time_t seconds = *timer;
  if (!__c_gmtime(&seconds, out)) {
    errno = EOVERFLOW;
    return NULL;
  }
  return out;
}

static inline struct tm *gmtime64(const time64_t *timer) {
  return gmtime64_r(timer, &__c_time64_date);
}

/* Bionic uses the early or late 28-year cycle of its 32-bit timezone rules.
 * Non-leap centuries shift the cycle, including January 1 crossings. */
static inline int __c_time64_zone_year(long year) {
  if (year >= 1971 && year <= 2037) {
    return (int)year;
  }
  long delta = year - 2000 - (year > 2000);
  long phase = year + 16 * (delta / 100 - delta / 400);
  if (year % 100 == 0 && year % 400 != 0) {
    phase += 11;
  }
  if ((year - 1) % 100 == 0 && (year - 1) % 400 != 0) {
    phase += 17;
  }
  int base = year < 1971 ? 1971 : 2010;
  return base + (int)(((phase - base) % 28 + 28) % 28);
}

#ifdef ZIRAN_C99_TIMEZONE_H
/* In the pinned LP32 tzcode, the first partial year (1901) has a
 * negative January adjustment. The explicit transition table starts one
 * year earlier in the unsigned 32-bit epoch and ends at INT32_MAX.
 * This applies only to POSIX rules. Named TZif files carry their own table. */
static inline zx_value __c_time64_rules(zx_value rules) {
  zx_value standard = __c_tz_get(rules, "standard");
  zx_value summer = __c_tz_get(rules, "summer");
  zx_value data = zxv_object(), at = zxv_array(), trans = zxv_array();
  int count = 0;
  for (int year = 1901; year <= 1902; year++) {
    double shift = 4294967296.0 - 365 * 86400;
    double start = shift + __c_tz_boundary(__c_tz_get(rules, "start"), year,
                                           __c_tz_field(standard, "offset"));
    double end = shift + __c_tz_boundary(__c_tz_get(rules, "end"), year,
                                         __c_tz_field(summer, "offset"));
    for (int i = 0; i < 2; i++) {
      int saving = (start < end) != i;
      double instant = saving ? start : end;
      if (instant <= INT32_MAX && start != end) {
        zxv_set(at, zxv_number(count), zxv_number(instant));
        zxv_set(trans, zxv_number(count), saving ? summer : standard);
        count++;
      }
    }
  }
  zxv_set(data, zxv_string("rules"), rules);
  zxv_set(data, zxv_string("at"), at);
  zxv_set(data, zxv_string("trans"), trans);
  zxv_set(data, zxv_string("before"), count ? standard : summer);
  return data;
}
#endif

static inline int __c_time64_resolve(time_t *seconds, struct tm *date, int inverse) {
#ifdef ZIRAN_C99_TIMEZONE_H
  __c_zone_refresh();
  timezone_t z = __c_process_zone;
  if (z && __c_tz_explicit(__c_tz_spec) &&
      !__c_tz_tz_missing(__c_tz_get(z->data, "summer"))) {
    struct __timezone_t view = *z;
    view.data = __c_time64_rules(z->data);
    int ok = 1;
    if (inverse) {
      *seconds = mktime_z(&view, date);
    } else {
      ok = localtime_rz(&view, seconds, date) != NULL;
    }
    z->names = view.names;
    if (ok) {
      __c_tz_observe(date);
    }
    return ok;
  }
#endif
  if (inverse) {
    *seconds = mktime(date);
    return 1;
  }
  return __c_localtime(seconds, date) != NULL;
}

static inline struct tm *localtime64_r(const time64_t *timer, struct tm *out) {
  time_t safe = *timer;
  if (*timer >= INT32_MIN && *timer <= INT32_MAX) {
    return __c_time64_resolve(&safe, out, 0) ? out : NULL;
  }
  struct tm utc;
  if (!gmtime64_r(timer, &utc)) {
    return NULL;
  }
  long year = utc.tm_year + 1900L;
  int mapped = __c_time64_zone_year(year);
  utc.tm_year = mapped - 1900;
  safe = __c_wall_seconds(&utc);
  if (!__c_time64_resolve(&safe, out, 0)) {
    return NULL;
  }
  long local_year = year + (out->tm_year + 1900L - mapped);
  if (local_year - 1900 < INT_MIN || local_year - 1900 > INT_MAX) {
    errno = EOVERFLOW;
    return NULL;
  }
  out->tm_year = (int)(local_year - 1900);
  if (out->tm_yday == 365 && __month_length(local_year, 1) == 28) {
    out->tm_yday--;
  }
  return out;
}

static inline struct tm *localtime64(const time64_t *timer) {
  return localtime64_r(timer, &__c_time64_date);
}

static inline time64_t mktime64(const struct tm *date) {
  struct tm local = *date;
  long year = date->tm_year + 1900L;
  int mapped = __c_time64_zone_year(year);
  local.tm_year = mapped - 1900;
  time_t stamp;
  __c_time64_resolve(&stamp, &local, 1);
  if (mapped == year) {
    return stamp;
  }
  return stamp + (__year_start(year) - __year_start(local.tm_year + 1900L)) * 86400L;
}

static inline time64_t timelocal64(const struct tm *date) {
  return mktime64(date);
}

static inline char *asctime64_r(const struct tm *date, char *out) {
  char day[4], month[4];
  if (date->tm_year > 8099 || (unsigned)date->tm_wday > 6 ||
      (unsigned)date->tm_mon > 11) {
    return NULL;
  }
  __time_field(day, 'a', date);
  __time_field(month, 'b', date);
  snprintf(out, 26, "%s %s%3d %.2d:%.2d:%.2d %d\n", day, month, date->tm_mday,
           date->tm_hour, date->tm_min, date->tm_sec, date->tm_year + 1900);
  return out;
}

static inline char *asctime64(const struct tm *date) {
  return asctime64_r(date, __c_time64_text);
}

static inline char *ctime64_r(const time64_t *timer, char *out) {
  struct tm date;
  return localtime64_r(timer, &date) ? asctime64_r(&date, out) : NULL;
}

static inline char *ctime64(const time64_t *timer) {
  struct tm *date = localtime64(timer);
  return date ? asctime64(date) : NULL;
}
#endif
