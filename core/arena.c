#include "mapping.h"
#include <stdlib.h>
#include <string.h>

typedef struct SourceMapping {
  struct SourceMapping *next;
  const char *key, *bytes;
  size_t length;
  void (*release)(const char *, size_t);
} SourceMapping;

struct Allocation {
  Allocation *next;
  SourceMapping *mappings;
  size_t used, end, capacity;
  max_align_t alignment;
  unsigned char data[];
};

static void *allocate(Arena *arena, size_t size, int text) {
  size_t align = _Alignof(max_align_t);
  if (size > SIZE_MAX - align - sizeof(Allocation)) {
    zx_error("source size overflow");
  }
  if (!text) {
    size = (size + align - 1) & ~(align - 1);
  }
  Allocation *p = arena->allocations;
  if (!p || size > p->end - p->used) {
    /* Grow long-lived arenas gradually. Keep large standalone buffers out of
       the growth sequence so small requests can still use the current tail. */
    size_t capacity = 65536;
    if (p) {
      capacity = p->capacity < 1048576 ? p->capacity * 2 : 1048576;
    }
    int dedicated = size > capacity;
    if (dedicated) {
      capacity = size;
    }
    p = calloc(1, sizeof *p + capacity);
    if (!p) {
      zx_error("out of memory");
    }
    p->end = p->capacity = capacity;
    Allocation **link = dedicated && arena->allocations ? &arena->allocations->next
                                                        : &arena->allocations;
    /* Only the head holds the arena's mapping list. Dedicated blocks are
     * inserted behind it and leave ownership unchanged. */
    if (link == &arena->allocations && *link) {
      p->mappings = (*link)->mappings;
      (*link)->mappings = NULL;
    }
    p->next = *link;
    *link = p;
  }
  /* Pack token text from the other end. Short names need only their bytes
   * and a terminator, while objects growing from the front stay aligned. */
  if (text) {
    p->end -= size;
    return p->data + p->end;
  }
  void *result = p->data + p->used;
  p->used += size;
  return result;
}

void *source_alloc(Arena *arena, size_t size) {
  return allocate(arena, size, 0);
}

char *source_text_buffer(Arena *arena, size_t length) {
  if (length == SIZE_MAX) {
    zx_error("source size overflow");
  }
  return allocate(arena, length + 1, 1);
}

char *source_text(Arena *arena, const char *text, size_t length) {
  char *p = source_text_buffer(arena, length);
  memcpy(p, text, length);
  return p;
}

const char *source_mapping(Arena *arena, const char *key) {
  SourceMapping *head = arena->allocations ? arena->allocations->mappings : NULL;
  for (SourceMapping *m = head; m; m = m->next) {
    if (m->key == key) {
      return m->bytes;
    }
  }
  return NULL;
}

void source_keep_mapping(Arena *arena, const char *key, const char *bytes,
                         size_t length, void (*release)(const char *, size_t)) {
  SourceMapping *m = source_alloc(arena, sizeof *m);
  *m = (SourceMapping){arena->allocations->mappings, key, bytes, length, release};
  arena->allocations->mappings = m;
}

void source_free(Arena *arena) {
  SourceMapping *head = arena->allocations ? arena->allocations->mappings : NULL;
  for (SourceMapping *m = head; m; m = m->next) {
    m->release(m->bytes, m->length);
  }
  arena->positions = NULL;
  arena->diagnostics = NULL;
  arena->diagnostic_count = 0;
  while (arena->allocations) {
    Allocation *p = arena->allocations;
    arena->allocations = p->next;
    free(p);
  }
}
