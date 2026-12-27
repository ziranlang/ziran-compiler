#ifndef ZIRAN_C99_LIBC_UTIMENS_H
#define ZIRAN_C99_LIBC_UTIMENS_H
#define UTIME_NOW ((1L << 30) - 1)
#define UTIME_OMIT ((1L << 30) - 2)

/* Validate both fields before updating either one. A single clock reading
 * supplies ctime and all requested current timestamps. */
static inline int __c_timestamp_valid(long ns) {
  return (ns >= 0 && ns < 1000000000) || ns == UTIME_NOW || ns == UTIME_OMIT;
}

static inline int __c_set_times(__c_file *file, const struct timespec *times) {
  if (!file) {
    return -1;
  }
  if (times) {
    if (!__c_timestamp_valid(times[0].tv_nsec) ||
        !__c_timestamp_valid(times[1].tv_nsec)) {
      return __c_path_error(EINVAL);
    }
    if (times[0].tv_nsec == UTIME_OMIT && times[1].tv_nsec == UTIME_OMIT) {
      return 0;
    }
  }
  long now = __c_file_time();
  if (!times || times[0].tv_nsec == UTIME_NOW) {
    file->accessed = now;
    file->accessed_ns = 0;
  } else if (times[0].tv_nsec != UTIME_OMIT) {
    file->accessed = times[0].tv_sec;
    file->accessed_ns = times[0].tv_nsec;
  }
  if (!times || times[1].tv_nsec == UTIME_NOW) {
    file->modified = now;
    file->modified_ns = 0;
  } else if (times[1].tv_nsec != UTIME_OMIT) {
    file->modified = times[1].tv_sec;
    file->modified_ns = times[1].tv_nsec;
  }
  file->changed = now;
  return 0;
}

static inline int futimens(int fd, const struct timespec *times) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file) {
    return __c_path_error(ENOTSUP);
  }
  return __c_set_times(d->file, times);
}

static inline int utimensat(int fd, const char *path, const struct timespec *times,
                            int flags) {
  if (flags & ~AT_SYMLINK_NOFOLLOW) {
    return __c_path_error(EINVAL);
  }
  if (!path) {
    return flags ? __c_path_error(EINVAL) : futimens(fd, times);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  if (!path) {
    return -1;
  }
  return __c_set_times(__c_find_path(path, !(flags & AT_SYMLINK_NOFOLLOW)), times);
}
#endif
