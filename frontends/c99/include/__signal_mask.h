#ifndef ZIRAN_C99_LIBC_SIGNAL_MASK_H
#define ZIRAN_C99_LIBC_SIGNAL_MASK_H
#include <__sigset.h>
#include <__signal_stack.h>
#include <stddef.h>

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000U

typedef __c_handler sighandler_t;
typedef __c_handler sig_t;

static inline void __c_hold(int number) {
  (void)number;
}

#define SIG_HOLD __c_hold

/* A portable image has one execution context. Host process and thread masks
 * are never read or modified. Each queue coalesces standard signals independently. */
struct sigaction {
  __c_handler sa_handler;
  sigset_t sa_mask;
  int sa_flags;
};

struct sigaction64 {
  __c_handler sa_handler;
  sigset64_t sa_mask;
  int sa_flags;
};

struct __c_disposition {
  struct sigaction action;
  int ignored;
  unsigned pending;
};
struct __c_disposition __c_signals[65];

/* Bionic starts with the reserved signal 32 blocked. Direct kernel mask
 * operations may later change it, including across delivery and queries. */
struct __c_mask_state {
  sigset_t mask;
  int initialized;
};
struct __c_mask_state __c_process_mask;

/* Share tentative storage between translation units. A zero mask is a
 * valid result of a raw signal operation, so track first use separately. */
static inline sigset_t *__c_blocked_mask(void) {
  if (!__c_process_mask.initialized) {
    __c_process_mask.mask.words[0] = 0x80000000U;
    __c_process_mask.initialized = 1;
  }
  return &__c_process_mask.mask;
}

#define __c_blocked (*__c_blocked_mask())
sigset_t __c_pending;
unsigned long __c_signal_generation;
unsigned long __c_signal_handled;
#include <__signal_queue.h>

static inline void __c_kernel_mask(sigset_t *mask) {
  sigdelset(mask, SIGKILL);
  sigdelset(mask, SIGSTOP);
}

static inline void __c_mask_sanitize(sigset_t *mask) {
  __c_kernel_mask(mask);
  /* Bionic keeps bit 32 blocked and bits 33 through 41 unblocked. */
  mask->words[0] |= 0x80000000U;
  mask->words[1] &= ~0x1ffU;
}

static inline int __c_signal_valid(int number) {
  if (number <= 0 || number > 64) {
    errno = EINVAL;
    return 0;
  }
  return 1;
}

static inline int __c_sigaction(int number, const struct sigaction *action,
                                struct sigaction *old, int raw) {
  if (!__c_signal_valid(number) ||
      (action && (number == SIGKILL || number == SIGSTOP ||
                  action->sa_handler == SIG_ERR || action->sa_handler == SIG_HOLD))) {
    errno = EINVAL;
    return -1;
  }
  struct __c_disposition *entry = &__c_signals[number];
  struct sigaction previous = entry->action;
  if (entry->ignored) {
    previous.sa_handler = SIG_IGN;
  }
  if (action) {
    entry->action = *action;
    entry->ignored = action->sa_handler == SIG_IGN;
    if (entry->ignored) {
      while (entry->pending) {
        __c_dequeue(number, NULL);
      }
    }
    if (raw) {
      __c_kernel_mask(&entry->action.sa_mask);
    } else {
      __c_mask_sanitize(&entry->action.sa_mask);
    }
  }
  if (old) {
    *old = previous;
  }
  return 0;
}

static inline int sigaction(int number, const struct sigaction *action,
                            struct sigaction *old) {
  return __c_sigaction(number, action, old, 0);
}

/* The legacy LP32 entry point transfers only the low mask word. The image
 * uses two words for sigset_t, including when both arguments alias. */
static inline int __sigaction(int number, const struct sigaction *action,
                              struct sigaction *old) {
  struct sigaction next;
  if (action) {
    next = *action;
    next.sa_mask.words[1] = 0;
  }
  int result = __c_sigaction(number, action ? &next : NULL, old, 1);
  if (!result && old) {
    old->sa_mask.words[1] = 0;
  }
  return result;
}

