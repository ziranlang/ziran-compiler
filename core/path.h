#ifndef ZIRAN_CORE_PATH_H
#define ZIRAN_CORE_PATH_H
#include <string.h>

static inline int ends(const char *s, const char *suffix) {
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && !strcmp(s + a - b, suffix);
}

#endif
