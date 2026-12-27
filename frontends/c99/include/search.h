#ifndef ZIRAN_SEARCH_H
#define ZIRAN_SEARCH_H
#include <string.h>

static inline void *lfind(const void *key, const void *array, size_t *count,
                          size_t size, int (*compare)(const void *, const void *)) {
  const unsigned char *p = array;
  for (size_t i = 0; i < *count; i++) {
    if (!compare(key, p)) {
      return (void *)p;
    }
    p += size;
  }
  return NULL;
}

static inline void *lsearch(const void *key, void *array, size_t *count, size_t size,
                            int (*compare)(const void *, const void *)) {
  void *found = lfind(key, array, count, size, compare);
  if (found) {
    return found;
  }
  unsigned char *end = (unsigned char *)array + *count * size;
  memcpy(end, key, size);
  (*count)++;
  return end;
}

/* Queue entries start with forward and backward pointers. Access just those
 * fields without assuming the layout or type of the rest of the entry. */
static inline void *__queue_link(void *entry, size_t field) {
  void *link;
  memcpy(&link, (unsigned char *)entry + field * sizeof(void *), sizeof(void *));
  return link;
}

static inline void __queue_set(void *entry, size_t field, void *link) {
  memcpy((unsigned char *)entry + field * sizeof(void *), &link, sizeof(void *));
}

static inline void insque(void *entry, void *prev) {
  void *next = prev ? __queue_link(prev, 0) : NULL;
  __queue_set(entry, 0, next);
  __queue_set(entry, 1, prev);
  if (prev) {
    __queue_set(prev, 0, entry);
  }
  if (next) {
    __queue_set(next, 1, entry);
  }
}

static inline void remque(void *entry) {
  void *next = __queue_link(entry, 0);
  void *prev = __queue_link(entry, 1);
  if (prev) {
    __queue_set(prev, 0, next);
  }
  if (next) {
    __queue_set(next, 1, prev);
  }
}
#endif
