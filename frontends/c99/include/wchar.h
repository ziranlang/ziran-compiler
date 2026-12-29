#ifndef ZIRAN_WCHAR_H
#define ZIRAN_WCHAR_H
#include <__wide.h>
#include <__multibyte.h>
#include <string.h>
#include <__wide_io.h>

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE)
#include <wctype.h>

static inline int wcwidth(wchar_t c) {
  return !c ? 0 : iswprint(c) ? 1 : -1;
}

static inline int wcswidth(const wchar_t *s, size_t limit) {
  int width = 0;
  for (size_t i = 0; i < limit && s[i]; i++) {
    int columns = wcwidth(s[i]);
    if (columns < 0) {
      return -1;
    }
    width += columns;
  }
  return width;
}
#endif

static inline size_t wcslen(const wchar_t *s) {
  size_t n = 0;
  while (s[n]) {
    n++;
  }
  return n;
}

static inline int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i]) {
      return a[i] < b[i] ? -1 : 1;
    }
    if (!a[i]) {
      break;
    }
  }
  return 0;
}

static inline int wcscmp(const wchar_t *a, const wchar_t *b) {
  return wcsncmp(a, b, (size_t)-1);
}

static inline wchar_t *wcschr(const wchar_t *s, wchar_t value) {
  while (*s != value) {
    if (!*s) {
      return NULL;
    }
    s++;
  }
  return (wchar_t *)s;
}

#define __unit wchar_t
#define __search wchar_t
#define __str(name) wcs##name
#include <__string_ops.h>

static inline wchar_t *wcstok(wchar_t *s, const wchar_t *sep, wchar_t **state) {
  return wcs_split(s, sep, state);
}

static inline wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) {
  return memcpy(d, s, n * sizeof(wchar_t));
}

static inline wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) {
  return memmove(d, s, n * sizeof(wchar_t));
}

static inline wchar_t *wmemset(wchar_t *d, wchar_t value, size_t n) {
  for (size_t i = 0; i < n; i++) {
    d[i] = value;
  }
  return d;
}

static inline int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i]) {
      return a[i] < b[i] ? -1 : 1;
    }
  }
  return 0;
}

static inline wchar_t *wmemchr(const wchar_t *s, wchar_t value, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s[i] == value) {
      return (wchar_t *)(s + i);
    }
  }
  return NULL;
}

#define __unit wchar_t
#define __convert(name) wcs##name
#include <__strto.h>

#ifdef _GNU_SOURCE
#define __unit wchar_t
#define __str(name) wcs##name
#define __end(name) wcp##name
#include "__string_dup.h"

#define __unit wchar_t
#define __ordinal wchar_t
#define __str(name) wcs##name
#include "__string_ext.h"

static inline wchar_t *wmempcpy(wchar_t *dst, const wchar_t *src, size_t n) {
  wmemcpy(dst, src, n);
  return dst + n;
}
#endif

#ifdef _GNU_SOURCE
static inline size_t mbsrtowcs_l(wchar_t *dst, const char **src, size_t n,
                                 mbstate_t *state, locale_t loc) {
  return mbsrtowcs(dst, src, n, state);
}

static inline size_t wcsrtombs_l(char *dst, const wchar_t **src, size_t n,
                                 mbstate_t *state, locale_t loc) {
  return wcsrtombs(dst, src, n, state);
}
#endif
#endif
