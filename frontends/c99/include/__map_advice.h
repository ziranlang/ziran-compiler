#ifndef ZIRAN_C99_MAP_ADVICE_H
#define ZIRAN_C99_MAP_ADVICE_H
#define MS_ASYNC 1
#define MS_INVALIDATE 2
#define MS_SYNC 4
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define POSIX_MADV_NORMAL MADV_NORMAL
#define POSIX_MADV_RANDOM MADV_RANDOM
#define POSIX_MADV_SEQUENTIAL MADV_SEQUENTIAL
#define POSIX_MADV_WILLNEED MADV_WILLNEED
#define POSIX_MADV_DONTNEED MADV_DONTNEED

/* Private writes never propagate back to the inode. All mapped bytes
 * are resident. Only the Linux discard operation changes their contents. */
static inline int msync(void *address, size_t length, int flags) {
  if ((flags & ~(MS_ASYNC | MS_INVALIDATE | MS_SYNC)) ||
      ((flags & MS_SYNC) && (flags & MS_ASYNC))) {
    return __c_path_error(EINVAL);
  }
  return __c_map_range(address, length, 0);
}

static inline int madvise(void *address, size_t length, int advice) {
  if (advice < MADV_NORMAL || advice > MADV_DONTNEED) {
    return __c_path_error(EINVAL);
  }
  return __c_map_range(address, length, advice == MADV_DONTNEED ? __C_DISCARD : 0);
}

static inline int posix_madvise(void *address, size_t length, int advice) {
  if (advice == POSIX_MADV_DONTNEED) {
    return 0;
  }
  int saved = errno;
  int error = madvise(address, length, advice) < 0 ? errno : 0;
  errno = saved;
  return error;
}
#endif
