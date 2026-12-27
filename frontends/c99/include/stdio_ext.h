#ifndef ZIRAN_STDIO_EXT_H
#define ZIRAN_STDIO_EXT_H
#include <stdio.h>

static inline int __freadable(FILE *f) {
  return f->readable || f->channel == 1;
}

static inline int __fwritable(FILE *f) {
  return f->writable || f->channel > 1;
}

static inline int __freading(FILE *f) {
  return f->direction < 0 || (__freadable(f) && !__fwritable(f));
}

static inline int __fwriting(FILE *f) {
  return f->direction > 0 || (__fwritable(f) && !__freadable(f));
}

static inline int __flbf(FILE *f) {
  return f->line_buffered;
}

static inline size_t __fbufsize(FILE *f) {
  return f->capacity;
}

static inline size_t __fpending(FILE *f) {
  return f->buffered;
}

static inline size_t __freadahead(FILE *f) {
  return f->read_count - f->read_index + f->has_pushback;
}

static inline void __fseterr(FILE *f) {
  f->error = 1;
}

static inline void __fpurge(FILE *f) {
  fpurge(f);
}

/* Bionic flushes the other output streams here as well. */
static inline void _flushlbf(void) {
  fflush(NULL);
}

#define FSETLOCKING_QUERY 0
#define FSETLOCKING_INTERNAL 1
#define FSETLOCKING_BYCALLER 2

static inline int __fsetlocking(FILE *f, int mode) {
  int old = f->caller_locking ? FSETLOCKING_BYCALLER : FSETLOCKING_INTERNAL;
  if (mode != FSETLOCKING_QUERY) {
    f->caller_locking = mode == FSETLOCKING_BYCALLER;
  }
  return old;
}
#endif
