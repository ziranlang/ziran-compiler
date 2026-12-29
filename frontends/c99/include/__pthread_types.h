#ifndef ZIRAN_C99_PTHREAD_TYPES_H
#define ZIRAN_C99_PTHREAD_TYPES_H
#include <stddef.h>
#include <__clock_type.h>
#include <__id_types.h>

typedef pid_t pthread_t;
typedef int pthread_once_t;
typedef unsigned pthread_key_t;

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

typedef struct {
  int type;
  unsigned depth;
  pthread_t owner;
} pthread_mutex_t;

typedef struct {
  int held;
} pthread_spinlock_t;

typedef struct {
  int readers, writer;
} pthread_rwlock_t;

typedef struct {
  clockid_t clock;
  unsigned sequence;
} pthread_cond_t;

typedef struct {
  unsigned count, cycle;
} pthread_barrier_t;

#endif
