#ifndef ZIRAN_PTHREAD_H
#define ZIRAN_PTHREAD_H

/* Attribute objects describe a requested configuration. None of these
 * operations creates a thread or changes a host scheduler or lock. */
#include <errno.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
#define PTHREAD_EXPLICIT_SCHED 0
#define PTHREAD_INHERIT_SCHED 1
#define PTHREAD_SCOPE_SYSTEM 0
#define PTHREAD_SCOPE_PROCESS 1
#define PTHREAD_STACK_MIN 16384
#define PTHREAD_PROCESS_PRIVATE 0
#define PTHREAD_PROCESS_SHARED 1
#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_RECURSIVE_NP PTHREAD_MUTEX_RECURSIVE
#define PTHREAD_MUTEX_ERRORCHECK_NP PTHREAD_MUTEX_ERRORCHECK
#define PTHREAD_PRIO_NONE 0
#define PTHREAD_PRIO_INHERIT 1
#define PTHREAD_RWLOCK_PREFER_READER_NP 0
#define PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP 1

#include <__clockid.h>

typedef struct {
  int detached, inherit, policy, priority;
  size_t guard, size;
  void *stack;
} pthread_attr_t;

typedef struct {
  int shared, type, protocol;
} pthread_mutexattr_t;

/* As in Bionic, enabled condition bits persist until reinitialization. */
typedef struct {
  int shared;
  clockid_t clock;
} pthread_condattr_t;

typedef struct {
  int shared, kind;
} pthread_rwlockattr_t;

typedef struct {
  int shared;
} pthread_barrierattr_t;

/* Bionic's 64-bit defaults reserve a guard and a 16 KiB stack margin. */
static inline int pthread_attr_init(pthread_attr_t *attr) {
  attr->detached = PTHREAD_CREATE_JOINABLE;
  attr->inherit = PTHREAD_INHERIT_SCHED;
  attr->policy = SCHED_OTHER;
  attr->priority = 0;
  attr->guard = 16384;
  attr->size = 1024 * 1024 - attr->guard - 16384;
  attr->stack = NULL;
  return 0;
}

static inline int pthread_attr_destroy(pthread_attr_t *attr) {
  attr->stack = NULL;
  attr->size = 0;
  return 0;
}

static inline int pthread_attr_getscope(const pthread_attr_t *attr, int *scope) {
  (void)attr;
  *scope = PTHREAD_SCOPE_SYSTEM;
  return 0;
}

static inline int pthread_attr_setscope(pthread_attr_t *attr, int scope) {
  (void)attr;
  if (scope == PTHREAD_SCOPE_PROCESS) {
    return ENOTSUP;
  }
  return scope == PTHREAD_SCOPE_SYSTEM ? 0 : EINVAL;
}

static inline int pthread_attr_setstack(pthread_attr_t *attr, void *address,
                                        size_t size) {
  if (size < PTHREAD_STACK_MIN || size % 4096 || (uintptr_t)address % 4096) {
    return EINVAL;
  }
  attr->stack = address;
  attr->size = size;
  return 0;
}

static inline int pthread_attr_getstack(const pthread_attr_t *attr, void **address,
                                        size_t *size) {
  *address = attr->stack;
  *size = attr->size;
  return 0;
}

static inline int pthread_attr_getdetachstate(const pthread_attr_t *attr, int *value) {
  *value = attr->detached;
  return 0;
}

static inline int pthread_attr_setdetachstate(pthread_attr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->detached = value;
  return 0;
}

static inline int pthread_attr_getinheritsched(const pthread_attr_t *attr, int *value) {
  *value = attr->inherit;
  return 0;
}

static inline int pthread_attr_setinheritsched(pthread_attr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->inherit = value;
  return 0;
}

static inline int pthread_attr_getschedpolicy(const pthread_attr_t *attr, int *value) {
  *value = attr->policy;
  return 0;
}

static inline int pthread_attr_setschedpolicy(pthread_attr_t *attr, int value) {
  attr->policy = value;
  return 0;
}

static inline int pthread_attr_getguardsize(const pthread_attr_t *attr, size_t *value) {
  *value = attr->guard;
  return 0;
}

static inline int pthread_attr_setguardsize(pthread_attr_t *attr, size_t value) {
  attr->guard = value;
  return 0;
}

static inline int pthread_attr_getstacksize(const pthread_attr_t *attr, size_t *value) {
  *value = attr->size;
  return 0;
}

