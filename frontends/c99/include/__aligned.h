#ifndef ZIRAN_C99_ALIGNED_H
#define ZIRAN_C99_ALIGNED_H
#include <errno.h>
#include <stdint.h>

/* An aligned address can point inside a ZX allocation. Only these blocks
 * need a mapping back to their base. Never inspect bytes before arbitrary
 * pointers, including UTF-8 buffers returned directly by ZX. */
struct __c_aligned_block {
  void *user;
  size_t size;
  struct __c_aligned_block *next;
};

struct __c_aligned_index {
  size_t count;
  struct __c_aligned_block *bucket[64];
};
struct __c_aligned_index *__c_aligned_blocks;

static inline struct __c_aligned_block **__c_aligned_slot(const void *p) {
  uintptr_t address = (uintptr_t)p;
  size_t key = ((address >> 4) ^ (address >> 11) ^ (address >> 18)) & 63;
  struct __c_aligned_block **slot = &__c_aligned_blocks->bucket[key];
  while (*slot && (*slot)->user != p) {
    slot = &(*slot)->next;
  }
  return slot;
}

static inline void *__c_aligned_allocate(size_t alignment, size_t size) {
  if (alignment < 16) {
    alignment = 16;
  }
  size_t extra = sizeof(struct __c_aligned_block) + alignment - 1;
  if (size > (size_t)-1 - extra) {
    return NULL;
  }
  struct __c_aligned_block *base = __c_malloc(extra + size);
  if (!base) {
    return NULL;
  }
  if (!__c_aligned_blocks) {
    __c_aligned_blocks = __c_calloc(1, sizeof *__c_aligned_blocks);
    if (!__c_aligned_blocks) {
      __c_free(base);
      return NULL;
    }
  }
  unsigned char *p = (unsigned char *)(base + 1);
  base->user = p + ((-(uintptr_t)p) & (alignment - 1));
  base->size = size;
  struct __c_aligned_block **slot = __c_aligned_slot(base->user);
  base->next = NULL;
  *slot = base;
  __c_aligned_blocks->count++;
  return base->user;
}

static inline void __c_aligned_release(struct __c_aligned_block **slot) {
  struct __c_aligned_block *base = *slot;
  *slot = base->next;
  __c_free(base);
  if (!--__c_aligned_blocks->count) {
    __c_free(__c_aligned_blocks);
    __c_aligned_blocks = NULL;
  }
}

static inline void free(void *p) {
  if (__c_aligned_blocks) {
    struct __c_aligned_block **slot = __c_aligned_slot(p);
    if (*slot) {
      __c_aligned_release(slot);
      return;
    }
  }
  __c_free(p);
}

void *memcpy(void *, const void *, size_t);

static inline void *realloc(void *p, size_t size) {
  if (__c_aligned_blocks) {
    struct __c_aligned_block **slot = __c_aligned_slot(p);
    if (*slot) {
      void *result = NULL;
      if (size) {
        result = __c_malloc(size);
        if (!result) {
          errno = ENOMEM;
          return NULL;
        }
        size_t old = (*slot)->size;
        memcpy(result, p, size < old ? size : old);
      }
      __c_aligned_release(slot);
      return result;
    }
  }
  return __c_realloc(p, size);
}

static inline void *aligned_alloc(size_t alignment, size_t size) {
  if (!alignment || (alignment & (alignment - 1)) || (size & (alignment - 1))) {
    errno = EINVAL;
    return NULL;
  }
  void *p = __c_aligned_allocate(alignment, size);
  if (!p) {
    errno = ENOMEM;
  }
  return p;
}

static inline int posix_memalign(void **result, size_t alignment, size_t size) {
  if (alignment < sizeof(void *) || (alignment & (alignment - 1))) {
    return EINVAL;
  }
  void *p = __c_aligned_allocate(alignment, size);
  if (!p) {
    return ENOMEM;
  }
  *result = p;
  return 0;
}
#endif
