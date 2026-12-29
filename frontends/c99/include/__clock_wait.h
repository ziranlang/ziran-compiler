#ifndef ZIRAN_C99_CLOCK_WAIT_H
#define ZIRAN_C99_CLOCK_WAIT_H
#include "../../../../../modules/tasks/fibers.h"

static inline int clock_nanosleep(clockid_t id, int flags,
                                  const struct timespec *request,
                                  struct timespec *remaining) {
  if (!__ztask_live || !request || request->tv_sec < 0 || request->tv_nsec < 0 ||
      request->tv_nsec >= 1000000000 ||
      (id != CLOCK_REALTIME && id != CLOCK_MONOTONIC)) {
    return __c_host_sleep(id, flags, request, remaining);
  }
  struct timespec end;
  if (!(flags & TIMER_ABSTIME)) {
    if (clock_gettime(CLOCK_MONOTONIC, &end)) {
      return errno;
    }
    id = CLOCK_MONOTONIC;
    end.tv_nsec += request->tv_nsec;
    end.tv_sec += request->tv_sec + end.tv_nsec / 1000000000;
    end.tv_nsec %= 1000000000;
    request = &end;
  }
  int error = ztask_park(&end, id, request);
  return error == ETIMEDOUT ? 0 : error;
}

static inline int nanosleep(const struct timespec *request,
                            struct timespec *remaining) {
  int error = clock_nanosleep(CLOCK_MONOTONIC, 0, request, remaining);
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}
#endif
