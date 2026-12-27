#ifndef ZIRAN_SPAWN_H
#define ZIRAN_SPAWN_H
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <__sigset.h>
#include <stdlib.h>

#define POSIX_SPAWN_RESETIDS 1
#define POSIX_SPAWN_SETPGROUP 2
#define POSIX_SPAWN_SETSIGDEF 4
#define POSIX_SPAWN_SETSIGMASK 8
#define POSIX_SPAWN_SETSCHEDPARAM 16
#define POSIX_SPAWN_SETSCHEDULER 32
#define POSIX_SPAWN_USEVFORK 64
#define POSIX_SPAWN_SETSID 128
#define POSIX_SPAWN_CLOEXEC_DEFAULT 256

typedef int pid_t;

typedef struct __c_spawn_attr {
  short flags;
  pid_t group;
  int priority, policy;
  sigset64_t mask, defaults;
} *posix_spawnattr_t;

static inline int posix_spawnattr_init(posix_spawnattr_t *attr) {
  *attr = calloc(1, sizeof(struct __c_spawn_attr));
  return *attr ? 0 : ENOMEM;
}

static inline int posix_spawnattr_destroy(posix_spawnattr_t *attr) {
  free(*attr);
  *attr = NULL;
  return 0;
}

static inline int posix_spawnattr_getflags(const posix_spawnattr_t *attr,
                                           short *value) {
  *value = (*attr)->flags;
  return 0;
}

static inline int posix_spawnattr_setflags(posix_spawnattr_t *attr, short value) {
  if (value & ~511) {
    return EINVAL;
  }
  (*attr)->flags = value;
  return 0;
}

static inline int posix_spawnattr_getpgroup(const posix_spawnattr_t *attr,
                                            pid_t *value) {
  *value = (*attr)->group;
  return 0;
}

static inline int posix_spawnattr_setpgroup(posix_spawnattr_t *attr, pid_t value) {
  (*attr)->group = value;
  return 0;
}

static inline int posix_spawnattr_getschedpolicy(const posix_spawnattr_t *attr,
                                                 int *value) {
  *value = (*attr)->policy;
  return 0;
}

static inline int posix_spawnattr_setschedpolicy(posix_spawnattr_t *attr, int value) {
  (*attr)->policy = value;
  return 0;
}

static inline int posix_spawnattr_getschedparam(const posix_spawnattr_t *attr,
                                                struct sched_param *value) {
  value->sched_priority = (*attr)->priority;
  return 0;
}

static inline int posix_spawnattr_setschedparam(posix_spawnattr_t *attr,
                                                const struct sched_param *value) {
  (*attr)->priority = value->sched_priority;
  return 0;
}

static inline int posix_spawnattr_getsigdefault64(const posix_spawnattr_t *attr,
                                                  sigset64_t *value) {
  *value = (*attr)->defaults;
  return 0;
}

static inline int posix_spawnattr_setsigdefault64(posix_spawnattr_t *attr,
                                                  const sigset64_t *value) {
  (*attr)->defaults = *value;
  return 0;
}

static inline int posix_spawnattr_getsigdefault(const posix_spawnattr_t *attr,
                                                sigset_t *value) {
  return posix_spawnattr_getsigdefault64(attr, value);
}

static inline int posix_spawnattr_setsigdefault(posix_spawnattr_t *attr,
                                                const sigset_t *value) {
  return posix_spawnattr_setsigdefault64(attr, value);
}

static inline int posix_spawnattr_getsigmask64(const posix_spawnattr_t *attr,
                                               sigset64_t *value) {
  *value = (*attr)->mask;
  return 0;
}

static inline int posix_spawnattr_setsigmask64(posix_spawnattr_t *attr,
                                               const sigset64_t *value) {
  (*attr)->mask = *value;
  return 0;
}

static inline int posix_spawnattr_getsigmask(const posix_spawnattr_t *attr,
                                             sigset_t *value) {
  return posix_spawnattr_getsigmask64(attr, value);
}

static inline int posix_spawnattr_setsigmask(posix_spawnattr_t *attr,
                                             const sigset_t *value) {
  return posix_spawnattr_setsigmask64(attr, value);
}
#endif
