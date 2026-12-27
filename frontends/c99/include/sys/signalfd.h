#ifndef ZIRAN_C99_SIGNALFD_H
#define ZIRAN_C99_SIGNALFD_H
#include <fcntl.h>
#define SFD_CLOEXEC O_CLOEXEC
#define SFD_NONBLOCK O_NONBLOCK

static inline int signalfd64(int fd, const sigset64_t *mask, int flags) {
  if (flags & ~(SFD_NONBLOCK | SFD_CLOEXEC)) {
    return __c_path_error(EINVAL);
  }
  if (fd == -1) {
    fd = __c_endpoint_new(__C_SIGNALFD, O_RDWR | flags);
    if (fd < 0) {
      return -1;
    }
  }
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->endpoint || d->endpoint->kind != __C_SIGNALFD) {
    return __c_path_error(EINVAL);
  }
  d->endpoint->mask = *mask;
  sigdelset(&d->endpoint->mask, SIGKILL);
  sigdelset(&d->endpoint->mask, SIGSTOP);
  return fd;
}

static inline int signalfd(int fd, const sigset_t *mask, int flags) {
  return signalfd64(fd, mask, flags);
}
#endif
