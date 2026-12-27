#ifndef ZIRAN_BYTE_EXT_H
#define ZIRAN_BYTE_EXT_H
#include <ctype.h>

void *__c_malloc(size_t);
#define __unit char
#define __ordinal unsigned char
#define __str(name) str##name
#define __end(name) stp##name
#include "__string_ext.h"

static inline char *strndup(const char *s, size_t n) {
  return str_duplicate(s, strnlen(s, n));
}

static inline char *strchrnul(const char *s, int value) {
  while (*s && *s != (char)value) {
    s++;
  }
  return (char *)s;
}

static inline char *strcasestr(const char *s, const char *needle) {
  size_t n = strlen(needle);
  while (*s && strncasecmp(s, needle, n)) {
    s++;
  }
  return *s || !n ? (char *)s : NULL;
}

static inline char *strtok_r(char *s, const char *delim, char **state) {
  return str_split(s, delim, state);
}

static inline char *strsep(char **state, const char *delim) {
  char *s = *state;
  if (s) {
    char *end = s + strcspn(s, delim);
    if (*end) {
      *end = 0;
      *state = end + 1;
    } else {
      *state = NULL;
    }
  }
  return s;
}

static inline void *memccpy(void *dst, const void *src, int value, size_t n) {
  const unsigned char *s = src;
  unsigned char *d = dst;
  for (size_t i = 0; i < n; i++) {
    d[i] = s[i];
    if (d[i] == (unsigned char)value) {
      return d + i + 1;
    }
  }
  return NULL;
}

static inline void *mempcpy(void *dst, const void *src, size_t n) {
  memcpy(dst, src, n);
  return (unsigned char *)dst + n;
}

static inline void *memrchr(const void *buf, int value, size_t n) {
  const unsigned char *s = buf;
  while (n) {
    n--;
    if (s[n] == (unsigned char)value) {
      return (void *)(s + n);
    }
  }
  return NULL;
}

static inline void *memmem(const void *buf, size_t size, const void *needle, size_t n) {
  const unsigned char *s = buf;
  if (!n) {
    return (void *)buf;
  }
  while (size >= n) {
    if (!memcmp(s, needle, n)) {
      return (void *)s;
    }
    size--;
    s++;
  }
  return NULL;
}

static inline void *memset_explicit(void *dst, int value, size_t n) {
  volatile unsigned char *p = dst;
  for (size_t i = 0; i < n; i++) {
    p[i] = (unsigned char)value;
  }
  return dst;
}
#endif
