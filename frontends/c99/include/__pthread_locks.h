#ifndef ZIRAN_C99_PTHREAD_LOCKS_H
#define ZIRAN_C99_PTHREAD_LOCKS_H
#include <__sync_deadline.h>
#include <limits.h>

#define PTHREAD_MUTEX_INITIALIZER {PTHREAD_MUTEX_NORMAL, 0, 0}
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP {PTHREAD_MUTEX_RECURSIVE, 0, 0}
#define PTHREAD_ERRORCHECK_MUTEX_INITIALIZER_NP {PTHREAD_MUTEX_ERRORCHECK, 0, 0}

static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
  if (a && (a->shared || a->protocol != PTHREAD_PRIO_NONE)) {
    return ENOTSUP;
  }
  m->type = a ? a->type : PTHREAD_MUTEX_NORMAL;
  m->depth = 0;
  m->owner = 0;
  return 0;
}

static inline int pthread_mutex_destroy(pthread_mutex_t *m) {
  if (m->depth) {
    return EBUSY;
  }
  m->type = -1;
  return 0;
}

static inline int pthread_mutex_trylock(pthread_mutex_t *m) {
  if (m->type < 0) {
    return EINVAL;
  }
  if (m->depth && (m->owner != pthread_self() || m->type != PTHREAD_MUTEX_RECURSIVE)) {
    return EBUSY;
  }
  if (m->depth == 2048) {
    return EAGAIN;
  }
  m->owner = pthread_self();
  m->depth++;
  return 0;
}

static inline int pthread_mutex_unlock(pthread_mutex_t *m) {
  if (!m->depth || m->owner != pthread_self()) {
    return EPERM;
  }
  if (!--m->depth) {
    m->owner = 0;
    if (__ztask_live) {
      ztask_notify(m, 0);
    }
  }
  return 0;
}

static inline int pthread_mutex_clocklock(pthread_mutex_t *m, clockid_t clock,
                                          const struct timespec *ts) {
  if (!__c_wait_clock(clock)) {
    return EINVAL;
  }
  for (;;) {
    int error = pthread_mutex_trylock(m);
    if (error != EBUSY) {
      return error;
    }
    if (m->owner == pthread_self() && m->type == PTHREAD_MUTEX_ERRORCHECK) {
      return EDEADLK;
    }
    if (ts && (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000)) {
      return EINVAL;
    }
    error = ztask_park(m, clock, ts);
    if (error) {
      return error;
    }
  }
}

static inline int pthread_mutex_lock(pthread_mutex_t *m) {
  return pthread_mutex_clocklock(m, CLOCK_REALTIME, NULL);
}

static inline int pthread_mutex_timedlock(pthread_mutex_t *m,
                                          const struct timespec *ts) {
  return pthread_mutex_clocklock(m, CLOCK_REALTIME, ts);
}

static inline int pthread_mutex_timedlock_monotonic_np(pthread_mutex_t *m,
                                                       const struct timespec *ts) {
  return pthread_mutex_clocklock(m, CLOCK_MONOTONIC, ts);
}

static inline int pthread_spin_init(pthread_spinlock_t *s, int shared) {
  if (shared != PTHREAD_PROCESS_PRIVATE) {
    return ENOTSUP;
  }
  s->held = 0;
  return 0;
}

static inline int pthread_spin_trylock(pthread_spinlock_t *s) {
  if (s->held) {
    return EBUSY;
  }
  s->held = 1;
  return 0;
}

static inline int pthread_spin_lock(pthread_spinlock_t *s) {
  return pthread_spin_trylock(s) == EBUSY ? EDEADLK : 0;
}

static inline int pthread_spin_unlock(pthread_spinlock_t *s) {
  if (!s->held) {
    return EPERM;
  }
  s->held = 0;
  return 0;
}

static inline int pthread_spin_destroy(pthread_spinlock_t *s) {
  if (s->held) {
    return EBUSY;
  }
  s->held = -1;
  return 0;
}

