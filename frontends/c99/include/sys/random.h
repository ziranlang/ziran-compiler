#ifndef ZIRAN_C99_SYS_RANDOM_H
#define ZIRAN_C99_SYS_RANDOM_H
#include <stdlib.h>
#include <__ssize.h>
#define GRND_NONBLOCK 1
#define GRND_RANDOM 2
#define GRND_INSECURE 4

static inline ssize_t getrandom(void *buffer, size_t count, unsigned flags) {
  if ((flags & ~(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE)) ||
      ((flags & GRND_INSECURE) && (flags & GRND_RANDOM))) {
    errno = EINVAL;
    return -1;
  }
  if (count > 0x7ffff000u) {
    count = 0x7ffff000u;
  }
  return __c_entropy(buffer, count) ? -1 : (ssize_t)count;
}
#endif
