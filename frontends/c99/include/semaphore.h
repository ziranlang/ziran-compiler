#ifndef ZIRAN_C99_SEMAPHORE_H
#define ZIRAN_C99_SEMAPHORE_H
#include <__sync_deadline.h>
#include <limits.h>

typedef struct {
  int permits;
} sem_t;

/* Bionic exports these calls but does not provide named semaphores. */
#define SEM_FAILED ((sem_t *)0)

static inline sem_t *sem_open(const char *name, int flags, ...) {
  (void)name;
  (void)flags;
  errno = ENOSYS;
  return SEM_FAILED;
}

static inline int sem_close(sem_t *sem) {
  (void)sem;
  errno = ENOSYS;
  return -1;
}

static inline int sem_unlink(const char *name) {
  (void)name;
  errno = ENOSYS;
  return -1;
}

static inline int sem_init(sem_t *s, int shared, unsigned value) {
  if (value > SEM_VALUE_MAX || shared) {
    errno = value > SEM_VALUE_MAX ? EINVAL : ENOTSUP;
    return -1;
  }
  s->permits = (int)value;
  return 0;
}

static inline int sem_destroy(sem_t *s) {
  s->permits = -1;
  return 0;
}

static inline int sem_post(sem_t *s) {
  if (s->permits == SEM_VALUE_MAX) {
    errno = EOVERFLOW;
    return -1;
  }
  s->permits++;
  return 0;
}

static inline int sem_getvalue(sem_t *s, int *out) {
  *out = s->permits;
  return 0;
}

static inline int sem_trywait(sem_t *s) {
  if (!s->permits) {
    errno = EAGAIN;
    return -1;
  }
  s->permits--;
  return 0;
}

static inline int sem_clockwait(sem_t *s, clockid_t clock, const struct timespec *ts) {
  /* Bionic returns this particular error directly without setting errno. */
  if (!__c_wait_clock(clock)) {
    return EINVAL;
  }
  if (s->permits) {
    return sem_trywait(s);
  }
  errno = __c_sync_timeout(clock, ts);
  return -1;
}

static inline int sem_timedwait(sem_t *s, const struct timespec *ts) {
  return sem_clockwait(s, CLOCK_REALTIME, ts);
}

static inline int sem_timedwait_monotonic_np(sem_t *s, const struct timespec *ts) {
  return sem_clockwait(s, CLOCK_MONOTONIC, ts);
}

static inline int sem_wait(sem_t *s) {
  return sem_clockwait(s, CLOCK_REALTIME, NULL);
}
#endif
