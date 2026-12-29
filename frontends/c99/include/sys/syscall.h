#ifndef ZIRAN_C99_SYS_SYSCALL_H
#define ZIRAN_C99_SYS_SYSCALL_H
#include <sys/stat.h>
#include <__getdents64.h>
#include <stdarg.h>
#include <__id_types.h>

/* The number identifies the Linux operation in the guest ABI. No syscall
 * number or arbitrary argument vector crosses the service boundary. */
#define SYS_getdents64 217
#define SYS_statx 332
#define SYS_pidfd_open 434

static inline long syscall(long number, ...) {
  if (number == SYS_getdents64) {
    va_list args;
    va_start(args, number);
    int fd = va_arg(args, int);
    unsigned char *buffer = va_arg(args, unsigned char *);
    size_t count = va_arg(args, size_t);
    va_end(args);
    return __c_getdents64(fd, buffer, (unsigned)count);
  }
  if (number == SYS_statx) {
    va_list args;
    va_start(args, number);
    int dir = va_arg(args, int);
    const char *path = va_arg(args, const char *);
    int flags = va_arg(args, int);
    unsigned mask = va_arg(args, unsigned);
    struct statx *out = va_arg(args, struct statx *);
    va_end(args);
    return statx(dir, path, flags, mask, out);
  }
  if (number != SYS_pidfd_open) {
    return __c_path_error(ENOSYS);
  }
  va_list ap;
  va_start(ap, number);
  pid_t pid = va_arg(ap, pid_t);
  int flags = va_arg(ap, int);
  va_end(ap);
  int fd = __c_endpoint_new(__C_PIDFD, O_RDWR | O_CLOEXEC | (flags & O_NONBLOCK));
  if (fd < 0) {
    return -1;
  }
  zx_value reply =
      __c_child_call(zxv_record("child", zxv_string("pidfd_open"), "pid",
                                zxv_number(pid), "flags", zxv_number(flags)));
  int error = (int)__c_info_field(reply, 0);
  if (error) {
    __c_close_fd(fd);
    return __c_path_error(error);
  }
  struct __c_endpoint *e = __c_slots[fd].description->endpoint;
  e->process_handle = zxv_get(reply, zxv_number(1));
  e->process_call = __c_child_call;
  return fd;
}
#endif
