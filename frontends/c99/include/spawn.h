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

#include <fcntl.h>

static inline zx_value __c_spawn_call(zx_value request) {
  return zxv_call1(zxv_value_service("process"), request);
}

static inline ssize_t __c_spawn_io(struct __c_endpoint *e, int op, int flags,
                                   void *buffer, size_t size) {
  zx_value data = op == 3 ? zxv_bytes_from(buffer, size) : zxv_null();
  zx_value result = __c_spawn_call(
      zxv_record("child", zxv_string("pipe"), "op", zxv_number(op), "pair",
                 e->spawn_pair, "end", zxv_number(flags & O_ACCMODE), "flags",
                 zxv_number(flags), "size", zxv_number(size), "data", data));
  if (__c_info_status(result) < 0) {
    return -1;
  }
  if (op == 1) {
    return 0;
  }
  if (op == 3) {
    return (ssize_t)__c_info_field(result, 1);
  }
  data = zxv_get(result, zxv_number(1));
  size_t n = (size_t)zxv_length(data);
  if (n > size) {
    return __c_path_error(EIO);
  }
  for (size_t i = 0; i < n; ++i) {
    ((unsigned char *)buffer)[i] = (unsigned char)zxv_char_code(data, i);
  }
  return (ssize_t)n;
}

/* Promote only pipes actually passed to a child. All aliases of both ends
 * continue to share the endpoint, including after the child has exited. */
static inline int __c_spawn_pipe(struct __c_endpoint *e) {
  if (e->spawn_io) {
    return 0;
  }
  if (e->fifo) {
    return ENOTSUP;
  }
  zx_value result =
      __c_spawn_call(zxv_record("child", zxv_string("pipe"), "op", zxv_number(0)));
  int error = (int)__c_info_field(result, 0);
  if (error) {
    return error;
  }
  e->spawn_pair = zxv_get(result, zxv_number(1));
  if (e->length) {
    /* Keep the image queue intact until the entire transfer succeeds. */
    size_t done = 0;
    while (done < e->length) {
      size_t count = e->length - done;
      struct __c_pipe_span *span = __c_pipe_chunk(e, done, &count);
      ssize_t n = count ? __c_spawn_io(e, 3, O_WRONLY | O_NONBLOCK,
                                       (void *)__c_pipe_data(e, span, done), count)
                        : 0;
      if (n <= 0) {
        int code = n < 0 ? errno : EIO;
        __c_spawn_io(e, 1, O_RDONLY, NULL, 0);
        __c_spawn_io(e, 1, O_WRONLY, NULL, 0);
        return code;
      }
      done += n;
    }
    __c_pipe_consume(e, done);
  }
  e->spawn_io = __c_spawn_io;
  if (!e->reader || !e->writer) {
    if (__c_spawn_io(e, 1, e->reader ? O_WRONLY : O_RDONLY, NULL, 0) < 0) {
      return errno;
    }
  }
  return 0;
}

static inline zx_value __c_spawn_words(char *const words[]) {
  zx_value array = zxv_array();
  for (int i = 0; words && words[i]; ++i) {
    zxv_append(array, zxv_string(words[i]));
  }
  return array;
}

static inline zx_value __c_spawn_signals(const sigset_t *set) {
  zx_value array = zxv_array();
  for (int i = 1; i <= 64; ++i) {
    if (sigismember(set, i)) {
      zxv_append(array, zxv_number(i));
    }
  }
  return array;
}

