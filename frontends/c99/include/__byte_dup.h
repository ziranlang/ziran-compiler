#ifndef ZIRAN_BYTE_DUP_H
#define ZIRAN_BYTE_DUP_H

#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) || defined(ZIRAN_STRINGS_H) ||    \
    _POSIX_C_SOURCE >= 200809L || _XOPEN_SOURCE >= 700
#define __end(name) stp##name
#endif
#define __unit char
#define __str(name) str##name
#include <__string_dup.h>

/* Earlier X/Open profiles expose only the unbounded duplication function. */
#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) || defined(ZIRAN_STRINGS_H) ||    \
    _POSIX_C_SOURCE >= 200809L || _XOPEN_SOURCE >= 700
static inline char *strndup(const char *s, size_t n) {
  return str_duplicate(s, strnlen(s, n));
}
#endif
#endif
