#ifndef ZIRAN_LIBGEN_H
#define ZIRAN_LIBGEN_H
#include <string.h>
#include <stdlib.h>

static inline const char *__c_path_span(const char *path, int directory,
                                        size_t *length) {
  *length = 1;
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
  *length = end - begin;
  return path + begin;
}

static inline int __c_path_part_r(const char *path, int directory, char *buf,
                                  size_t size) {
  size_t length;
  const char *part = __c_path_span(path, directory, &length);
  if (buf) {
    if (size) {
      size_t count = length < size ? length : size - 1;
      memmove(buf, part, count);
      buf[count] = 0;
    }
    if (length >= size) {
      errno = ERANGE;
      return -1;
    }
  }
  return (int)length;
}

static inline int basename_r(const char *path, char *buf, size_t size) {
  return __c_path_part_r(path, 0, buf, size);
}

static inline int dirname_r(const char *path, char *buf, size_t size) {
  return __c_path_part_r(path, 1, buf, size);
}

static inline char *__c_path_part(const char *path, int directory, char **slot) {
  size_t n;
  const char *part = __c_path_span(path, directory, &n);
  char *result = malloc(n + 1);
  if (!result) {
    errno = ENOMEM;
    return NULL;
  }
  memcpy(result, part, n);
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
