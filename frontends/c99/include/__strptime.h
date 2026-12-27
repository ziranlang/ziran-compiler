#ifndef ZIRAN_C99_STRPTIME_H
#define ZIRAN_C99_STRPTIME_H
#include <ctype.h>
#include <strings.h>

/* Track fields supplied by this parse separately from the caller's values.
 * In particular a date can supply the ordinal day or the month and day. */
struct __c_parse_date {
  int year, month, day, ordinal, weekday, century, short_year;
};

/* Consume another digit only while the prefix can begin a number in range.
 * This leaves the first nonmatching byte in place for the next directive. */
static inline int __c_date_number(const char **text, int min, int max) {
  const char *p = *text;
  if (!isdigit(*p)) {
    return -1;
  }
  int value = 0, limit = max;
  do {
    value = value * 10 + *p++ - '0';
    limit /= 10;
  } while (limit && value <= max / 10 && isdigit(*p));
  if (value < min || value > max) {
    return -1;
  }
  *text = p;
  return value;
}

static inline int __c_date_word(const char **text, int day) {
  struct tm t = {0};
  char name[64];
  for (int i = 0; i < (day ? 7 : 12); i++) {
    if (day) {
      t.tm_wday = i;
    } else {
      t.tm_mon = i;
    }
    int n = __time_field(name, day ? 'A' : 'B', &t);
    if (!strncasecmp(*text, name, 3)) {
      *text += !strncasecmp(*text, name, n) ? n : 3;
      return i;
    }
  }
  return -1;
}

static inline const char *__c_date_offset(const char *p, struct tm *t) {
  while (isspace(*p)) {
    p++;
  }
  if (*p == '+' || *p == '-') {
    int sign = *p++ == '-' ? -1 : 1;
    if (!isdigit(p[0]) || !isdigit(p[1])) {
      return NULL;
    }
    int hour = (p[0] - '0') * 10 + p[1] - '0', minute = 0;
    p += 2;
    if (*p == ':') {
      p++;
    }
    if (isdigit(*p)) {
      if (!isdigit(p[1])) {
        return NULL;
      }
      minute = (p[0] - '0') * 10 + p[1] - '0';
      p += 2;
    }
    t->tm_gmtoff = sign * (3600 * hour + 60 * minute);
    t->tm_isdst = 0;
    t->tm_zone = NULL;
    return p;
  }
  int n = *p == 'Z' ? 1 : !strncmp(p, "UT", 2) ? 2 : !strncmp(p, "GMT", 3) ? 3 : 0;
  if (n) {
    t->tm_gmtoff = 0;
    t->tm_isdst = 0;
    t->tm_zone = "UTC";
    return p + n;
  }
  static const char *zones[] = {"EST", "CST", "MST", "PST", "EDT", "CDT", "MDT", "PDT"};
  for (int i = 0; i < 8; i++) {
    if (!strncasecmp(p, zones[i], 3)) {
      t->tm_zone = zones[i];
      t->tm_gmtoff = (-5 - i % 4 + i / 4) * 3600;
      if (i >= 4) {
        t->tm_isdst = 1;
      }
      return p + 3;
    }
  }
  return NULL;
}

static inline const char *__c_date_zone(const char *p, struct tm *t) {
  if (!strncmp(p, "GMT", 3)) {
    t->tm_zone = "GMT";
    t->tm_gmtoff = 0;
    t->tm_isdst = 0;
    return p + 3;
  }
  tzset();
  for (int i = 0; i < 2; i++) {
    if (!tzname[i]) {
      continue;
    }
    int n = strlen(tzname[i]);
    if (!strncasecmp(p, tzname[i], n)) {
      t->tm_zone = tzname[i];
      t->tm_isdst = i;
      t->tm_gmtoff = -timezone;
      if (i && daylight && __c_process_zone) {
        zx_value summer = __c_tz_get(__c_process_zone->data, "summer");
        if (!__c_tz_tz_missing(summer)) {
          t->tm_gmtoff = __c_tz_field(summer, "offset");
        }
      }
      return p + n;
    }
  }
  return NULL;
}

static inline const char *__c_date_pattern(int spec) {
  switch (spec) {
  case 'c':
    return "%a %b %e %H:%M:%S %Y";
  case 'x':
  case 'D':
    return "%m/%d/%y";
  case 'X':
  case 'T':
    return "%H:%M:%S";
  case 'F':
    return "%Y-%m-%d";
  case 'R':
    return "%H:%M";
  case 'r':
    return "%I:%M:%S %p";
  }
  return NULL;
}