static inline int pthread_attr_setstacksize(pthread_attr_t *attr, size_t value) {
  if (value < PTHREAD_STACK_MIN) {
    return EINVAL;
  }
  attr->size = value;
  return 0;
}

static inline int pthread_attr_getschedparam(const pthread_attr_t *attr,
                                             struct sched_param *value) {
  value->sched_priority = attr->priority;
  return 0;
}

static inline int pthread_attr_setschedparam(pthread_attr_t *attr,
                                             const struct sched_param *value) {
  attr->priority = value->sched_priority;
  return 0;
}

static inline int pthread_mutexattr_init(pthread_mutexattr_t *attr) {
  attr->shared = 0;
  attr->type = 0;
  attr->protocol = 0;
  return 0;
}

static inline int pthread_mutexattr_destroy(pthread_mutexattr_t *attr) {
  attr->shared = 0;
  attr->type = 0;
  attr->protocol = 0;
  return 0;
}

static inline int pthread_mutexattr_getpshared(const pthread_mutexattr_t *attr,
                                               int *value) {
  *value = attr->shared;
  return 0;
}

static inline int pthread_mutexattr_setpshared(pthread_mutexattr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->shared = value;
  return 0;
}

static inline int pthread_mutexattr_gettype(const pthread_mutexattr_t *attr,
                                            int *value) {
  *value = attr->type;
  return 0;
}

static inline int pthread_mutexattr_settype(pthread_mutexattr_t *attr, int value) {
  if (value < 0 || value > PTHREAD_MUTEX_ERRORCHECK) {
    return EINVAL;
  }
  attr->type = value;
  return 0;
}

static inline int pthread_mutexattr_getprotocol(const pthread_mutexattr_t *attr,
                                                int *value) {
  *value = attr->protocol;
  return 0;
}

static inline int pthread_mutexattr_setprotocol(pthread_mutexattr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->protocol = value;
  return 0;
}

static inline int pthread_condattr_init(pthread_condattr_t *attr) {
  attr->shared = 0;
  attr->clock = 0;
  return 0;
}

static inline int pthread_condattr_destroy(pthread_condattr_t *attr) {
  attr->shared = 0;
  attr->clock = 0;
  return 0;
}

static inline int pthread_condattr_getpshared(const pthread_condattr_t *attr,
                                              int *value) {
  *value = attr->shared;
  return 0;
}

static inline int pthread_condattr_setpshared(pthread_condattr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->shared = attr->shared | value;
  return 0;
}

static inline int pthread_condattr_getclock(const pthread_condattr_t *attr,
                                            clockid_t *value) {
  *value = attr->clock;
  return 0;
}

static inline int pthread_condattr_setclock(pthread_condattr_t *attr, clockid_t value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->clock = attr->clock | value;
  return 0;
}

static inline int pthread_rwlockattr_init(pthread_rwlockattr_t *attr) {
  attr->shared = 0;
  attr->kind = 0;
  return 0;
}

static inline int pthread_rwlockattr_destroy(pthread_rwlockattr_t *attr) {
  attr->shared = 0;
  attr->kind = 0;
  return 0;
}

static inline int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *attr,
                                                int *value) {
  *value = attr->shared;
  return 0;
}

static inline int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->shared = value;
  return 0;
}

static inline int pthread_rwlockattr_getkind_np(const pthread_rwlockattr_t *attr,
                                                int *value) {
  *value = attr->kind;
  return 0;
}

static inline int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t *attr, int value) {
  if (value < 0 || value > 1) {
    return EINVAL;
  }
  attr->kind = value;
  return 0;
}

static inline int pthread_barrierattr_init(pthread_barrierattr_t *attr) {
  attr->shared = 0;
  return 0;
}

static inline int pthread_barrierattr_destroy(pthread_barrierattr_t *attr) {
  attr->shared = 0;
  return 0;
}

static inline int pthread_barrierattr_getpshared(const pthread_barrierattr_t *attr,
                                                 int *value) {
  *value = attr->shared;
  return 0;
}

static inline int pthread_barrierattr_setpshared(pthread_barrierattr_t *attr,
                                                 int value) {
  attr->shared = value == PTHREAD_PROCESS_SHARED;
  return 0;
}

#include <__pthread_locks.h>
#include <__pthread_local.h>
#endif
