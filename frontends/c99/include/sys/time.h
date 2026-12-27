#ifndef ZIRAN_C99_LIBC_SYS_TIME_H
#define ZIRAN_C99_LIBC_SYS_TIME_H
#include <sys/stat.h>

typedef long suseconds_t;

struct timeval {
  long tv_sec;
  suseconds_t tv_usec;
};

static inline int __c_utimes_at(int fd, const char *path, const struct timeval *times,
                                int flags) {
  if (!times) {
    return utimensat(fd, path, NULL, flags);
  }
  struct timespec pair[2];
  for (int i = 0; i < 2; ++i) {
    if (times[i].tv_usec < 0 || times[i].tv_usec >= 1000000) {
      return __c_path_error(EINVAL);
    }
    pair[i].tv_sec = times[i].tv_sec;
    pair[i].tv_nsec = times[i].tv_usec * 1000;
  }
  return utimensat(fd, path, pair, flags);
}

static inline int utimes(const char *path, const struct timeval *times) {
  return __c_utimes_at(AT_FDCWD, path, times, 0);
}

static inline int lutimes(const char *path, const struct timeval *times) {
  return __c_utimes_at(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW);
}

static inline int futimesat(int fd, const char *path, const struct timeval *times) {
  return __c_utimes_at(fd, path, times, 0);
}

static inline int futimes(int fd, const struct timeval *times) {
  return __c_utimes_at(fd, NULL, times, 0);
}
#endif
