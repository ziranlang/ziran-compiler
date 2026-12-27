#ifndef ZIRAN_C99_CLOCK_READ_H
#define ZIRAN_C99_CLOCK_READ_H
#include <__clockid.h>
#include <__timespec.h>
#include <ziran_value.h>
#include <errno.h>
#include <stddef.h>

/* The provider keeps whole seconds and the subsecond field separate. */
static inline int __c_clock_read(clockid_t clock, struct timespec *out,
                                 int resolution) {
  zx_value result =
      zxv_call2(zxv_native("time.clock"), zxv_number(resolution), zxv_number(clock));
  int error = (int)zxv_as_number(zxv_get(result, zxv_number(0)));
  if (error) {
    errno = error;
    return -1;
  }
  if (out) {
    out->tv_sec = (time_t)zxv_as_number(zxv_get(result, zxv_number(1)));
    out->tv_nsec = (long)zxv_as_number(zxv_get(result, zxv_number(2)));
  }
  return 0;
}

static inline int clock_gettime(clockid_t clock, struct timespec *out) {
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  return __c_clock_read(clock, out, 0);
}

static inline int clock_getres(clockid_t clock, struct timespec *out) {
  return __c_clock_read(clock, out, 1);
}

/* Linux encodes a process CPU clock in the high bits of the clock ID.
 * Validate it with the host before publishing the identifier. */
static inline int clock_getcpuclockid(int pid, clockid_t *out) {
  clockid_t id = (clockid_t)((~(unsigned)pid << 3) | 2U);
  int saved = errno;
  if (clock_getres(id, NULL) < 0) {
    int error = errno;
    errno = saved;
    return error == EINVAL ? ESRCH : error;
  }
  *out = id;
  return 0;
}

#define TIME_UTC 1
#define TIME_MONOTONIC 2
#define TIME_ACTIVE 3
#define TIME_THREAD_ACTIVE 4

static inline int timespec_get(struct timespec *out, int base) {
  return clock_gettime((clockid_t)((unsigned)base - 1), out) == 0 ? base : 0;
}

static inline int timespec_getres(struct timespec *out, int base) {
  return clock_getres((clockid_t)((unsigned)base - 1), out) == 0 ? base : 0;
}
#endif