static inline int __c_sigaction64(int number, const struct sigaction64 *action,
                                  struct sigaction64 *old, int raw) {
  struct sigaction next, previous;
  if (action) {
    next.sa_flags = action->sa_flags;
    next.sa_handler = action->sa_handler;
    next.sa_mask = action->sa_mask;
  }
  int result =
      __c_sigaction(number, action ? &next : NULL, old ? &previous : NULL, raw);
  if (!result && old) {
    old->sa_flags = previous.sa_flags;
    old->sa_handler = previous.sa_handler;
    old->sa_mask = previous.sa_mask;
  }
  return result;
}

static inline int sigaction64(int number, const struct sigaction64 *action,
                              struct sigaction64 *old) {
  return __c_sigaction64(number, action, old, 0);
}

static inline int __rt_sigaction(int number, const struct sigaction64 *action,
                                 struct sigaction64 *old, size_t size) {
  if (size != sizeof(sigset64_t)) {
    errno = EINVAL;
    return -1;
  }
  return __c_sigaction64(number, action, old, 1);
}

static inline __c_handler signal(int number, __c_handler handler) {
  struct sigaction next, previous;
  next.sa_handler = handler;
  next.sa_flags = SA_RESTART;
  sigemptyset(&next.sa_mask);
  if (sigaction(number, &next, &previous)) {
    return SIG_ERR;
  }
  return previous.sa_handler;
}

static inline int siginterrupt(int number, int interrupt) {
  struct sigaction action;
  if (sigaction(number, NULL, &action)) {
    return -1;
  }
  if (interrupt) {
    action.sa_flags &= ~SA_RESTART;
  } else {
    action.sa_flags |= SA_RESTART;
  }
  return sigaction(number, &action, NULL);
}

static inline int __c_deliver(int number) {
  struct __c_disposition *entry = &__c_signals[number];
  if (sigismember(&__c_blocked, number)) {
    union sigval value = {0};
    return __c_enqueue(number, 1, SI_TKILL, value);
  }
  if (entry->ignored) {
    return 0;
  }
  struct sigaction action = entry->action;
  if (!action.sa_handler) {
    return -1;
  }
  sigset_t saved = __c_blocked;
  __c_blocked.words[0] |= action.sa_mask.words[0];
  __c_blocked.words[1] |= action.sa_mask.words[1];
  if (!(action.sa_flags & SA_NODEFER)) {
    sigaddset(&__c_blocked, number);
  }
  if (action.sa_flags & SA_RESETHAND) {
    entry->action.sa_handler = SIG_DFL;
  }
  unsigned char *saved_top = __c_alt_top;
  if ((action.sa_flags & SA_ONSTACK) && !saved_top && __c_alt_stack.ss_size) {
    uintptr_t end = (uintptr_t)__c_alt_stack.ss_sp + __c_alt_stack.ss_size;
    __c_alt_top = (unsigned char *)(end & ~(uintptr_t)15);
  }
  action.sa_handler(number);
  __c_alt_top = saved_top;
  ++__c_signal_handled;
  __c_blocked = saved;
  return 0;
}

static inline void __c_signal_flush(void) {
  while ((__c_pending.words[0] & ~__c_blocked.words[0]) ||
         (__c_pending.words[1] & ~__c_blocked.words[1])) {
    sigset_t allowed = __c_pending;
    allowed.words[0] &= ~__c_blocked.words[0];
    allowed.words[1] &= ~__c_blocked.words[1];
    int number = __c_next_signal(&allowed);
    if (!number) {
      break;
    }
    __c_dequeue(number, NULL);
    __c_deliver(number);
  }
}

static inline int raise(int number) {
  if (!__c_signal_valid(number)) {
    return -1;
  }
  int result = __c_deliver(number);
  __c_signal_flush();
  return result;
}

