#ifndef ZIRAN_SIGNAL_SEND_H
#define ZIRAN_SIGNAL_SEND_H
#include <__identity.h>

/* Signal delivery is confined to the current image. Never forward a guest
 * request to a host process, group, or native thread. */
static inline int __c_send_self(int thread, int number, int code, union sigval value) {
  if (number < 0 || number > 64) {
    errno = EINVAL;
    return -1;
  }
  if (!number) {
    return 0;
  }
  __c_mask_sanitize(&__c_blocked);
  if (sigismember(&__c_blocked, number)) {
    return __c_enqueue(number, thread, code, value);
  }
  if (__c_deliver(number)) {
    errno = ENOTSUP;
    return -1;
  }
  __c_signal_flush();
  return 0;
}

static inline int kill(pid_t pid, int number) {
  if (pid <= 0) {
    errno = ENOTSUP;
    return -1;
  }
  if (pid != getpid()) {
    errno = ESRCH;
    return -1;
  }
  union sigval value = {0};
  return __c_send_self(0, number, SI_USER, value);
}

static inline int tgkill(pid_t pid, pid_t tid, int number) {
  if (pid <= 0 || tid <= 0) {
    errno = EINVAL;
    return -1;
  }
  if (pid != getpid() || tid != gettid()) {
    errno = ESRCH;
    return -1;
  }
  union sigval value = {0};
  return __c_send_self(1, number, SI_TKILL, value);
}

static inline int sigqueue(pid_t pid, int number, union sigval value) {
  if (pid <= 0) {
    errno = ENOTSUP;
    return -1;
  }
  if (pid != getpid()) {
    errno = ESRCH;
    return -1;
  }
  return __c_send_self(0, number, SI_QUEUE, value);
}

static inline int __c_pthread_send(pid_t thread, int number, int code,
                                   union sigval value) {
  int saved = errno;
  int error = thread != gettid()                      ? ESRCH
              : __c_send_self(1, number, code, value) ? errno
                                                      : 0;
  errno = saved;
  return error;
}

static inline int pthread_kill(pid_t thread, int number) {
  union sigval value = {0};
  return __c_pthread_send(thread, number, SI_TKILL, value);
}

static inline int pthread_sigqueue(pid_t thread, int number, union sigval value) {
  return __c_pthread_send(thread, number, SI_QUEUE, value);
}
#endif
