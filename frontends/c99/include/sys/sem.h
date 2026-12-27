#ifndef ZIRAN_C99_SYS_SEM_H
#define ZIRAN_C99_SYS_SEM_H
#include <sys/ipc.h>
#include <__clock_wait.h>
#include <stdlib.h>
#include <errno.h>

#define SEM_UNDO 010000
#define SEMMSL 32000
#define SEMMNI 32000
#define SEMOPM 500
#define SEMVMX 32767

struct sembuf {
  unsigned short sem_num;
  short sem_op, sem_flg;
};

/* The image owns one IPC namespace and one process. Undo adjustments
 * expire with the namespace but their range is checked on every change. */
struct __c_sem_value {
  int value, undo;
};

struct __c_sem_set {
  struct __c_sem_set *next;
  struct __c_sem_value *values;
  int id, count, mode;
  key_t key;
};
struct __c_sem_set *__c_sem_sets;
int __c_sem_count;

static inline int __c_sem_error(int error) {
  errno = error;
  return -1;
}

static inline int semget(key_t key, int count, int flags) {
  if (count < 0 || count > SEMMSL) {
    return __c_sem_error(EINVAL);
  }
  if (key != IPC_PRIVATE) {
    for (struct __c_sem_set *s = __c_sem_sets; s; s = s->next) {
      if (s->key != key) {
        continue;
      }
      if ((flags & (IPC_CREAT | IPC_EXCL)) == (IPC_CREAT | IPC_EXCL)) {
        return __c_sem_error(EEXIST);
      }
      if (count > s->count) {
        return __c_sem_error(EINVAL);
      }
      int want = (flags | (flags >> 3) | (flags >> 6)) & 7;
      if (want & ~(s->mode >> 6)) {
        return __c_sem_error(EACCES);
      }
      return s->id;
    }
    if (!(flags & IPC_CREAT)) {
      return __c_sem_error(ENOENT);
    }
  }
  if (!count) {
    return __c_sem_error(EINVAL);
  }
  if (__c_sem_count >= SEMMNI) {
    return __c_sem_error(ENOSPC);
  }
  struct __c_sem_set *s = calloc(1, sizeof *s);
  if (!s) {
    return __c_sem_error(ENOMEM);
  }
  s->values = calloc(count, sizeof *s->values);
  if (!s->values) {
    free(s);
    return __c_sem_error(ENOMEM);
  }
  s->count = count;
  s->mode = flags & 0777;
  s->key = key;
  s->id = __c_sem_count++;
  s->next = __c_sem_sets;
  __c_sem_sets = s;
  return s->id;
}

static inline int semtimedop(int id, struct sembuf *ops, size_t count,
                             const struct timespec *timeout) {
  if (id < 0 || !count) {
    return __c_sem_error(EINVAL);
  }
  if (count > SEMOPM) {
    return __c_sem_error(E2BIG);
  }
  if (!ops) {
    return __c_sem_error(EFAULT);
  }
  if (timeout && (timeout->tv_sec < 0 || timeout->tv_nsec < 0 ||
                  timeout->tv_nsec >= 1000000000L)) {
    return __c_sem_error(EINVAL);
  }
  struct __c_sem_set *s = __c_sem_sets;
  while (s && s->id != id) {
    s = s->next;
  }
  if (!s) {
    return __c_sem_error(EINVAL);
  }
  int access = 0400;
  for (size_t i = 0; i < count; i++) {
    if (ops[i].sem_num >= s->count) {
      return __c_sem_error(EFBIG);
    }
    if (ops[i].sem_op) {
      access = 0200;
    }
  }
  if (!(s->mode & access)) {
    return __c_sem_error(EACCES);
  }
  /* Repeated indices see earlier operations. Undo the prefix in reverse
   * order before yielding to the clock or returning a failed transaction. */
  for (size_t i = 0; i < count; i++) {
    struct sembuf *op = &ops[i];
    struct __c_sem_value *v = &s->values[op->sem_num];
    int next = v->value + op->sem_op;
    int undo = v->undo - ((op->sem_flg & SEM_UNDO) ? op->sem_op : 0);
    int wait = next < 0 || (!op->sem_op && next);
    if (!wait && next <= SEMVMX && undo >= -SEMVMX - 1 && undo <= SEMVMX) {
      v->value = next;
      v->undo = undo;
      continue;
    }
    while (i) {
      struct sembuf *prior = &ops[--i];
      struct __c_sem_value *old = &s->values[prior->sem_num];
      old->value -= prior->sem_op;
      if (prior->sem_flg & SEM_UNDO) {
        old->undo += prior->sem_op;
      }
    }
    if (!wait) {
      return __c_sem_error(ERANGE);
    }
    if (!(op->sem_flg & IPC_NOWAIT)) {
      if (!timeout) {
        return __c_sem_error(ENOTSUP);
      }
      if ((timeout->tv_sec || timeout->tv_nsec) && nanosleep(timeout, NULL)) {
        return -1;
      }
    }
    return __c_sem_error(EAGAIN);
  }
  return 0;
}

static inline int semop(int id, struct sembuf *ops, size_t count) {
  return semtimedop(id, ops, count, NULL);
}
#endif
