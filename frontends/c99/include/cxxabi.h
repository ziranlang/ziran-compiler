#ifndef ZIRAN_C99_CXXABI_H
#define ZIRAN_C99_CXXABI_H
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <stdio.h>

/* The Android system C++ ABI, callable from C. A guard belongs to the
 * caller. The image runs one C thread. The low byte is the completion
 * flag and the next byte marks initialization in progress. */
typedef uint64_t __guard;

static inline int __cxa_guard_acquire(__guard *guard) {
  if (*guard & 1) {
    return 0;
  }
  if (*guard & 0x100) {
    /* Recursive initialization of the same static cannot complete. */
    abort();
  }
  *guard = 0x100;
  return 1;
}

static inline void __cxa_guard_abort(__guard *guard) {
  *guard = 0;
}

static inline void __cxa_guard_release(__guard *guard) {
  *guard = 1;
}

static inline void __cxa_pure_virtual(void) {
  fputs("Pure virtual function called. Are you calling virtual methods from a "
        "destructor?\n",
        stderr);
  fflush(stderr);
  abort();
}

static const unsigned char _ZSt7nothrow = 0;

static inline void *__c_operator_new(size_t size, int nothrow) {
  void *p = __c_aligned_allocate(16, size);
  if (!p) {
    errno = ENOMEM;
    if (!nothrow) {
      abort();
    }
  }
  return p;
}

/* The image has a 32-bit size_t. LP64 references use m in place of j. */
static inline void *_Znwj(size_t size) {
  return __c_operator_new(size, 0);
}

static inline void *_Znaj(size_t size) {
  return __c_operator_new(size, 0);
}

static inline void *_ZnwjRKSt9nothrow_t(size_t size, const void *tag) {
  (void)tag;
  return __c_operator_new(size, 1);
}

static inline void *_ZnajRKSt9nothrow_t(size_t size, const void *tag) {
  (void)tag;
  return __c_operator_new(size, 1);
}

#define _Znwm _Znwj
#define _Znam _Znaj
#define _ZnwmRKSt9nothrow_t _ZnwjRKSt9nothrow_t
#define _ZnamRKSt9nothrow_t _ZnajRKSt9nothrow_t

static inline void _ZdlPv(void *p) {
  free(p);
}

static inline void _ZdaPv(void *p) {
  free(p);
}

static inline void _ZdlPvRKSt9nothrow_t(void *p, const void *tag) {
  (void)tag;
  free(p);
}

static inline void _ZdaPvRKSt9nothrow_t(void *p, const void *tag) {
  (void)tag;
  free(p);
}
#endif
