#ifndef ZIRAN_C99_PTHREAD_LOCAL_H
#define ZIRAN_C99_PTHREAD_LOCAL_H
#include <__identity.h>
#include <limits.h>

static inline pthread_t pthread_self(void) {
  return __ztask_current ? -__ztask_pool[__ztask_current].id : gettid();
}

static inline int pthread_equal(pthread_t a, pthread_t b) {
  return a == b;
}

static inline pid_t pthread_gettid_np(pthread_t thread) {
  return thread;
}

static inline int pthread_getcpuclockid(pthread_t thread, clockid_t *clock) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  zx_value result = zxv_call1(zxv_native("time.clock"), zxv_number(5));
  int error = (int)zxv_as_number(zxv_get(result, zxv_number(0)));
  if (!error) {
    *clock = (clockid_t)zxv_as_number(zxv_get(result, zxv_number(1)));
  }
  return error;
}

static inline int pthread_getschedparam(pthread_t thread, int *policy,
                                        struct sched_param *param) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  int previous = errno;
  int current = sched_getscheduler(thread);
  int error = current < 0 || sched_getparam(thread, param) < 0 ? errno : 0;
  if (!error) {
    *policy = current;
  }
  errno = previous;
  return error;
}

/* pthread setters return the error number and leave the caller's errno alone. */
static inline int pthread_setschedparam(pthread_t thread, int policy,
                                        const struct sched_param *param) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  int previous = errno;
  int error = sched_setscheduler(thread, policy, param) < 0 ? errno : 0;
  errno = previous;
  return error;
}

static inline int pthread_setschedprio(pthread_t thread, int priority) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  struct sched_param param = {priority};
  int previous = errno;
  int error = sched_setparam(thread, &param) < 0 ? errno : 0;
  errno = previous;
  return error;
}

static inline int pthread_getname_np(pthread_t thread, char *buffer, size_t size) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  if (size < 16) {
    return ERANGE;
  }
  zx_value data = zxv_call2(zxv_native("host.scheduler"), zxv_number(6), zxv_number(0));
  int error = (int)__c_info_field(data, 0);
  if (error) {
    return error;
  }
  zx_value name = zxv_get(data, zxv_number(1));
  for (int i = 0; i < 16; i++) {
    buffer[i] = (char)zxv_char_code(name, i);
  }
  return 0;
}

static inline int pthread_setname_np(pthread_t thread, const char *name) {
  if (thread != pthread_self()) {
    return ESRCH;
  }
  zx_value bytes = zxv_array();
  for (int i = 0; name[i]; i++) {
    if (i == 15) {
      return ERANGE;
    }
    zxv_append(bytes, zxv_number((unsigned char)name[i]));
  }
  zx_value data =
      zxv_call3(zxv_native("host.scheduler"), zxv_number(7), zxv_number(0), bytes);
  return (int)__c_info_field(data, 0);
}

/* As with once and local keys, all translation units share the single
 * executing image thread's stack. Unlink before invoking user code. */
typedef void (*__pthread_cleanup_func_t)(void *);

typedef struct __pthread_cleanup_t {
  struct __pthread_cleanup_t *__cleanup_prev;
  __pthread_cleanup_func_t __cleanup_routine;
  void *__cleanup_arg;
} __pthread_cleanup_t;

__pthread_cleanup_t *__c_cleanup_frames[ZTASK_SLOTS];
#define __c_cleanup_top __c_cleanup_frames[__ztask_current]

static inline void __pthread_cleanup_push(__pthread_cleanup_t *frame,
                                          __pthread_cleanup_func_t routine, void *arg) {
  frame->__cleanup_prev = __c_cleanup_top;
  frame->__cleanup_routine = routine;
  frame->__cleanup_arg = arg;
  __c_cleanup_top = frame;
}

static inline void __pthread_cleanup_pop(__pthread_cleanup_t *frame, int execute) {
  __c_cleanup_top = frame->__cleanup_prev;
  if (execute && frame->__cleanup_routine) {
    frame->__cleanup_routine(frame->__cleanup_arg);
  }
}

#define pthread_cleanup_push(routine, arg)                                             \
  do {                                                                                 \
    __pthread_cleanup_t __c_cleanup_frame;                                             \
    __pthread_cleanup_push(&__c_cleanup_frame, (routine), (arg));
#define pthread_cleanup_pop(execute)                                                   \
  __pthread_cleanup_pop(&__c_cleanup_frame, (execute));                                \
  }                                                                                    \
  while (0)

#define PTHREAD_ONCE_INIT 0

static inline int pthread_once(pthread_once_t *control, void (*initialize)(void)) {
  while (*control == 1) {
    ztask_park(control, 0, NULL);
  }
  if (!*control) {
    *control = 1;
    initialize();
    *control = 2;
    ztask_notify(control, 1);
  }
  return 0;
}

/* Keys are shared, values belong to an execution slot. */
struct __c_key_slot {
  unsigned generation;
  void *value[ZTASK_SLOTS];
  void (*destroy)(void *);
};
struct __c_key_slot __c_thread_keys[PTHREAD_KEYS_MAX];

static inline int pthread_key_create(pthread_key_t *key, void (*destroy)(void *)) {
  for (unsigned i = 0; i < PTHREAD_KEYS_MAX; i++) {
    struct __c_key_slot *slot = &__c_thread_keys[i];
    if (!(slot->generation & 1)) {
      slot->generation = (slot->generation + 1) & 0x1ffffffU;
      for (int i = 0; i < ZTASK_SLOTS; ++i) {
        slot->value[i] = NULL;
      }
      slot->destroy = destroy;
      *key = slot->generation * PTHREAD_KEYS_MAX + i;
      return 0;
    }
  }
  return EAGAIN;
}

static inline struct __c_key_slot *__c_key_get(pthread_key_t key) {
  struct __c_key_slot *slot = &__c_thread_keys[key % PTHREAD_KEYS_MAX];
  if (!(slot->generation & 1) || slot->generation != key / PTHREAD_KEYS_MAX) {
    return NULL;
  }
  return slot;
}

static inline int pthread_key_delete(pthread_key_t key) {
  struct __c_key_slot *slot = __c_key_get(key);
  if (!slot) {
    return EINVAL;
  }
  slot->generation++;
  for (int i = 0; i < ZTASK_SLOTS; ++i) {
    slot->value[i] = NULL;
  }
  slot->destroy = NULL;
  return 0;
}

static inline int pthread_setspecific(pthread_key_t key, const void *value) {
  struct __c_key_slot *slot = __c_key_get(key);
  if (!slot) {
    return EINVAL;
  }
  slot->value[__ztask_current] = (void *)value;
  return 0;
}

static inline void *pthread_getspecific(pthread_key_t key) {
  struct __c_key_slot *slot = __c_key_get(key);
  return slot ? slot->value[__ztask_current] : NULL;
}
#endif