#define PTHREAD_RWLOCK_INITIALIZER {0, 0}

static inline int pthread_rwlock_init(pthread_rwlock_t *r,
                                      const pthread_rwlockattr_t *a) {
  if (a && a->shared) {
    return ENOTSUP;
  }
  r->readers = 0;
  r->writer = 0;
  return 0;
}

static inline int pthread_rwlock_destroy(pthread_rwlock_t *r) {
  if (r->readers || r->writer) {
    return EBUSY;
  }
  r->readers = -1;
  return 0;
}

static inline int pthread_rwlock_unlock(pthread_rwlock_t *r) {
  if (r->writer) {
    r->writer = 0;
  } else if (r->readers > 0) {
    r->readers--;
  } else {
    return EPERM;
  }
  return 0;
}

static inline int pthread_rwlock_tryrdlock(pthread_rwlock_t *r) {
  if (r->writer) {
    return EBUSY;
  }
  if (r->readers == INT_MAX) {
    return EAGAIN;
  }
  r->readers++;
  return 0;
}

static inline int pthread_rwlock_trywrlock(pthread_rwlock_t *r) {
  if (r->writer || r->readers) {
    return EBUSY;
  }
  r->writer = 1;
  return 0;
}

static inline int pthread_rwlock_clockrdlock(pthread_rwlock_t *r, clockid_t clock,
                                             const struct timespec *ts) {
  if (!__c_wait_clock(clock)) {
    return EINVAL;
  }
  if (r->writer) {
    return EDEADLK;
  }
  int error = pthread_rwlock_tryrdlock(r);
  return error == EBUSY ? __c_sync_timeout(clock, ts) : error;
}

static inline int pthread_rwlock_rdlock(pthread_rwlock_t *r) {
  return pthread_rwlock_clockrdlock(r, CLOCK_REALTIME, NULL);
}

static inline int pthread_rwlock_timedrdlock(pthread_rwlock_t *r,
                                             const struct timespec *ts) {
  return pthread_rwlock_clockrdlock(r, CLOCK_REALTIME, ts);
}

static inline int pthread_rwlock_timedrdlock_monotonic_np(pthread_rwlock_t *r,
                                                          const struct timespec *ts) {
  return pthread_rwlock_clockrdlock(r, CLOCK_MONOTONIC, ts);
}

static inline int pthread_rwlock_clockwrlock(pthread_rwlock_t *r, clockid_t clock,
                                             const struct timespec *ts) {
  if (!__c_wait_clock(clock)) {
    return EINVAL;
  }
  if (r->writer) {
    return EDEADLK;
  }
  int error = pthread_rwlock_trywrlock(r);
  return error == EBUSY ? __c_sync_timeout(clock, ts) : error;
}

static inline int pthread_rwlock_wrlock(pthread_rwlock_t *r) {
  return pthread_rwlock_clockwrlock(r, CLOCK_REALTIME, NULL);
}

static inline int pthread_rwlock_timedwrlock(pthread_rwlock_t *r,
                                             const struct timespec *ts) {
  return pthread_rwlock_clockwrlock(r, CLOCK_REALTIME, ts);
}

static inline int pthread_rwlock_timedwrlock_monotonic_np(pthread_rwlock_t *r,
                                                          const struct timespec *ts) {
  return pthread_rwlock_clockwrlock(r, CLOCK_MONOTONIC, ts);
}

#define PTHREAD_COND_INITIALIZER {CLOCK_REALTIME, 0}
#define PTHREAD_COND_INITIALIZER_MONOTONIC_NP {CLOCK_MONOTONIC, 0}

static inline int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
  if (a && a->shared) {
    return ENOTSUP;
  }
  c->clock = a ? a->clock : CLOCK_REALTIME;
  c->sequence = 0;
  return 0;
}

static inline int pthread_cond_destroy(pthread_cond_t *c) {
  c->clock = -1;
  return 0;
}

static inline int pthread_cond_signal(pthread_cond_t *c) {
  if (c->clock < 0) {
    return EINVAL;
  }
  c->sequence++;
  ztask_notify(c, 0);
  return 0;
}

