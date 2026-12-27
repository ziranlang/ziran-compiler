#ifndef ZIRAN_C99_SYS_TIMERFD_H
#define ZIRAN_C99_SYS_TIMERFD_H
#include <fcntl.h>
#define TFD_CLOEXEC O_CLOEXEC
#define TFD_NONBLOCK O_NONBLOCK
#define TFD_TIMER_ABSTIME 1
#define TFD_TIMER_CANCEL_ON_SET 2

static inline int timerfd_create(clockid_t clock, int flags) {
  if (flags & ~(TFD_CLOEXEC | TFD_NONBLOCK)) {
    return __c_path_error(EINVAL);
  }
  if (clock == CLOCK_REALTIME_ALARM || clock == CLOCK_BOOTTIME_ALARM) {
    return __c_path_error(EPERM);
  }
  if (clock != CLOCK_MONOTONIC && clock != CLOCK_REALTIME && clock != CLOCK_BOOTTIME) {
    return __c_path_error(EINVAL);
  }
  struct timespec now;
  if (clock_gettime(clock, &now)) {
    return -1;
  }
  int fd = __c_endpoint_new(__C_TIMERFD, O_RDWR | flags);
  if (fd >= 0) {
    __c_slots[fd].description->endpoint->clock = clock;
  }
  return fd;
}

static inline struct __c_endpoint *__c_timer_lookup(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return NULL;
  }
  if (!d->endpoint || d->endpoint->kind != __C_TIMERFD) {
    errno = EINVAL;
    return NULL;
  }
  return d->endpoint;
}

static inline int timerfd_gettime(int fd, struct itimerspec *out) {
  struct __c_endpoint *e = __c_timer_lookup(fd);
  if (!e) {
    return -1;
  }
  if (!out) {
    return __c_path_error(EFAULT);
  }
  int64_t left = __c_timer_refresh(e);
  if (left < 0) {
    return -1;
  }
  out->it_value = __c_timer_split(left);
  out->it_interval = __c_timer_split(e->interval);
  return 0;
}

static inline int __c_bad_timer(const struct timespec *t) {
  return t->tv_sec < 0 || t->tv_nsec < 0 || t->tv_nsec >= 1000000000;
}

static inline int timerfd_settime(int fd, int flags, const struct itimerspec *t,
                                  struct itimerspec *old) {
  if (!t) {
    return __c_path_error(EFAULT);
  }
  if ((flags & ~3) || __c_bad_timer(&t->it_value) || __c_bad_timer(&t->it_interval)) {
    return __c_path_error(EINVAL);
  }
  struct __c_endpoint *e = __c_timer_lookup(fd);
  if (!e) {
    return -1;
  }
  if ((flags & TFD_TIMER_CANCEL_ON_SET) && (flags & TFD_TIMER_ABSTIME) &&
      e->clock == CLOCK_REALTIME) {
    return __c_path_error(ENOTSUP);
  }
  int64_t deadline = __c_timer_ns(&t->it_value),
          interval = __c_timer_ns(&t->it_interval);
  if (deadline && !(flags & TFD_TIMER_ABSTIME)) {
    struct timespec now;
    if (clock_gettime(e->clock, &now)) {
      return -1;
    }
    deadline = __c_timer_add(deadline, __c_timer_ns(&now));
  }
  if (old && timerfd_gettime(fd, old)) {
    return -1;
  }
  e->value = 0;
  e->interval = interval;
  e->deadline = deadline;
  return 0;
}
#endif
