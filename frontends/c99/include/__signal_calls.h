#ifndef ZIRAN_SIGNAL_SEND_H
#define ZIRAN_SIGNAL_SEND_H
#include <__identity.h>

#include <limits.h>

/* Keep self and thread delivery inside the image. Only kill and killpg
 * can request delivery through the owning process service. */
static inline int __c_send_self(int thread, int number, int code, union sigval value) {
  if (number < 0 || number > 64) {
    errno = EINVAL;
    return -1;
  }
  if (!number) {
    return 0;
  }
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
  if (pid == 0 || pid == -1 || pid == INT_MIN) {
    errno = ENOTSUP;
    return -1;
  }
  if (pid > 0 && pid == getpid()) {
    union sigval value = {0};
    return __c_send_self(0, number, SI_USER, value);
  }
  zx_value request = zxv_record("child", zxv_string("signal"), "target",
                                zxv_number(pid), "signal", zxv_number(number));
  zx_value reply = zxv_call1(zxv_value_service("process"), request);
  int error = (int)zxv_as_number(zxv_get(reply, zxv_number(0)));
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}

static inline int killpg(pid_t group, int number) {
  if (group <= 1) {
    errno = group < 0 ? EINVAL : ENOTSUP;
    return -1;
  }
  return kill(-group, number);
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
