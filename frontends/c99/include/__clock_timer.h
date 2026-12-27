#ifndef ZIRAN_C99_CLOCK_TIMER_H
#define ZIRAN_C99_CLOCK_TIMER_H
#include <__host_info.h>
#include <__clockid.h>
#include <__timespec.h>
#include <stdlib.h>

#define SIGEV_SIGNAL 0
#define SIGEV_NONE 1
#define SIGEV_THREAD 2
#define SIGEV_THREAD_ID 4

union sigval {
  int sival_int;
  void *sival_ptr;
};

struct sigevent {
  union sigval sigev_value;
  int sigev_signo, sigev_notify;
  void (*sigev_notify_function)(union sigval);
  void *sigev_notify_attributes;
};

typedef struct __c_clock_timer {
  zx_value handle;
} *timer_t;

static inline int timer_create(clockid_t clock, struct sigevent *event, timer_t *out) {
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  if (!event || event->sigev_notify != SIGEV_NONE) {
    errno =
        (!event || event->sigev_notify == SIGEV_SIGNAL ||
         event->sigev_notify == SIGEV_THREAD || event->sigev_notify == SIGEV_THREAD_ID)
            ? ENOTSUP
            : EINVAL;
    return -1;
  }
  timer_t timer = malloc(sizeof *timer);
  if (!timer) {
    errno = ENOMEM;
    return -1;
  }
  zx_value result =
      zxv_call2(zxv_native("host.clockTimer"), zxv_number(0), zxv_number(clock));
  if (__c_info_status(result) < 0) {
    free(timer);
    return -1;
  }
  timer->handle = zxv_get(result, zxv_number(1));
  *out = timer;
  return 0;
}

static inline int timer_delete(timer_t timer) {
  if (!timer) {
    errno = EINVAL;
    return -1;
  }
  zx_value result =
      zxv_call2(zxv_native("host.clockTimer"), zxv_number(1), timer->handle);
  if (__c_info_status(result) < 0) {
    return -1;
  }
  timer->handle = zxv_undefined();
  free(timer);
  return 0;
}

static inline int timer_getoverrun(timer_t timer) {
  if (!timer) {
    errno = EINVAL;
    return -1;
  }
  zx_value result =
      zxv_call2(zxv_native("host.clockTimer"), zxv_number(2), timer->handle);
  return __c_info_status(result) < 0 ? -1 : (int)__c_info_field(result, 1);
}

static inline int __c_timer_reply(zx_value result, struct itimerspec *out) {
  if (__c_info_status(result) < 0) {
    return -1;
  }
  if (out) {
    out->it_value.tv_sec = (time_t)__c_info_field(result, 1);
    out->it_value.tv_nsec = (long)__c_info_field(result, 2);
    out->it_interval.tv_sec = (time_t)__c_info_field(result, 3);
    out->it_interval.tv_nsec = (long)__c_info_field(result, 4);
  }
  return 0;
}

static inline int timer_gettime(timer_t timer, struct itimerspec *out) {
  if (!timer || !out) {
    errno = timer ? EFAULT : EINVAL;
    return -1;
  }
  zx_value result =
      zxv_call2(zxv_native("host.clockTimer"), zxv_number(3), timer->handle);
  return __c_timer_reply(result, out);
}

static inline int timer_settime(timer_t timer, int flags,
                                const struct itimerspec *value,
                                struct itimerspec *old) {
  if (!timer || !value) {
    errno = timer ? EFAULT : EINVAL;
    return -1;
  }
  zx_value args[7] = {zxv_number(4),
                      timer->handle,
                      zxv_number(flags),
                      zxv_number(value->it_value.tv_sec),
                      zxv_number(value->it_value.tv_nsec),
                      zxv_number(value->it_interval.tv_sec),
                      zxv_number(value->it_interval.tv_nsec)};
  zx_value result = zxv_call(zxv_native("host.clockTimer"), zxv_array_from(args, 7));
  return __c_timer_reply(result, old);
}
#endif
