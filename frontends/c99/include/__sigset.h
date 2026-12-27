#ifndef ZIRAN_SIGSET_H
#define ZIRAN_SIGSET_H
#include <errno.h>

/* Like 64-bit Bionic, the portable target has 64-bit signal sets. These
 * functions only manipulate the caller's set, never the host signal mask. */
typedef struct {
  unsigned words[2];
} sigset_t;

typedef sigset_t sigset64_t;

static inline int sigemptyset(sigset_t *set) {
  set->words[0] = 0;
  set->words[1] = 0;
  return 0;
}

static inline int sigfillset(sigset_t *set) {
  set->words[0] = ~0U;
  set->words[1] = ~0U;
  return 0;
}

static inline unsigned __c_signal_bit(int number) {
  if (number < 1 || number > 64) {
    errno = EINVAL;
    return 0;
  }
  return 1U << ((number - 1) % 32);
}

static inline int sigaddset(sigset_t *set, int number) {
  unsigned bit = __c_signal_bit(number);
  if (!bit) {
    return -1;
  }
  set->words[(number - 1) / 32] |= bit;
  return 0;
}

static inline int sigdelset(sigset_t *set, int number) {
  unsigned bit = __c_signal_bit(number);
  if (!bit) {
    return -1;
  }
  set->words[(number - 1) / 32] &= ~bit;
  return 0;
}

static inline int sigismember(const sigset_t *set, int number) {
  unsigned bit = __c_signal_bit(number);
  if (!bit) {
    return -1;
  }
  return (set->words[(number - 1) / 32] & bit) != 0;
}

static inline int sigemptyset64(sigset64_t *set) {
  return sigemptyset(set);
}

static inline int sigfillset64(sigset64_t *set) {
  return sigfillset(set);
}

static inline int sigaddset64(sigset64_t *set, int number) {
  return sigaddset(set, number);
}

static inline int sigdelset64(sigset64_t *set, int number) {
  return sigdelset(set, number);
}

static inline int sigismember64(const sigset64_t *set, int number) {
  return sigismember(set, number);
}
#endif
