#ifndef ZIRAN_STRING_H
#define ZIRAN_STRING_H

#include <stddef.h>

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);

static inline int memcmp(const void *left, const void *right, size_t length) {
  const unsigned char *a = left, *b = right;
  size_t at = 0;
  /* Skip equal words. A load may start at any address. */
  while (length - at >= 8 && *(const unsigned long long *)(const void *)(a + at) ==
                                 *(const unsigned long long *)(const void *)(b + at)) {
    at += 8;
  }
  for (; at < length; at++) {
    if (a[at] != b[at]) {
      return a[at] < b[at] ? -1 : 1;
    }
  }
  return 0;
}

static inline char *strchr(const char *text, int value) {
  char byte = (char)value;
  while (*text != byte) {
    if (*text == 0) {
      return NULL;
    }
    text++;
  }
  return (char *)text;
}

static inline void *memchr(const void *p, int value, size_t n) {
  const unsigned char *s = p;
  for (size_t i = 0; i < n; i++) {
    if (s[i] == (unsigned char)value) {
      return (void *)(s + i);
    }
  }
  return NULL;
}

#define __unit char
#define __search int
#define __str(name) str##name
#include <__string_ops.h>

static char *__str_state;

static inline char *strtok(char *s, const char *sep) {
  return str_split(s, sep, &__str_state);
}

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE)
#include <__errors.h>
#else
static inline char *strerror(int code) {
  switch (code) {
  case 0:
    return "Success";
  case 12:
    return "Out of memory";
  case 28:
    return "No space left on device";
  case 33:
    return "Numerical argument out of domain";
  case 34:
    return "Numerical result out of range";
  case 84:
    return "Invalid byte sequence";
  case 90:
    return "Message too long";
  default:
    return "Unknown error";
  }
}
#endif

#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) || _POSIX_C_SOURCE >= 200809L ||  \
    _XOPEN_SOURCE >= 500
#include <__byte_dup.h>
#endif

#ifdef _GNU_SOURCE
#include <__byte_ext.h>
#include <__checked.h>
#endif

#ifdef _GNU_SOURCE
static inline char *__gnu_basename(const char *path) {
  const char *last = strrchr(path, '/');
  return (char *)(last ? last + 1 : path);
}
#ifndef basename
#define basename __gnu_basename
#endif
#endif
#endif
