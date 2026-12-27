#ifndef ZIRAN_C99_SYNC_DEADLINE_H
#define ZIRAN_C99_SYNC_DEADLINE_H
#include <__clock_wait.h>

static inline int __c_wait_clock(clockid_t clock) {
  return clock == CLOCK_REALTIME || clock == CLOCK_MONOTONIC;
}

/* A synchronous image has no other runnable thread. A contended finite
 * wait expires on its requested clock. Do not manufacture a wakeup for
 * an indefinite wait or use a host process lock to guard image memory. */
static inline int __c_sync_timeout(clockid_t clock, const struct timespec *ts) {
  if (!ts) {
    return ENOTSUP;
  }
  if (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000) {
    return EINVAL;
  }
  if (ts->tv_sec < 0) {
    return ETIMEDOUT;
  }
  int error;
  do {
    error = clock_nanosleep(clock, TIMER_ABSTIME, ts, NULL);
  } while (error == EINTR);
  return error ? error : ETIMEDOUT;
}
#endif
