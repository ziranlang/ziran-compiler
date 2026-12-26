#include "source.h"
#include <stdlib.h>
#include <string.h>

struct Allocation {
  Allocation *next;
  size_t used, capacity;
  max_align_t alignment;
  unsigned char data[];
};

void *source_alloc(Arena *arena, size_t size) {
  size_t align = _Alignof(max_align_t);
  if (size > SIZE_MAX - align - sizeof(Allocation)) {
    zx_error("source size overflow");
  }
  size = (size + align - 1) & ~(align - 1);
  Allocation *p = arena->allocations;
  if (!p || size > p->capacity - p->used) {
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
    p->capacity = capacity;
    Allocation **link = dedicated && arena->allocations ? &arena->allocations->next
                                                        : &arena->allocations;
    p->next = *link;
    *link = p;
  }
  void *result = p->data + p->used;
  p->used += size;
  return result;
}

char *source_text(Arena *arena, const char *text, size_t length) {
  char *p = source_alloc(arena, length + 1);
  memcpy(p, text, length);
  return p;
}

void source_free(Arena *arena) {
  arena->positions = NULL;
  arena->diagnostics = NULL;
  arena->diagnostic_count = 0;
  while (arena->allocations) {
    Allocation *p = arena->allocations;
    arena->allocations = p->next;
    free(p);
  }
}
