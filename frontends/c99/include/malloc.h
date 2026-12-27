#ifndef ZIRAN_MALLOC_H
#define ZIRAN_MALLOC_H
#include <stdlib.h>
#include <errno.h>

static inline void *reallocarray(void *p, size_t count, size_t size) {
  if (size && count > (size_t)-1 / size) {
    errno = ENOMEM;
    return NULL;
  }
  void *result = realloc(p, count * size);
  if (!result && count && size) {
    errno = ENOMEM;
  }
  return result;
}
#endif
