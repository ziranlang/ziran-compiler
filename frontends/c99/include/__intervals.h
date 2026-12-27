#ifndef ZIRAN_C99_INTERVALS_H
#define ZIRAN_C99_INTERVALS_H
#include <__clock_read.h>
#include <__signal_core.h>
#include <__resources.h>
#include <stdint.h>

typedef long suseconds_t;

struct timeval {
  long tv_sec;
  suseconds_t tv_usec;
};

struct itimerval {
  struct timeval it_interval, it_value;
};

#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2

/* Process timers are private to the image. Measure elapsed wall time with
 * the monotonic clock and CPU time with the provider's user/system split.
 * Sample on timer access and at synchronous signal delivery points. */
struct __c_interval {
  long long deadline, period;
};
struct __c_interval __c_intervals[3];

static inline long long __c_interval_clock(int which) {
  if (which == ITIMER_REAL) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) {
      return -1;
    }
    return now.tv_sec * 1000000LL + now.tv_nsec / 1000;
  }
  zx_value usage;
  if (__c_resources(2, 0, 0, &usage) < 0) {
    return -1;
  }
  long long usec = (long long)__c_info_field(usage, 1) * 1000000LL +
                   (long long)__c_info_field(usage, 2);
  if (which == ITIMER_PROF) {
    usec += (long long)__c_info_field(usage, 3) * 1000000LL +
            (long long)__c_info_field(usage, 4);
  }
  return usec;
}

static inline long long __c_interval_value(const struct timeval *v) {
  if (v->tv_sec < 0 || v->tv_usec < 0 || v->tv_usec >= 1000000) {
    return -1;
  }
  if (v->tv_sec > (INT64_MAX - v->tv_usec) / 1000000LL) {
    return INT64_MAX;
  }
  return v->tv_sec * 1000000LL + v->tv_usec;
}

static inline void __c_interval_split(struct timeval *out, long long value) {
  out->tv_sec = (long)(value / 1000000LL);
  out->tv_usec = (long)(value % 1000000LL);
}

static inline long long __c_interval_after(long long now, long long delta) {
  return delta > INT64_MAX - now ? INT64_MAX : now + delta;
}

static inline long long __c_interval_due(int which, long long now) {
  struct __c_interval *t = &__c_intervals[which];
  if (t->deadline && now >= t->deadline) {
    long long repeat = t->period;
    t->deadline =
        repeat ? __c_interval_after(now, repeat - (now - t->deadline) % repeat) : 0;
    int number = which == ITIMER_REAL      ? SIGALRM
                 : which == ITIMER_VIRTUAL ? SIGVTALRM
                                           : SIGPROF;
    if (sigismember(&__c_blocked, number)) {
      union sigval value = {0};
      __c_enqueue(number, 0, SI_KERNEL, value);
    } else {
      __c_deliver(number);
    }
  }
  return t->deadline > now ? t->deadline - now : 0;
}

static inline long long __c_interval_poll(void) {
  int saved = errno;
  long long remaining = 0;
  for (int i = 0; i < 3; i++) {
    if (!__c_intervals[i].deadline) {
      continue;
    }
    long long now = __c_interval_clock(i);
    if (now < 0) {
      continue;
    }
    long long left = __c_interval_due(i, now);
    if (i == ITIMER_REAL) {
      remaining = left;
    }
  }
  errno = saved;
  return remaining;
}

static inline int __c_interval_change(int which, const struct itimerval *update,
                                      struct itimerval *old) {
  if (which < ITIMER_REAL || which > ITIMER_PROF) {
    errno = EINVAL;
    return -1;
  }
  long long value = 0, period = 0;
  if (update) {
    value = __c_interval_value(&update->it_value);
    period = __c_interval_value(&update->it_interval);
    if (value < 0 || period < 0) {
      errno = EINVAL;
      return -1;
    }
  }
  long long now = __c_interval_clock(which);
  if (now < 0) {
    return -1;
  }
  struct __c_interval *t = &__c_intervals[which];
  long long left = __c_interval_due(which, now);
  if (old) {
    __c_interval_split(&old->it_value, left);
    __c_interval_split(&old->it_interval, t->period);
  }
  if (update) {
    t->deadline = value ? __c_interval_after(now, value) : 0;
    t->period = (value || which != ITIMER_REAL) ? period : 0;
    __c_poll_intervals = __c_interval_poll;
  }
  return 0;
}

static inline int getitimer(int which, struct itimerval *out) {
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  return __c_interval_change(which, NULL, out);
}

static inline int setitimer(int which, const struct itimerval *update,
                            struct itimerval *old) {
  if (!update) {
    errno = EFAULT;
    return -1;
  }
  return __c_interval_change(which, update, old);
}

static inline unsigned alarm(unsigned seconds) {
  struct itimerval next = {{0, 0}, {seconds, 0}}, prior;
  if (setitimer(ITIMER_REAL, &next, &prior)) {
    return 0;
  }
  return (unsigned)prior.it_value.tv_sec + (prior.it_value.tv_usec != 0);
}
#endif
