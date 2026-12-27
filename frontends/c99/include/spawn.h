#ifndef ZIRAN_SPAWN_H
#define ZIRAN_SPAWN_H
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <__sigset.h>
#include <stdlib.h>
#include <string.h>

#define POSIX_SPAWN_RESETIDS 1
#define POSIX_SPAWN_SETPGROUP 2
#define POSIX_SPAWN_SETSIGDEF 4
#define POSIX_SPAWN_SETSIGMASK 8
#define POSIX_SPAWN_SETSCHEDPARAM 16
#define POSIX_SPAWN_SETSCHEDULER 32
#define POSIX_SPAWN_USEVFORK 64
#define POSIX_SPAWN_SETSID 128
#define POSIX_SPAWN_CLOEXEC_DEFAULT 256

#include <__identity.h>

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

/* File actions describe work for a child. Building the list must not open
 * paths, change the working directory, or close the caller's descriptors. */
#include <__file_types.h>

enum __c_action_kind { __C_OPEN, __C_CLOSE, __C_DUP2, __C_CHDIR, __C_FCHDIR };

struct __c_spawn_action {
  enum __c_action_kind kind;
  int fd, target, flags;
  mode_t mode;
  char *path;
  struct __c_spawn_action *next;
};

typedef struct __c_spawn_actions {
  struct __c_spawn_action *first, *last;
} *posix_spawn_file_actions_t;

static inline int posix_spawn_file_actions_init(posix_spawn_file_actions_t *actions) {
  *actions = calloc(1, sizeof(struct __c_spawn_actions));
  return *actions ? 0 : ENOMEM;
}

static inline int
posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *actions) {
  struct __c_spawn_action *item = (*actions)->first;
  while (item) {
    struct __c_spawn_action *next = item->next;
    free(item->path);
    free(item);
    item = next;
  }
  free(*actions);
  *actions = NULL;
  return 0;
}

static inline int __c_spawn_append(posix_spawn_file_actions_t actions,
                                   enum __c_action_kind kind, int fd, int target,
                                   const char *path, int flags, mode_t mode) {
  if (fd < 0 || target < 0) {
    return EBADF;
  }
  struct __c_spawn_action *item = calloc(1, sizeof(struct __c_spawn_action));
  if (!item) {
    return ENOMEM;
  }
  if (path) {
    size_t size = strlen(path) + 1;
    item->path = malloc(size);
    if (!item->path) {
      free(item);
      return ENOMEM;
    }
    memcpy(item->path, path, size);
  }
  item->kind = kind;
  item->fd = fd;
  item->target = target;
  item->flags = flags;
  item->mode = mode;
  if (actions->last) {
    actions->last->next = item;
  } else {
    actions->first = item;
  }
  actions->last = item;
  return 0;
}

static inline int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *actions,
                                                   int fd, const char *path, int flags,
                                                   mode_t mode) {
  return __c_spawn_append(*actions, __C_OPEN, fd, 0, path, flags, mode);
}

static inline int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *actions,
                                                    int fd) {
  return __c_spawn_append(*actions, __C_CLOSE, fd, 0, NULL, 0, 0);
}

static inline int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *actions,
                                                   int fd, int target) {
  return __c_spawn_append(*actions, __C_DUP2, fd, target, NULL, 0, 0);
}

static inline int
posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *actions,
                                     const char *path) {
  return __c_spawn_append(*actions, __C_CHDIR, 0, 0, path, 0, 0);
}

static inline int
posix_spawn_file_actions_addfchdir_np(posix_spawn_file_actions_t *actions, int fd) {
  return __c_spawn_append(*actions, __C_FCHDIR, fd, 0, NULL, 0, 0);
}
#endif
