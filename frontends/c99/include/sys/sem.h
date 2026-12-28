#ifndef ZIRAN_C99_SYS_SEM_H
#define ZIRAN_C99_SYS_SEM_H
#include <sys/ipc.h>
#include <__clock_wait.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>

#define GETPID 11
#define GETVAL 12
#define GETALL 13
#define GETNCNT 14
#define GETZCNT 15
#define SETVAL 16
#define SETALL 17

#define SEM_UNDO 010000
#define SEMMSL 32000
#define SEMMNI 32000
#define SEMOPM 500
#define SEMVMX 32767

struct semid_ds {
  struct ipc_perm sem_perm;
  time_t sem_otime, sem_ctime;
  unsigned long sem_nsems;
};

union semun {
  int val;
  struct semid_ds *buf;
  unsigned short *array;
  struct seminfo *__buf;
  void *__pad;
};

struct sembuf {
  unsigned short sem_num;
  short sem_op, sem_flg;
};

/* The image owns one IPC namespace and one process. Undo adjustments
 * expire with the namespace but their range is checked on every change. */
struct __c_sem_value {
  int value, undo;
  pid_t pid;
};

struct __c_sem_set {
  struct __c_sem_set *next;
  struct __c_sem_value *values;
  int id;
  struct semid_ds info;
};
struct __c_sem_set *__c_sem_sets;
int __c_sem_count;
unsigned __c_sem_serial;

static inline struct __c_sem_set **__c_sem_slot(int id) {
  struct __c_sem_set **slot = &__c_sem_sets;
  while (*slot && (*slot)->id != id) {
    slot = &(*slot)->next;
  }
  return slot;
}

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
      if (s->info.sem_perm.key != key) {
        continue;
      }
      if ((flags & (IPC_CREAT | IPC_EXCL)) == (IPC_CREAT | IPC_EXCL)) {
        return __c_sem_error(EEXIST);
      }
      if (count > s->info.sem_nsems) {
        return __c_sem_error(EINVAL);
      }
      int want = (flags | (flags >> 3) | (flags >> 6)) & 7;
      if (want & ~(s->info.sem_perm.mode >> 6)) {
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
  if (__c_sem_count >= SEMMNI || __c_sem_serial > INT_MAX) {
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
  s->info.sem_nsems = count;
  s->info.sem_perm.mode = flags & 0777;
  s->info.sem_perm.key = key;
  s->info.sem_perm.uid = s->info.sem_perm.cuid = geteuid();
  s->info.sem_perm.gid = s->info.sem_perm.cgid = getegid();
  s->info.sem_ctime = __c_file_time();
  s->id = (int)__c_sem_serial++;
  __c_sem_count++;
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
  struct __c_sem_set *s = *__c_sem_slot(id);
  if (!s) {
    return __c_sem_error(EINVAL);
  }
  int access = 0400;
  for (size_t i = 0; i < count; i++) {
    if (ops[i].sem_num >= s->info.sem_nsems) {
      return __c_sem_error(EFBIG);
    }
    if (ops[i].sem_op) {
      access = 0200;
    }
  }
  if (!(s->info.sem_perm.mode & access)) {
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
  pid_t pid = getpid();
  for (size_t i = 0; i < count; i++) {
    s->values[ops[i].sem_num].pid = pid;
  }
  s->info.sem_otime = __c_file_time();
  return 0;
}

static inline int semop(int id, struct sembuf *ops, size_t count) {
  return semtimedop(id, ops, count, NULL);
}

static inline int semctl(int id, int index, int cmd, ...) {
  struct __c_sem_set **slot = __c_sem_slot(id);
  struct __c_sem_set *s = *slot;
  if (!s) {
    return __c_sem_error(EINVAL);
  }
  if (cmd == IPC_RMID) {
    *slot = s->next;
    free(s->values);
    free(s);
    __c_sem_count--;
    return 0;
  }
  int scalar = cmd == GETPID || cmd == GETVAL || cmd == GETNCNT || cmd == GETZCNT ||
               cmd == SETVAL;
  if (!scalar && cmd != GETALL && cmd != SETALL && cmd != IPC_STAT && cmd != IPC_SET) {
    return __c_sem_error(EINVAL);
  }
  int access = cmd == SETVAL || cmd == SETALL ? 0200 : 0400;
  if (cmd != IPC_SET && !(s->info.sem_perm.mode & access)) {
    return __c_sem_error(EACCES);
  }
  if (scalar && (index < 0 || index >= s->info.sem_nsems)) {
    return __c_sem_error(EINVAL);
  }
  if (cmd == GETPID) {
    return s->values[index].pid;
  }
  if (cmd == GETVAL) {
    return s->values[index].value;
  }
  if (cmd == GETNCNT || cmd == GETZCNT) {
    /* No other process can wait in this image's private IPC namespace. */
    return 0;
  }
  va_list ap;
  va_start(ap, cmd);
  union semun arg = va_arg(ap, union semun);
  va_end(ap);
  if (cmd == IPC_STAT || cmd == IPC_SET) {
    if (!arg.buf) {
      return __c_sem_error(EFAULT);
    }
    if (cmd == IPC_STAT) {
      *arg.buf = s->info;
      return 0;
    }
    if (arg.buf->sem_perm.uid != s->info.sem_perm.uid ||
        arg.buf->sem_perm.gid != s->info.sem_perm.gid) {
      return __c_sem_error(EINVAL);
    }
    s->info.sem_perm.mode = arg.buf->sem_perm.mode & 0777;
  } else {
    size_t first = 0, end = s->info.sem_nsems;
    if (cmd == SETVAL) {
      if (arg.val < 0 || arg.val > SEMVMX) {
        return __c_sem_error(ERANGE);
      }
      first = index;
      end = first + 1;
    } else {
      if (!arg.array) {
        return __c_sem_error(EFAULT);
      }
      /* Validate the entire vector before changing values or undo records. */
      for (size_t i = 0; i < end; i++) {
        if (cmd == GETALL) {
          arg.array[i] = s->values[i].value;
        } else if (arg.array[i] > SEMVMX) {
          return __c_sem_error(ERANGE);
        }
      }
      if (cmd == GETALL) {
        return 0;
      }
    }
    pid_t pid = getpid();
    for (size_t i = first; i < end; i++) {
      s->values[i].value = cmd == SETVAL ? arg.val : arg.array[i];
      s->values[i].undo = 0;
      s->values[i].pid = pid;
    }
  }
  s->info.sem_ctime = __c_file_time();
  return 0;
}
#endif
