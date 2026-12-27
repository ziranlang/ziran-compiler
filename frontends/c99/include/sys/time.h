#ifndef ZIRAN_C99_LIBC_SYS_TIME_H
#define ZIRAN_C99_LIBC_SYS_TIME_H
#include <sys/stat.h>
#include <__clock_read.h>

typedef long suseconds_t;

struct timeval {
  long tv_sec;
  suseconds_t tv_usec;
};

struct timezone {
  int tz_minuteswest, tz_dsttime;
};

static inline int gettimeofday(struct timeval *tv, struct timezone *tz) {
  if (tz) {
    zx_value result = zxv_call1(zxv_native("time.clock"), zxv_number(8));
    int error = (int)zxv_as_number(zxv_get(result, zxv_number(0)));
    if (error) {
      return __c_path_error(error);
    }
    tz->tz_minuteswest = (int)zxv_as_number(zxv_get(result, zxv_number(1)));
    tz->tz_dsttime = (int)zxv_as_number(zxv_get(result, zxv_number(2)));
  }
  if (tv) {
    struct timespec t;
    if (clock_gettime(CLOCK_REALTIME, &t) < 0) {
      return -1;
    }
    tv->tv_sec = t.tv_sec;
    tv->tv_usec = t.tv_nsec / 1000;
  }
  return 0;
}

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
