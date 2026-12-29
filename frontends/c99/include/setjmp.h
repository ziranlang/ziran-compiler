#ifndef ZIRAN_SETJMP_H
#define ZIRAN_SETJMP_H
#include <signal.h>
#include <stdlib.h>

/* Keep the continuation in the caller frame. The helper only snapshots
 * the mask and returns the address of the opaque ZX continuation slot. */
typedef struct __c_jump {
  int token[3]; /* The frame, the activation and the site. */
  sigset_t blocked;
  int saved, onstack;
} jmp_buf[1];

typedef jmp_buf sigjmp_buf;

int __zxv_c_setjmp(int *);
void __zxv_c_longjmp(int *, int);

static inline int *__c_save_mask(jmp_buf env, int save) {
  /* Bionic terminates at the save site if the flag is neither 0 nor 1. */
  if (save != 0 && save != 1) {
    abort();
  }
  env->saved = save;
  env->onstack = __c_alt_top != NULL;
  if (save) {
    sigprocmask(SIG_BLOCK, NULL, &env->blocked);
  }
  return env->token;
}

#define setjmp(env) __zxv_c_setjmp(__c_save_mask(env, 1))
#define _setjmp(env) __zxv_c_setjmp(__c_save_mask(env, 0))
#define sigsetjmp(env, save) __zxv_c_setjmp(__c_save_mask(env, save))

static inline void longjmp(jmp_buf env, int value) {
  if (env->saved) {
    sigprocmask(SIG_SETMASK, &env->blocked, NULL);
  }
  /* Jumping past the dispatcher skips its ordinary stack restoration. */
  if (!env->onstack) {
    __c_alt_top = NULL;
  }
  __zxv_c_longjmp(env->token, value ? value : 1);
}

static inline void _longjmp(jmp_buf env, int value) {
  longjmp(env, value);
}

static inline void siglongjmp(sigjmp_buf env, int value) {
  longjmp(env, value);
}
#endif
