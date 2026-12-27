#ifndef ZIRAN_C99_FD_TIMER_H
#define ZIRAN_C99_FD_TIMER_H
#include <__clock_wait.h>

/* Store absolute deadlines in the selected clock domain. Saturate beyond
 * the signed nanosecond range instead of wrapping back into the past. */
static inline int64_t __c_timer_ns(const struct timespec *ts) {
  if (ts->tv_sec > (INT64_MAX - ts->tv_nsec) / 1000000000L) {
    return INT64_MAX;
  }
  return ts->tv_sec * 1000000000L + ts->tv_nsec;
}

static inline struct timespec __c_timer_split(int64_t ns) {
  struct timespec t = {ns / 1000000000L, ns % 1000000000L};
  return t;
}

static inline int64_t __c_timer_add(int64_t a, int64_t b) {
  return a > INT64_MAX - b ? INT64_MAX : a + b;
}

/* Update a periodic timer from the original deadline, including overruns.
 * A readiness observation must never consume the unread expiration count. */
static inline int64_t __c_timer_refresh(struct __c_endpoint *e) {
  if (!e->deadline) {
    return 0;
  }
  struct timespec ts;
  if (clock_gettime(e->clock, &ts)) {
    return -1;
  }
  int64_t now = __c_timer_ns(&ts);
  if (now >= e->deadline) {
    int64_t elapsed = now - e->deadline;
    if (!e->value) {
      e->readable++;
    }
    e->value++;
    if (!e->interval) {
      e->deadline = 0;
      return 0;
    }
    e->value += elapsed / e->interval;
    e->deadline = __c_timer_add(now, e->interval - (elapsed % e->interval));
  }
  return e->deadline - now;
}

static inline ssize_t __c_timer_read(struct __c_description *d, void *buffer,
                                     size_t n) {
  if (n < sizeof(uint64_t)) {
    return __c_path_error(EINVAL);
  }
  struct __c_endpoint *e = d->endpoint;
  for (;;) {
    if (__c_timer_refresh(e) < 0) {
      return -1;
    }
    if (e->value) {
      break;
    }
    if (!e->deadline || (d->flags & O_NONBLOCK)) {
      return __c_would_wait(d);
    }
    struct timespec ts = __c_timer_split(e->deadline);
    int error = clock_nanosleep(e->clock, TIMER_ABSTIME, &ts, NULL);
    if (error) {
      return __c_path_error(error);
    }
  }
  memcpy(buffer, &e->value, sizeof e->value);
  e->value = 0;
  return sizeof(uint64_t);
}
#endif
