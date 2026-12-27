#ifndef ZIRAN_C99_LIBC_UTIME_H
#define ZIRAN_C99_LIBC_UTIME_H
#include <sys/stat.h>

struct utimbuf {
  time_t actime, modtime;
};

static inline int utime(const char *path, const struct utimbuf *times) {
  if (!times) {
    return utimensat(AT_FDCWD, path, NULL, 0);
  }
  struct timespec pair[2] = {{times->actime, 0}, {times->modtime, 0}};
  return utimensat(AT_FDCWD, path, pair, 0);
}
#endif
