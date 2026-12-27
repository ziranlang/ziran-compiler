#ifndef ZIRAN_LIBGEN_H
#define ZIRAN_LIBGEN_H
#include <string.h>
#include <stdlib.h>

static inline char *__c_path_part(const char *path, int directory, char **slot) {
  if (!path || !*path) {
    return ".";
  }
  size_t end = strlen(path);
  while (end && path[end - 1] == '/') {
    end--;
  }
  if (!end) {
    return "/";
  }
  size_t begin = end;
  while (begin && path[begin - 1] != '/') {
    begin--;
  }
  if (directory) {
    if (!begin) {
      return ".";
    }
    while (begin && path[begin - 1] == '/') {
      begin--;
    }
    if (!begin) {
      return "/";
    }
    end = begin;
    begin = 0;
  }
  size_t n = end - begin;
  char *result = malloc(n + 1);
  if (!result) {
    errno = ENOMEM;
    return NULL;
  }
  memcpy(result, path + begin, n);
  result[n] = 0;
  free(*slot);
  *slot = result;
  return result;
}

static inline char *__posix_basename(const char *path) {
  static char *slot;
  return __c_path_part(path, 0, &slot);
}

static inline char *dirname(const char *path) {
  static char *slot;
  return __c_path_part(path, 1, &slot);
}

#undef basename
#define basename __posix_basename
#endif