static inline const char *__c_date_read(const char *p, const char *fmt, struct tm *t,
                                        struct __c_parse_date *seen) {
  while (*fmt) {
    int spec = *fmt++;
    if (isspace(spec)) {
      while (isspace(*p)) {
        p++;
      }
      continue;
    }
    if (spec != '%') {
      if (*p != spec) {
        return NULL;
      }
      p++;
      continue;
    }
    spec = *fmt++;
    if (spec == 'E' || spec == 'O') {
      const char *allowed = spec == 'E' ? "cCxXyY" : "deHImMSuUVwWy";
      spec = *fmt++;
      if (!spec || !strchr(allowed, spec)) {
        return NULL;
      }
    }
    const char *pattern = __c_date_pattern(spec);
    if (pattern) {
      p = __c_date_read(p, pattern, t, seen);
      if (!p) {
        return NULL;
      }
      continue;
    }
    int value;
    switch (spec) {
    case '%':
      if (*p != '%') {
        return NULL;
      }
      p++;
      break;
    case 'n':
    case 't':
      while (isspace(*p)) {
        p++;
      }
      break;
    case 'Y':
      value = __c_date_number(&p, 0, 9999);
      if (value < 0) {
        return NULL;
      }
      t->tm_year = value - 1900;
      seen->year = 1;
      seen->short_year = -1;
      break;
    case 'C':
      value = __c_date_number(&p, 0, 99);
      if (value < 0) {
        return NULL;
      }
      seen->century = value;
      break;
    case 'y':
      value = __c_date_number(&p, 0, 99);
      if (value < 0) {
        return NULL;
      }
      seen->short_year = value;
      seen->year = 1;
      break;
    case 'j':
      value = __c_date_number(&p, 1, 366);
      if (value < 0) {
        return NULL;
      }
      t->tm_yday = value - 1;
      seen->ordinal = 1;
      break;
    case 'A':
    case 'a':
    case 'w':
    case 'u':
      value = spec == 'u'   ? __c_date_number(&p, 1, 7)
              : spec == 'w' ? __c_date_number(&p, 0, 6)
                            : __c_date_word(&p, 1);
      if (value < 0) {
        return NULL;
      }
      t->tm_wday = value % 7;
      seen->weekday = 1;
      break;
    case 'B':
    case 'b':
    case 'h':
    case 'm':
      value = spec == 'm' ? __c_date_number(&p, 1, 12) - 1 : __c_date_word(&p, 0);
      if (value < 0) {
        return NULL;
      }
      t->tm_mon = value;
      seen->month = 1;
      break;
    case 'd':
    case 'e':
      if (spec == 'e' && *p == ' ') {
        p++;
      }
      value = __c_date_number(&p, 1, 31);
      if (value < 0) {
        return NULL;
      }
      t->tm_mday = value;
      seen->day = 1;
      break;
    case 'I':
    case 'l':
    case 'H':
    case 'k':
      value = spec == 'I' || spec == 'l' ? __c_date_number(&p, 1, 12)
                                         : __c_date_number(&p, 0, 23);
      if (value < 0) {
        return NULL;
      }
      t->tm_hour = value;
      break;
    case 'M':
    case 'S':
      value = __c_date_number(&p, 0, spec == 'M' ? 59 : 60);
      if (value < 0) {
        return NULL;
      }
      if (spec == 'M') {
        t->tm_min = value;
      } else {
        t->tm_sec = value;
      }
      break;
    case 'p':
      if (t->tm_hour > 12) {
        return NULL;
      }
      if (!strncasecmp(p, "am", 2)) {
        t->tm_hour %= 12;
      } else if (!strncasecmp(p, "pm", 2)) {
        t->tm_hour = t->tm_hour % 12 + 12;
      } else {
        return NULL;
      }
      p += 2;
      break;
    /* Bionic consumes week and ISO week-year input without deriving a date. */
    case 'U':
    case 'W':
    case 'V':
    case 'g':
      if (__c_date_number(&p, 0, spec == 'g' ? 99 : 53) < 0) {
        return NULL;
      }
      break;
    case 'G':
      if (!*p) {
        return NULL;
      }
      do {
        p++;
      } while (isdigit(*p));
      break;
    case 's': {
      char *end;
      errno = 0;
      long seconds = strtol(p, &end, 10);
      if (end == p || seconds < 0 || errno == ERANGE) {
        return NULL;
      }
      tzset();
      if (!__c_localtime(&seconds, t)) {
        return NULL;
      }
      p = end;
      break;
    }
    case 'z':
    case 'Z':
      p = spec == 'z' ? __c_date_offset(p, t) : __c_date_zone(p, t);
      if (!p) {
        return NULL;
      }
      break;
    default:
      return NULL;
    }
  }
  return p;
}

static inline char *strptime(const char *text, const char *fmt, struct tm *t) {
  struct __c_parse_date seen = {0};
  seen.century = 19;
  seen.short_year = -1;
  const char *end = __c_date_read(text, fmt, t, &seen);
  if (!end) {
    return NULL;
  }
  if (seen.short_year >= 0) {
    int century = seen.century + (seen.century == 19 && seen.short_year < 69);
    t->tm_year = (century - 19) * 100 + seen.short_year;
  }
  if (seen.year && (seen.ordinal || (seen.month && seen.day))) {
    long year = t->tm_year + 1900L;
    if (!seen.ordinal) {
      int d = t->tm_mday - 1;
      for (int i = 0; i < t->tm_mon; i++) {
        d += __month_length(year, i);
      }
      t->tm_yday = d;
    }
    if (!seen.weekday) {
      t->tm_wday = (int)(((__year_start(year) + t->tm_yday + 4) % 7 + 7) % 7);
    }
    int days = t->tm_yday;
    if (!seen.month) {
      int m = 0;
      while (m < 12 && days >= __month_length(year, m)) {
        days -= __month_length(year, m);
        m++;
      }
      t->tm_mon = m;
    } else if (!seen.day) {
      for (int i = 0; i < t->tm_mon; i++) {
        days -= __month_length(year, i);
      }
    }
    if (!seen.day) {
      t->tm_mday = days + 1;
    }
  }
  return (char *)end;
}

#ifdef _GNU_SOURCE
static inline char *strptime_l(const char *text, const char *fmt, struct tm *t,
                               locale_t locale) {
  return strptime(text, fmt, t);
}
#endif
#endif