static inline int pthread_cond_broadcast(pthread_cond_t *c) {
  if (c->clock < 0) {
    return EINVAL;
  }
  c->sequence++;
  ztask_notify(c, 1);
  return 0;
}

static inline int pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m,
                                         clockid_t clock, const struct timespec *ts) {
  if (c->clock < 0 || !__c_wait_clock(clock)) {
    return EINVAL;
  }
  if (ts && (ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000)) {
    return EINVAL;
  }
  int error = pthread_mutex_unlock(m);
  if (error) {
    return error;
  }
  int status = ztask_park(c, clock, ts);
  error = pthread_mutex_lock(m);
  return error ? error : status;
}

static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
  return pthread_cond_clockwait(c, m, c->clock, NULL);
}

static inline int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                                         const struct timespec *ts) {
  return pthread_cond_clockwait(c, m, c->clock, ts);
}

static inline int pthread_cond_timedwait_monotonic_np(pthread_cond_t *c,
                                                      pthread_mutex_t *m,
                                                      const struct timespec *ts) {
  return pthread_cond_clockwait(c, m, CLOCK_MONOTONIC, ts);
}

/* Bionic's legacy 32-bit waits use monotonic deadlines even when the
 * condition variable was initialized with the realtime clock. */
static inline int __c_pthread_deadline(struct timespec *until,
                                       const struct timespec *delay) {
  if (clock_gettime(CLOCK_MONOTONIC, until)) {
    return errno;
  }
  until->tv_sec += delay->tv_sec;
  until->tv_nsec += delay->tv_nsec;
  if (until->tv_nsec >= 1000000000) {
    until->tv_sec++;
    until->tv_nsec -= 1000000000;
  }
  return 0;
}

static inline int pthread_mutex_lock_timeout_np(pthread_mutex_t *m, unsigned ms) {
  struct timespec delay = {ms / 1000, (ms % 1000) * 1000000};
  struct timespec until;
  int error = __c_pthread_deadline(&until, &delay);
  if (error) {
    return error;
  }
  error = pthread_mutex_timedlock_monotonic_np(m, &until);
  return error == ETIMEDOUT ? EBUSY : error;
}

static inline int pthread_cond_timedwait_monotonic(pthread_cond_t *c,
                                                   pthread_mutex_t *m,
                                                   const struct timespec *ts) {
  return pthread_cond_timedwait_monotonic_np(c, m, ts);
}

static inline int pthread_cond_timedwait_relative_np(pthread_cond_t *c,
                                                     pthread_mutex_t *m,
                                                     const struct timespec *delay) {
  if (!delay) {
    return pthread_cond_timedwait_monotonic_np(c, m, NULL);
  }
  struct timespec until;
  int error = __c_pthread_deadline(&until, delay);
  return error ? error : pthread_cond_timedwait_monotonic_np(c, m, &until);
}

static inline int pthread_cond_timeout_np(pthread_cond_t *c, pthread_mutex_t *m,
                                          unsigned ms) {
  struct timespec delay = {ms / 1000, (ms % 1000) * 1000000};
  return pthread_cond_timedwait_relative_np(c, m, &delay);
}

#define PTHREAD_BARRIER_SERIAL_THREAD (-1)

static inline int pthread_barrier_init(pthread_barrier_t *b,
                                       const pthread_barrierattr_t *a, unsigned count) {
  if (!count || count > INT_MAX) {
    return EINVAL;
  }
  if ((a && a->shared) || count != 1) {
    return ENOTSUP;
  }
  b->count = count;
  b->cycle = 0;
  return 0;
}

static inline int pthread_barrier_wait(pthread_barrier_t *b) {
  if (b->count != 1) {
    return EINVAL;
  }
  b->cycle++;
  return PTHREAD_BARRIER_SERIAL_THREAD;
}

static inline int pthread_barrier_destroy(pthread_barrier_t *b) {
  b->count = 0;
  return 0;
}
#endif
