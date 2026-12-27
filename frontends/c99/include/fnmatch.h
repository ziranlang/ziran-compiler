#ifndef ZIRAN_C99_LIBC_FNMATCH_H
#define ZIRAN_C99_LIBC_FNMATCH_H
#include <ctype.h>
#include <wctype.h>
#define FNM_NOMATCH 1
#define FNM_NOSYS 2
#define FNM_NOESCAPE 1
#define FNM_PATHNAME 2
#define FNM_PERIOD 4
#define FNM_LEADING_DIR 8
#define FNM_CASEFOLD 16
#define FNM_IGNORECASE FNM_CASEFOLD
#define FNM_FILE_NAME FNM_PATHNAME

static inline int __c_fn_fold(unsigned char c, int flags) {
  return flags & FNM_CASEFOLD ? tolower(c) : c;
}

static inline int __c_fn_char(const char **cursor, int flags) {
  const char *p = *cursor;
  if (*p == '\\' && p[1] && !(flags & FNM_NOESCAPE)) {
    p++;
  }
  *cursor = p + 1;
  return __c_fn_fold(*p, flags);
}

/* Leave the pattern cursor alone if an opening bracket has no closing mate. */
static inline int __c_fn_set(const char **cursor, int raw, int flags) {
  int value = __c_fn_fold(raw, flags);
  const char *p = *cursor + 1;
  int invert = *p == '!' || *p == '^';
  p += invert;
  int hit = 0;
  do {
    if (!*p) {
      return -1;
    }
    if ((flags & FNM_PATHNAME) && *p == '/') {
      return -1;
    }
    if (*p == '[' && p[1] == ':') {
      char name[16];
      size_t n = 0;
      while (n < sizeof name - 1 && isalpha((unsigned char)p[n + 2])) {
        name[n] = p[n + 2];
        n++;
      }
      name[n] = 0;
      if (p[n + 2] == ':' && p[n + 3] == ']') {
        wctype_t type = wctype(name);
        if (type) {
          /* Bionic folds the class name, not the input to iswctype. */
          if ((flags & FNM_CASEFOLD) && type == wctype("upper")) {
            type = wctype("lower");
          }
          if (iswctype(raw, type)) {
            hit = 1;
          }
          p += n + 4;
          continue;
        }
      }
    }
    int first = __c_fn_char(&p, flags);
    if ((flags & FNM_PATHNAME) && first == '/') {
      return -1;
    }
    if (*p == '-' && p[1] && p[1] != ']') {
      p++;
      int last = __c_fn_char(&p, flags);
      if (first <= value && value <= last) {
        hit = 1;
      }
    } else if (first == value) {
      hit = 1;
    }
  } while (*p != ']');
  *cursor = p + 1;
  return hit != invert;
}

/* Retrying only the most recent star avoids recursive wildcard expansion. */
static inline int fnmatch(const char *pattern, const char *name, int flags) {
  const char *p = pattern, *s = name, *star = 0, *retry = 0;
  int paths = flags & FNM_PATHNAME;
  for (;;) {
    if (!*p && (!*s || (*s == '/' && (s != name || star) && (flags & FNM_LEADING_DIR) &&
                        (paths || !star)))) {
      return 0;
    }
    int hidden =
        (flags & FNM_PERIOD) && *s == '.' && (s == name || (paths && s[-1] == '/'));
    if (*p == '*' && !hidden) {
      while (*p == '*') {
        ++p;
      }
      star = p;
      retry = s;
      continue;
    }
    int matched = 0, ordinary = *s && !(paths && *s == '/') && !hidden;
    if (*s && *p && *p != '*') {
      int c = __c_fn_fold(*s, flags);
      if (*p == '?') {
        p++;
        matched = ordinary;
      } else {
        int set = *p == '[' ? __c_fn_set(&p, (unsigned char)*s, flags) : -1;
        matched = set < 0 ? __c_fn_char(&p, flags) == c : ordinary && set;
      }
    }
    if (matched) {
      if (paths && *s == '/') {
        star = 0;
      }
      s++;
      continue;
    }
    if (!star || !*retry || (paths && *retry == '/')) {
      return FNM_NOMATCH;
    }
    p = star;
    s = ++retry;
  }
}
#endif
