#ifndef ZIRAN_C99_SIGNAL_WAIT_H
#define ZIRAN_C99_SIGNAL_WAIT_H
#include <__identity.h>
#include <__clock_wait.h>

#include <__signal_calls.h>

typedef struct {
  int si_signo, si_errno, si_code;
  pid_t si_pid;
  uid_t si_uid;
  union sigval si_value;
} siginfo_t;

/* Only signals raised inside the image are consumed. Process and thread
 * masks in the host remain independent of the program's disposition table. */
static inline int __c_take_signal(const sigset_t *mask, int consume,
                                  struct __c_sigrecord *out) {
  if (__c_poll_intervals) {
    __c_poll_intervals();
  }
  if (!((__c_pending.words[0] & mask->words[0]) ||
        (__c_pending.words[1] & mask->words[1]))) {
    return 0;
  }
  int number = __c_next_signal(mask);
  if (number && consume) {
    __c_dequeue(number, out);
  }
  return number;
}

static inline int __c_pending_signal(const sigset_t *mask, int consume) {
  return __c_take_signal(mask, consume, NULL);
}

static inline int sigtimedwait64(const sigset64_t *mask, siginfo_t *info,
                                 const struct timespec *timeout) {
  if (timeout &&
      (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000)) {
    errno = EINVAL;
    return -1;
  }
  struct __c_sigrecord record;
  int number = __c_take_signal(mask, 1, &record);
  if (!number) {
    struct timespec limit;
    if (__c_poll_intervals && sigismember(mask, SIGALRM)) {
      long long left = __c_poll_intervals();
      if (left) {
        limit.tv_sec = (long)(left / 1000000LL);
        limit.tv_nsec = (long)(left % 1000000LL) * 1000;
        if (!timeout || limit.tv_sec < timeout->tv_sec ||
            (limit.tv_sec == timeout->tv_sec && limit.tv_nsec < timeout->tv_nsec)) {
          timeout = &limit;
        }
      }
      number = __c_take_signal(mask, 1, &record);
    }
    if (!number) {
      if (!timeout) {
        errno = ENOTSUP;
        return -1;
      }
      if ((timeout->tv_sec || timeout->tv_nsec) && nanosleep(timeout, NULL) < 0) {
        return -1;
      }
      number = __c_take_signal(mask, 1, &record);
      if (!number) {
        errno = EAGAIN;
        return -1;
      }
    }
  }
  if (info) {
    info->si_signo = number;
    info->si_errno = 0;
    info->si_code = record.code;
    info->si_value = record.value;
    info->si_pid = record.code == SI_KERNEL ? 0 : getpid();
    info->si_uid = record.code == SI_KERNEL ? 0 : getuid();
  }
  return number;
}

static inline int __rt_sigtimedwait(const sigset64_t *mask, siginfo_t *info,
                                    const struct timespec *timeout, size_t size) {
  if (size != sizeof *mask || !mask) {
    errno = size != sizeof *mask ? EINVAL : EFAULT;
    return -1;
  }
  return sigtimedwait64(mask, info, timeout);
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

static inline int __c_interrupt_mask(sigset_t temporary) {
  sigset_t old;
  __c_kernel_mask(&temporary);
  if ((__c_pending.words[0] & ~temporary.words[0]) ||
      (__c_pending.words[1] & ~temporary.words[1])) {
    __c_change_mask(SIG_SETMASK, &temporary, &old, 1);
    __c_change_mask(SIG_SETMASK, &old, NULL, 1);
    return 1;
  }
  return 0;
}

static inline int __c_interrupt_wait(const sigset_t *mask) {
  sigset_t temporary = *mask;
  __c_mask_sanitize(&temporary);
  return __c_interrupt_mask(temporary);
}

static inline int __rt_sigsuspend(const sigset64_t *mask, size_t size) {
  if (size != sizeof *mask || !mask) {
    errno = size != sizeof *mask ? EINVAL : EFAULT;
    return -1;
  }
  errno = __c_interrupt_mask(*mask) ? EINTR : ENOTSUP;
  return -1;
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
