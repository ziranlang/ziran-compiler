#ifndef ZIRAN_MALLOC_H
#define ZIRAN_MALLOC_H
#include <stdlib.h>
#include <errno.h>

size_t __c_allocation_size(const void *);

static inline size_t malloc_usable_size(const void *p) {
  if (!p) {
    return 0;
  }
  if (__c_aligned_blocks) {
    struct __c_aligned_block *block = *__c_aligned_slot(p);
    if (block) {
      return block->size;
    }
  }
  return __c_allocation_size(p);
}

/* Android rounds a non-power-of-two request up for memalign only. */
static inline void *memalign(size_t alignment, size_t size) {
  size_t power = 16;
  while (power < alignment) {
    if (power > ((size_t)-1) / 2) {
      errno = ENOMEM;
      return NULL;
    }
    power *= 2;
  }
  void *p = __c_aligned_allocate(power, size);
  if (!p) {
    errno = ENOMEM;
  }
  return p;
}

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
