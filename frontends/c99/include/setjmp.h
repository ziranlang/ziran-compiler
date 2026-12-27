#ifndef ZIRAN_SETJMP_H
#define ZIRAN_SETJMP_H
#include <signal.h>
#include <stdlib.h>

/* Keep the continuation in the caller frame. The helper only snapshots
 * the mask and returns the address of the opaque ZX continuation slot. */
typedef struct __c_jump {
  __zx_value token;
  sigset_t blocked;
  int saved;
} jmp_buf[1];

typedef jmp_buf sigjmp_buf;

int __zxv_c_setjmp(__zx_value *);
void __zxv_c_longjmp(__zx_value *, int);

static inline __zx_value *__c_save_mask(jmp_buf env, int save) {
  /* Bionic terminates at the save site if the flag is neither 0 nor 1. */
  if (save != 0 && save != 1) {
    _Exit(127);
  }
  env->saved = save;
  if (save) {
    sigprocmask(SIG_BLOCK, NULL, &env->blocked);
  }
  return &env->token;
}

#define setjmp(env) __zxv_c_setjmp(__c_save_mask(env, 1))
#define _setjmp(env) __zxv_c_setjmp(__c_save_mask(env, 0))
#define sigsetjmp(env, save) __zxv_c_setjmp(__c_save_mask(env, save))

static inline void longjmp(jmp_buf env, int value) {
  if (env->saved) {
    sigprocmask(SIG_SETMASK, &env->blocked, NULL);
  }
  __zxv_c_longjmp(&env->token, value ? value : 1);
}

static inline void _longjmp(jmp_buf env, int value) {
  longjmp(env, value);
}

static inline void siglongjmp(sigjmp_buf env, int value) {
  longjmp(env, value);
}
#endif
