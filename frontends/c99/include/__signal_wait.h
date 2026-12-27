#ifndef ZIRAN_C99_SIGNAL_WAIT_H
#define ZIRAN_C99_SIGNAL_WAIT_H
#include <__identity.h>
#include <__clock_wait.h>

#define SI_TKILL (-6)

typedef struct {
  int si_signo, si_errno, si_code;
  pid_t si_pid;
  uid_t si_uid;
} siginfo_t;

/* Only signals raised inside the image are consumed. Process and thread
 * masks in the host remain independent of the program's disposition table. */
static inline int __c_pending_signal(const sigset_t *mask, int consume) {
  if (!((__c_pending.words[0] & mask->words[0]) ||
        (__c_pending.words[1] & mask->words[1]))) {
    return 0;
  }
  for (int i = 1; i <= 64; i++) {
    if (__c_signals[i].pending && sigismember(mask, i)) {
      if (consume && !--__c_signals[i].pending) {
        sigdelset(&__c_pending, i);
      }
      return i;
    }
  }
  return 0;
}

static inline int sigtimedwait64(const sigset64_t *mask, siginfo_t *info,
                                 const struct timespec *timeout) {
  if (timeout &&
      (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000)) {
    errno = EINVAL;
    return -1;
  }
  int number = __c_pending_signal(mask, 1);
  if (!number) {
    if (!timeout) {
      errno = ENOTSUP;
      return -1;
    }
    if ((timeout->tv_sec || timeout->tv_nsec) && nanosleep(timeout, NULL) < 0) {
      return -1;
    }
    errno = EAGAIN;
    return -1;
  }
  if (info) {
    info->si_signo = number;
    info->si_errno = 0;
    info->si_code = SI_TKILL;
    info->si_pid = getpid();
    info->si_uid = getuid();
  }
  return number;
}

static inline int sigtimedwait(const sigset_t *mask, siginfo_t *info,
                               const struct timespec *timeout) {
  return sigtimedwait64(mask, info, timeout);
}

static inline int sigwaitinfo64(const sigset64_t *mask, siginfo_t *info) {
  return sigtimedwait64(mask, info, NULL);
}

static inline int sigwaitinfo(const sigset_t *mask, siginfo_t *info) {
  return sigwaitinfo64(mask, info);
}

static inline int sigwait64(const sigset64_t *mask, int *out) {
  int number = __c_pending_signal(mask, 1);
  if (!number) {
    return ENOTSUP;
  }
  *out = number;
  return 0;
}

static inline int sigwait(const sigset_t *mask, int *out) {
  return sigwait64(mask, out);
}

static inline int __c_interrupt_wait(const sigset_t *mask) {
  sigset_t temporary = *mask, old;
  __c_mask_sanitize(&temporary);
  if ((__c_pending.words[0] & ~temporary.words[0]) ||
      (__c_pending.words[1] & ~temporary.words[1])) {
    sigprocmask(SIG_SETMASK, &temporary, &old);
    sigprocmask(SIG_SETMASK, &old, NULL);
    return 1;
  }
  return 0;
}

static inline int sigsuspend64(const sigset64_t *mask) {
  errno = __c_interrupt_wait(mask) ? EINTR : ENOTSUP;
  return -1;
}

static inline int sigsuspend(const sigset_t *mask) {
  return sigsuspend64(mask);
}

static inline int sigpause(int number) {
  sigset_t mask = __c_blocked;
  if (sigdelset(&mask, number) < 0) {
    return -1;
  }
  return sigsuspend(&mask);
}
#endif
