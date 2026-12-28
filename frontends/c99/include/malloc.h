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

/* The LP32 Bionic exports align to the host page size. Only pvalloc
   rounds the usable length, with a minimum allocation of one page. */
static inline void *__c_page_alloc(size_t size, int round_size) {
  long value = __c_conf_value(0);
  if (value <= 0) {
    return NULL;
  }
  size_t page = (size_t)value;
  if (round_size) {
    if (size > (size_t)-1 - (page - 1)) {
      errno = ENOMEM;
      return NULL;
    }
    size = size ? (size + page - 1) & ~(page - 1) : page;
  }
  return memalign(page, size);
}

static inline void *valloc(size_t size) {
  return __c_page_alloc(size, 0);
}

static inline void *pvalloc(size_t size) {
  return __c_page_alloc(size, 1);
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
