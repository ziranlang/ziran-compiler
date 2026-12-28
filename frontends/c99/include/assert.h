#ifndef ZIRAN_ASSERT_H
#define ZIRAN_ASSERT_H

#include <stdio.h>

/* The direct Bionic entry points remain callable under NDEBUG. */
static inline void __assert(const char *file, int line, const char *message) {
  fprintf(stderr, "%s:%d: assertion \"%s\" failed\n", file, line, message);
  fflush(stderr);
  abort();
}

static inline void __assert2(const char *file, int line, const char *function,
                             const char *message) {
  fprintf(stderr, "%s:%d: %s: assertion \"%s\" failed\n", file, line, function,
          message);
  fflush(stderr);
  abort();
}

void __c_assert_fail(const char *expr, const char *file, int line);

#endif

#undef assert
#ifdef NDEBUG
#define assert(ignore) ((void)0)
#else
#define assert(e) ((e) ? (void)0 : __c_assert_fail(#e, __FILE__, __LINE__))
#endif