static inline int
__c_spawn_slots(zx_value slots, const posix_spawn_file_actions_t *actions, int flags) {
  __c_fd_init();
  for (int fd = 0; fd < __C_FD_LIMIT; ++fd) {
    struct __c_description *d = __c_slots[fd].description;
    if (!d) {
      continue;
    }
    int drop =
        (__c_slots[fd].flags & FD_CLOEXEC) || (flags & POSIX_SPAWN_CLOEXEC_DEFAULT);
    int needed = !drop;
    for (struct __c_spawn_action *a = actions ? (*actions)->first : NULL; a;
         a = a->next) {
      if (a->fd == fd && (a->kind == __C_DUP2 || a->kind == __C_FCHDIR)) {
        needed = 1;
        break;
      }
      if ((a->fd == fd && (a->kind == __C_CLOSE || a->kind == __C_OPEN)) ||
          (a->kind == __C_DUP2 && a->target == fd)) {
        needed = 0;
        break;
      }
    }
    if (!needed) {
      continue;
    }
    int source = d->channel - 1;
    zx_value pair = zxv_null();
    if (d->endpoint && d->endpoint->kind == __C_NULL_DEVICE) {
      source = 3;
    } else if (d->endpoint && d->endpoint->kind == __C_PIPE) {
      int error = __c_spawn_pipe(d->endpoint);
      if (error) {
        return error;
      }
      source = 4 + (d->flags & O_ACCMODE);
      pair = d->endpoint->spawn_pair;
    } else if (source < 0) {
      return ENOTSUP;
    }
    zxv_append(slots, zxv_record("fd", zxv_number(fd), "source", zxv_number(source),
                                 "flags", zxv_number(d->flags), "cloexec",
                                 zxv_number(drop), "pair", pair));
  }
  return 0;
}

static inline int posix_spawn(pid_t *pid, const char *path,
                              const posix_spawn_file_actions_t *actions,
                              const posix_spawnattr_t *attrs, char *const argv[],
                              char *const envp[]) {
  if (!path || !argv || (attrs && !*attrs) || (actions && !*actions)) {
    return EINVAL;
  }
  struct __c_spawn_attr empty = {0};
  posix_spawnattr_t attr = attrs ? *attrs : &empty;
  zx_value slots = zxv_array(), list = zxv_array();
  int error = __c_spawn_slots(slots, actions, attr->flags);
  if (error) {
    return error;
  }
  for (struct __c_spawn_action *a = actions ? (*actions)->first : NULL; a;
       a = a->next) {
    zxv_append(list, zxv_record("kind", zxv_number(a->kind), "fd", zxv_number(a->fd),
                                "target", zxv_number(a->target), "flags",
                                zxv_number(a->flags), "mode", zxv_number(a->mode),
                                "path", a->path ? zxv_string(a->path) : zxv_null()));
  }
  zx_value request = zxv_record(
      "child", zxv_string("spawn"), "path", zxv_string(path), "args",
      __c_spawn_words(argv), "env", __c_spawn_words(envp), "slots", slots, "actions",
      list, "flags", zxv_number(attr->flags), "group", zxv_number(attr->group),
      "policy", zxv_number(attr->policy), "priority", zxv_number(attr->priority),
      "mask", __c_spawn_signals(&attr->mask), "defaults",
      __c_spawn_signals(&attr->defaults));
  zx_value reply = __c_spawn_call(request);
  error = (int)__c_info_field(reply, 0);
  if (!error && pid) {
    *pid = (pid_t)__c_info_field(reply, 1);
  }
  return error;
}

static inline int posix_spawnp(pid_t *pid, const char *file,
                               const posix_spawn_file_actions_t *actions,
                               const posix_spawnattr_t *attrs, char *const argv[],
                               char *const envp[]) {
  if (!file || !*file) {
    return ENOENT;
  }
  if (strchr(file, '/')) {
    return posix_spawn(pid, file, actions, attrs, argv, envp);
  }
  const char *path = getenv("PATH");
  if (!path) {
    return ENOENT;
  }
  int denied = 0;
  for (;;) {
    const char *end = strchr(path, ':');
    size_t n = end ? (size_t)(end - path) : strlen(path);
    char *candidate = malloc(n + strlen(file) + 2);
    if (!candidate) {
      return ENOMEM;
    }
    memcpy(candidate, path, n);
    if (n) {
      candidate[n++] = '/';
    }
    strcpy(candidate + n, file);
    int error = posix_spawn(pid, candidate, actions, attrs, argv, envp);
    free(candidate);
    if (error == EACCES) {
      denied = 1;
    } else if (error != ENOENT && error != ENOTDIR) {
      return error;
    }
    if (!end) {
      return denied ? EACCES : ENOENT;
    }
    path = end + 1;
  }
}
#endif