static inline int __c_change_mask(int how, const sigset_t *set, sigset_t *old,
                                  int raw) {
  if (__c_poll_intervals) {
    __c_poll_intervals();
  }
  sigset_t current = __c_blocked;
  if (set) {
    if (how == SIG_SETMASK) {
      __c_blocked = *set;
    } else if (how == SIG_BLOCK) {
      __c_blocked.words[0] |= set->words[0];
      __c_blocked.words[1] |= set->words[1];
    } else if (how == SIG_UNBLOCK) {
      __c_blocked.words[0] &= ~set->words[0];
      __c_blocked.words[1] &= ~set->words[1];
    } else {
      return EINVAL;
    }
    if (raw) {
      __c_kernel_mask(&__c_blocked);
    } else {
      __c_mask_sanitize(&__c_blocked);
    }
  }
  if (old) {
    *old = current;
  }
  if (set) {
    __c_signal_flush();
  }
  return 0;
}

static inline int pthread_sigmask(int how, const sigset_t *set, sigset_t *old) {
  return __c_change_mask(how, set, old, 0);
}

static inline int __rt_sigprocmask(int how, const sigset64_t *set, sigset64_t *old,
                                   size_t size) {
  int error = size == sizeof(sigset64_t) ? __c_change_mask(how, set, old, 1) : EINVAL;
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}

static inline int pthread_sigmask64(int how, const sigset64_t *set, sigset64_t *old) {
  return pthread_sigmask(how, set, old);
}

static inline int sigprocmask(int how, const sigset_t *set, sigset_t *old) {
  int error = pthread_sigmask(how, set, old);
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}

static inline int sigprocmask64(int how, const sigset64_t *set, sigset64_t *old) {
  return sigprocmask(how, set, old);
}

static inline int sigpending(sigset_t *set) {
  if (__c_poll_intervals) {
    __c_poll_intervals();
  }
  *set = __c_pending;
  return 0;
}

static inline int sigpending64(sigset64_t *set) {
  return sigpending(set);
}

/* rt_sigpending accepts a short output and leaves the unused bytes alone. */
static inline int __rt_sigpending(sigset64_t *out, size_t size) {
  if (size > sizeof *out || (size && !out)) {
    errno = size > sizeof *out ? EINVAL : EFAULT;
    return -1;
  }
  sigset64_t pending;
  sigpending64(&pending);
  for (size_t i = 0; i < size; ++i) {
    ((unsigned char *)out)[i] = ((unsigned char *)&pending)[i];
  }
  return 0;
}

static inline int sighold(int number) {
  sigset_t set;
  sigemptyset(&set);
  if (sigaddset(&set, number)) {
    return -1;
  }
  return sigprocmask(SIG_BLOCK, &set, NULL);
}

static inline int sigrelse(int number) {
  sigset_t set;
  sigemptyset(&set);
  if (sigaddset(&set, number)) {
    return -1;
  }
  return sigprocmask(SIG_UNBLOCK, &set, NULL);
}

static inline int sigignore(int number) {
  return signal(number, SIG_IGN) == SIG_ERR ? -1 : 0;
}

static inline __c_handler sigset(int number, __c_handler handler) {
  if (!__c_signal_valid(number)) {
    return SIG_ERR;
  }
  int held = sigismember(&__c_blocked, number);
  struct sigaction old;
  if (handler == SIG_HOLD) {
    if (sigaction(number, NULL, &old) || sighold(number)) {
      return SIG_ERR;
    }
  } else {
    struct sigaction next;
    next.sa_handler = handler;
    next.sa_flags = 0;
    sigemptyset(&next.sa_mask);
    if (sigaction(number, &next, &old) || sigrelse(number)) {
      return SIG_ERR;
    }
  }
  return held ? SIG_HOLD : old.sa_handler;
}

static inline int sigblock(int bits) {
  sigset_t mask, old;
  sigemptyset(&mask);
  mask.words[0] = bits;
  sigprocmask(SIG_BLOCK, &mask, &old);
  return (int)old.words[0];
}

static inline int sigsetmask(int bits) {
  sigset_t mask, old;
  sigemptyset(&mask);
  mask.words[0] = bits;
  sigprocmask(SIG_SETMASK, &mask, &old);
  return (int)old.words[0];
}
#endif
