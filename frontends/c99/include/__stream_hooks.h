#ifndef ZIRAN_C99_STREAM_HOOKS_H
#define ZIRAN_C99_STREAM_HOOKS_H
#include <limits.h>

/* A cookie writer can accept only a prefix. Advance by its return value,
 * stop on errors or no progress, and never resubmit an accepted byte. */
static inline int __c_hook_write(FILE *f, const unsigned char *data, size_t size) {
  while (size) {
    int chunk = size > INT_MAX ? INT_MAX : (int)size;
    int used = f->write_bytes(f->cookie, (const char *)data, chunk);
    if (used <= 0 || used > chunk) {
      f->error = 1;
      return EOF;
    }
    data += used;
    size -= used;
  }
  return 0;
}
#endif
