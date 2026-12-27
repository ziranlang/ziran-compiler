#ifndef ZIRAN_C99_THREADS_H
#define ZIRAN_C99_THREADS_H
#include <pthread.h>

static inline void thrd_yield(void) {
  sched_yield();
}

typedef pthread_t thrd_t;
typedef pthread_once_t once_flag;
typedef pthread_key_t tss_t;
typedef void (*tss_dtor_t)(void *);
typedef pthread_mutex_t mtx_t;
typedef pthread_cond_t cnd_t;
#define ONCE_FLAG_INIT PTHREAD_ONCE_INIT
#define TSS_DTOR_ITERATIONS PTHREAD_DESTRUCTOR_ITERATIONS

enum { mtx_plain = 1, mtx_recursive = 2, mtx_timed = 4 };

enum {
  thrd_success = 0,
  thrd_busy = 1,
  thrd_error = 2,
  thrd_nomem = 3,
  thrd_timedout = 4
};

static inline int __c_thread_status(int error) {
  if (!error) {
    return thrd_success;
  }
  if (error == ETIMEDOUT) {
    return thrd_timedout;
  }
  if (error == EBUSY) {
    return thrd_busy;
  }
  if (error == ENOMEM) {
    return thrd_nomem;
  }
  return thrd_error;
}

static inline thrd_t thrd_current(void) {
  return pthread_self();
}

static inline int thrd_equal(thrd_t a, thrd_t b) {
  return pthread_equal(a, b);
}

static inline int thrd_sleep(const struct timespec *delay, struct timespec *remaining) {
  int error = clock_nanosleep(CLOCK_MONOTONIC, 0, delay, remaining);
  if (error == EINTR) {
    return -1;
  }
  return error ? -2 : 0;
}

static inline void call_once(once_flag *flag, void (*init)(void)) {
  pthread_once(flag, init);
}

static inline int tss_create(tss_t *key, tss_dtor_t destroy) {
  return __c_thread_status(pthread_key_create(key, destroy));
}

static inline void tss_delete(tss_t key) {
  pthread_key_delete(key);
}

static inline int tss_set(tss_t key, void *value) {
  return __c_thread_status(pthread_setspecific(key, value));
}

static inline void *tss_get(tss_t key) {
  return pthread_getspecific(key);
}

static inline int mtx_init(mtx_t *m, int type) {
  int mode = type & ~mtx_recursive;
  if (mode != mtx_plain && mode != mtx_timed) {
    return thrd_error;
  }
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  if (type & mtx_recursive) {
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  }
  int error = pthread_mutex_init(m, &attr);
  pthread_mutexattr_destroy(&attr);
  return __c_thread_status(error);
}

static inline void mtx_destroy(mtx_t *m) {
  pthread_mutex_destroy(m);
}

static inline int mtx_lock(mtx_t *m) {
  return __c_thread_status(pthread_mutex_lock(m));
}

static inline int mtx_trylock(mtx_t *m) {
  return __c_thread_status(pthread_mutex_trylock(m));
}

static inline int mtx_unlock(mtx_t *m) {
  return __c_thread_status(pthread_mutex_unlock(m));
}

static inline int mtx_timedlock(mtx_t *m, const struct timespec *ts) {
  return __c_thread_status(pthread_mutex_timedlock(m, ts));
}

static inline int cnd_init(cnd_t *c) {
  return __c_thread_status(pthread_cond_init(c, NULL));
}

static inline int cnd_signal(cnd_t *c) {
  return __c_thread_status(pthread_cond_signal(c));
}

static inline int cnd_broadcast(cnd_t *c) {
  return __c_thread_status(pthread_cond_broadcast(c));
}

static inline int cnd_timedwait(cnd_t *c, mtx_t *m, const struct timespec *ts) {
  return __c_thread_status(pthread_cond_timedwait(c, m, ts));
}

static inline void cnd_destroy(cnd_t *c) {
  pthread_cond_destroy(c);
}
#endif
