#ifndef ZIRAN_C99_SIGNAL_STACK_H
#define ZIRAN_C99_SIGNAL_STACK_H
#include <stddef.h>
#include <stdint.h>
#include <errno.h>

#define SA_ONSTACK 0x08000000
#define SS_ONSTACK 1
#define SS_DISABLE 2
#define MINSIGSTKSZ 2048
#define SIGSTKSZ 8192

typedef struct sigaltstack {
  void *ss_sp;
  int ss_flags;
  size_t ss_size;
} stack_t;

stack_t __c_alt_stack;
unsigned char *__c_alt_top;

static inline int sigaltstack(const stack_t *next, stack_t *old) {
  stack_t prior = __c_alt_stack;
  prior.ss_flags = __c_alt_top ? SS_ONSTACK : prior.ss_size ? 0 : SS_DISABLE;
  if (next) {
    if (__c_alt_top) {
      errno = EPERM;
      return -1;
    }
    if (next->ss_flags != 0 && next->ss_flags != SS_DISABLE &&
        next->ss_flags != SS_ONSTACK) {
      errno = EINVAL;
      return -1;
    }
    if (next->ss_flags == SS_DISABLE) {
      __c_alt_stack.ss_size = 0;
      __c_alt_stack.ss_sp = NULL;
    } else {
      if (next->ss_size < MINSIGSTKSZ) {
        errno = ENOMEM;
        return -1;
      }
      __c_alt_stack = *next;
    }
  }
  if (old) {
    *old = prior;
  }
  return 0;
}

void __zxv_c_terminate(int, int);

/* C frames grow down from the aligned end of the caller's stack. The
 * compiler pairs each reservation with its release, including unwinds. */
static inline unsigned char *__c_alt_frame(size_t enter, size_t leave) {
  if (!__c_alt_top) {
    return NULL;
  }
  if (!enter) {
    __c_alt_top += leave;
    return NULL;
  }
  uintptr_t low = (uintptr_t)__c_alt_stack.ss_sp;
  uintptr_t top = (uintptr_t)__c_alt_top;
  if (top < low || top - low < enter) {
    __zxv_c_terminate(1, 2);
  }
  __c_alt_top -= enter;
  for (size_t i = 0; i < enter; ++i) {
    __c_alt_top[i] = 0;
  }
  return __c_alt_top;
}
#endif
