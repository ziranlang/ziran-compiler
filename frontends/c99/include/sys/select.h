#ifndef ZIRAN_SYS_SELECT_H
#define ZIRAN_SYS_SELECT_H
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <sys/time.h>

#define FD_SETSIZE 1024

typedef struct {
  unsigned long words[FD_SETSIZE / (8 * sizeof(unsigned long))];
} fd_set;

static inline size_t __c_fd_index(int fd, size_t size) {
  if (fd < 0 || fd >= FD_SETSIZE || size < sizeof(fd_set)) {
    abort();
  }
  return (size_t)fd / (8 * sizeof(unsigned long));
}

static inline unsigned long __c_fd_mask(int fd) {
  return 1UL << (fd % (8 * sizeof(unsigned long)));
}

static inline void __FD_SET_chk(int fd, fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  set->words[i] |= __c_fd_mask(fd);
}

static inline void __FD_CLR_chk(int fd, fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  set->words[i] &= ~__c_fd_mask(fd);
}

static inline int __FD_ISSET_chk(int fd, const fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  return (set->words[i] & __c_fd_mask(fd)) != 0;
}

#define FD_ZERO(set) ((void)memset((set), 0, sizeof(fd_set)))
#define FD_SET(fd, set) __FD_SET_chk((fd), (set), sizeof(fd_set))
#define FD_CLR(fd, set) __FD_CLR_chk((fd), (set), sizeof(fd_set))
#define FD_ISSET(fd, set) __FD_ISSET_chk((fd), (set), sizeof(fd_set))

static inline int __c_pselect(int n, fd_set *readers, fd_set *writers, fd_set *except,
                              const struct timespec *timeout, const sigset64_t *mask) {
  if (n < 0 || n > FD_SETSIZE || __c_bad_timeout(timeout)) {
    return __c_path_error(EINVAL);
  }
  __c_fd_init();
  fd_set r, w, x;
  FD_ZERO(&r);
  FD_ZERO(&w);
  FD_ZERO(&x);
  int waited = 0;
  int64_t limit = -1;
  int count = 0;
scan:

  for (int i = 0; i < n; i++) {
    int read_requested = readers && FD_ISSET(i, readers);
    int write_requested = writers && FD_ISSET(i, writers);
    int priority = except && FD_ISSET(i, except);
    if (!read_requested && !write_requested && !priority) {
      continue;
    }
    struct __c_description *d = __c_get_fd(i);
    if (!d) {
      return -1;
    }
    if (!waited && read_requested) {
      limit = __c_timer_limit(d, POLLIN, limit);
    }
    unsigned ready = __c_ready(d);
    if (read_requested && (ready & (POLLIN | POLLHUP | POLLERR))) {
      FD_SET(i, &r);
      ++count;
    }
    if (write_requested && (ready & (POLLOUT | POLLERR))) {
      FD_SET(i, &w);
      ++count;
    }
    if (priority && (ready & POLLPRI)) {
      FD_SET(i, &x);
      ++count;
    }
  }
  if (!count && !waited) {
    waited = __c_wait_timers(limit, timeout, mask);
    if (waited < 0) {
      return -1;
    }
    if (waited > 0) {
      goto scan;
    }
  }
  if (readers) {
    *readers = r;
  }
  if (writers) {
    *writers = w;
  }
  if (except) {
    *except = x;
  }
  return count;
}

/* The sixth pselect6 argument points to a mask pointer followed by its
 * byte count. Read its representation without aliasing the caller's type. */
static inline int __pselect6(int n, fd_set *r, fd_set *w, fd_set *x,
                             struct timespec *timeout, const void *args) {
  struct {
    const sigset64_t *mask;
    size_t size;
  } input = {NULL, 0};

  if (args) {
    memcpy(&input, args, sizeof input);
    if (input.mask && input.size != sizeof *input.mask) {
      return __c_path_error(EINVAL);
    }
  }
  struct timespec start;
  if (__c_wait_start(timeout, &start) < 0) {
    return -1;
  }
  int result = __c_pselect(n, r, w, x, timeout, input.mask);
  return __c_wait_finish(result, timeout, &start);
}

static inline int pselect64(int n, fd_set *r, fd_set *w, fd_set *x,
                            const struct timespec *timeout, const sigset64_t *mask) {
  sigset64_t filtered;
  return __c_pselect(n, r, w, x, timeout, __c_public_wait_mask(mask, &filtered));
}

static inline int pselect(int n, fd_set *r, fd_set *w, fd_set *x,
                          const struct timespec *timeout, const sigset_t *mask) {
  return pselect64(n, r, w, x, timeout, mask);
}

static inline int select(int n, fd_set *r, fd_set *w, fd_set *x,
                         struct timeval *timeout) {
  struct timespec t;
  if (timeout) {
    if (timeout->tv_usec < 0 || timeout->tv_sec < 0 ||
        timeout->tv_sec > LONG_MAX - timeout->tv_usec / 1000000) {
      return __c_path_error(EINVAL);
    }
    t.tv_sec = timeout->tv_sec + timeout->tv_usec / 1000000;
    t.tv_nsec = (timeout->tv_usec % 1000000) * 1000;
  }
  int count = __pselect6(n, r, w, x, timeout ? &t : NULL, NULL);
  if (timeout && count >= 0) {
    timeout->tv_sec = t.tv_sec;
    timeout->tv_usec = t.tv_nsec / 1000;
  }
  return count;
}
#endif
