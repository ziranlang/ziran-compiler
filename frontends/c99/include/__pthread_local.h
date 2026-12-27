#ifndef ZIRAN_C99_PTHREAD_LOCAL_H
#define ZIRAN_C99_PTHREAD_LOCAL_H
#include <__identity.h>
#include <limits.h>

typedef pid_t pthread_t;

static inline pthread_t pthread_self(void) {
  return gettid();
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

typedef int pthread_once_t;
#define PTHREAD_ONCE_INIT 0

static inline int pthread_once(pthread_once_t *control, void (*initialize)(void)) {
  if (*control == 1) {
    return EDEADLK;
  }
  if (!*control) {
    *control = 1;
    initialize();
    *control = 2;
  }
  return 0;
}

/* One thread per image. Do not run key destructors on deletion or normal
 * process exit. They belong to thread exit, which the image cannot request. */
typedef unsigned pthread_key_t;

struct __c_key_slot {
  unsigned generation;
  void *value;
  void (*destroy)(void *);
};
struct __c_key_slot __c_thread_keys[PTHREAD_KEYS_MAX];

static inline int pthread_key_create(pthread_key_t *key, void (*destroy)(void *)) {
  for (unsigned i = 0; i < PTHREAD_KEYS_MAX; i++) {
    struct __c_key_slot *slot = &__c_thread_keys[i];
    if (!(slot->generation & 1)) {
      slot->generation = (slot->generation + 1) & 0x1ffffffU;
      slot->value = NULL;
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
  slot->value = NULL;
  slot->destroy = NULL;
  return 0;
}

static inline int pthread_setspecific(pthread_key_t key, const void *value) {
  struct __c_key_slot *slot = __c_key_get(key);
  if (!slot) {
    return EINVAL;
  }
  slot->value = (void *)value;
  return 0;
}

static inline void *pthread_getspecific(pthread_key_t key) {
  struct __c_key_slot *slot = __c_key_get(key);
  return slot ? slot->value : NULL;
}
#endif
