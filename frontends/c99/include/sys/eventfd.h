#ifndef ZIRAN_SYS_EVENTFD_H
#define ZIRAN_SYS_EVENTFD_H
#include <fcntl.h>
#define EFD_SEMAPHORE 1
#define EFD_NONBLOCK O_NONBLOCK
#define EFD_CLOEXEC O_CLOEXEC
typedef uint64_t eventfd_t;

static inline int eventfd(unsigned initial, int flags) {
  if (flags & ~(EFD_NONBLOCK | EFD_CLOEXEC | EFD_SEMAPHORE)) {
    return __c_path_error(EINVAL);
  }
  int fd = __c_endpoint_new(__C_COUNTER, O_RDWR | (flags & ~EFD_SEMAPHORE));
  if (fd >= 0) {
    struct __c_endpoint *e = __c_slots[fd].description->endpoint;
    e->value = initial;
    e->semaphore = flags & EFD_SEMAPHORE;
  }
  return fd;
}

static inline int eventfd_read(int fd, eventfd_t *value) {
  return read(fd, value, sizeof *value) == sizeof *value ? 0 : -1;
}

static inline int eventfd_write(int fd, eventfd_t value) {
  return write(fd, &value, sizeof value) == sizeof value ? 0 : -1;
}
#endif
