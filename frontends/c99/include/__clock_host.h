#ifndef ZIRAN_C99_CLOCK_HOST_H
#define ZIRAN_C99_CLOCK_HOST_H
#include <__clock_read.h>

static inline int __c_host_sleep(clockid_t id, int flags,
                                 const struct timespec *request,
                                 struct timespec *remaining) {
  if (!request) {
    return EFAULT;
  }
  if (request->tv_sec < 0 || request->tv_nsec < 0 || request->tv_nsec >= 1000000000L) {
    return EINVAL;
  }
  int absolute = flags & TIMER_ABSTIME;
  zx_value args[4] = {zxv_number(absolute ? 7 : 6), zxv_number(id),
                      zxv_number(request->tv_sec), zxv_number(request->tv_nsec)};
  zx_value result = zxv_call(zxv_native("time.clock"), zxv_array_from(args, 4));
  int error = (int)zxv_as_number(zxv_get(result, zxv_number(0)));
  if (error == EINTR && !absolute && remaining) {
    remaining->tv_sec = (time_t)zxv_as_number(zxv_get(result, zxv_number(1)));
    remaining->tv_nsec = (long)zxv_as_number(zxv_get(result, zxv_number(2)));
  }
  return error;
}

#endif
