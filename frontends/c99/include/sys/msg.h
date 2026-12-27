#ifndef ZIRAN_C99_SYS_MSG_H
#define ZIRAN_C99_SYS_MSG_H
#include <sys/ipc.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>

#define MSG_NOERROR 010000
#define MSG_EXCEPT 020000
#define MSG_COPY 040000
#define MSGMNI 32000
#define MSGMAX 8192
#define MSGMNB 16384

typedef unsigned long msgqnum_t;
typedef unsigned long msglen_t;

struct msgbuf {
  long mtype;
  char mtext[1];
};

struct msqid_ds {
  struct ipc_perm msg_perm;
  time_t msg_stime, msg_rtime, msg_ctime;
  msglen_t msg_cbytes;
  msgqnum_t msg_qnum;
  msglen_t msg_qbytes;
  pid_t msg_lspid, msg_lrpid;
};

/* Each image has a private IPC namespace. Reusing a key after removal
 * creates a new ID, so a stale handle cannot reach the new queue. */
struct __c_msg {
  struct __c_msg *next;
  long type;
  size_t size;
};

struct __c_queue {
  struct __c_queue *next;
  struct __c_msg *head, *tail;
  struct msqid_ds info;
  int id;
};
struct __c_queue *__c_queues;
unsigned __c_queue_serial;

static inline int __c_queue_error(int error) {
  errno = error;
  return -1;
}

static inline struct __c_queue **__c_queue_slot(int id) {
  struct __c_queue **slot = &__c_queues;
  while (*slot && (*slot)->id != id) {
    slot = &(*slot)->next;
  }
  return slot;
}

static inline int msgget(key_t key, int flags) {
  int count = 0;
  for (struct __c_queue *q = __c_queues; q; q = q->next) {
    count++;
    if (key == IPC_PRIVATE || q->info.msg_perm.key != key) {
      continue;
    }
    if ((flags & (IPC_CREAT | IPC_EXCL)) == (IPC_CREAT | IPC_EXCL)) {
      return __c_queue_error(EEXIST);
    }
    unsigned want = (flags | (flags >> 3) | (flags >> 6)) & 7;
    if (want & ~(q->info.msg_perm.mode >> 6)) {
      return __c_queue_error(EACCES);
    }
    return q->id;
  }
  if (key != IPC_PRIVATE && !(flags & IPC_CREAT)) {
    return __c_queue_error(ENOENT);
  }
  if (count == MSGMNI || __c_queue_serial > INT_MAX) {
    return __c_queue_error(ENOSPC);
  }
  struct __c_queue *q = calloc(1, sizeof *q);
  if (!q) {
    return __c_queue_error(ENOMEM);
  }
  q->id = (int)__c_queue_serial++;
  q->info.msg_perm.key = key;
  q->info.msg_perm.uid = q->info.msg_perm.cuid = geteuid();
  q->info.msg_perm.gid = q->info.msg_perm.cgid = getegid();
  q->info.msg_perm.mode = flags & 0777;
  q->info.msg_qbytes = MSGMNB;
  q->info.msg_ctime = __c_file_time();
  q->next = __c_queues;
  __c_queues = q;
  return q->id;
}

static inline int msgctl(int id, int op, struct msqid_ds *data) {
  struct __c_queue **slot = __c_queue_slot(id);
  struct __c_queue *q = *slot;
  if (!q) {
    return __c_queue_error(EINVAL);
  }
  if (op == IPC_RMID) {
    *slot = q->next;
    while (q->head) {
      struct __c_msg *item = q->head;
      q->head = item->next;
      free(item);
    }
    free(q);
    return 0;
  }
  if (op != IPC_STAT && op != IPC_SET) {
    return __c_queue_error(EINVAL);
  }
  if (!data) {
    return __c_queue_error(EFAULT);
  }
  if (op == IPC_STAT) {
    if (!(q->info.msg_perm.mode & 0400)) {
      return __c_queue_error(EACCES);
    }
    *data = q->info;
    return 0;
  }
  if (data->msg_perm.uid != q->info.msg_perm.uid ||
      data->msg_perm.gid != q->info.msg_perm.gid) {
    return __c_queue_error(EINVAL);
  }
  if (data->msg_qbytes > MSGMNB) {
    return __c_queue_error(EPERM);
  }
  q->info.msg_perm.mode = data->msg_perm.mode & 0777;
  q->info.msg_qbytes = data->msg_qbytes;
  q->info.msg_ctime = __c_file_time();
  return 0;
}

static inline int msgsnd(int id, const void *data, size_t size, int flags) {
  if (size > MSGMAX || id < 0) {
    return __c_queue_error(EINVAL);
  }
  if (!data) {
    return __c_queue_error(EFAULT);
  }
  long type;
  memcpy(&type, data, sizeof type);
  struct __c_queue *q = *__c_queue_slot(id);
  if (!q || type <= 0) {
    return __c_queue_error(EINVAL);
  }
  struct msqid_ds *st = &q->info;
  if (!(st->msg_perm.mode & 0200)) {
    return __c_queue_error(EACCES);
  }
  if (st->msg_qnum >= st->msg_qbytes || st->msg_cbytes + size > st->msg_qbytes) {
    return __c_queue_error((flags & IPC_NOWAIT) ? EAGAIN : ENOTSUP);
  }
  struct __c_msg *item = malloc(sizeof *item + size);
  if (!item) {
    return __c_queue_error(ENOMEM);
  }
  item->next = NULL;
  item->size = size;
  item->type = type;
  memcpy(item + 1, (const char *)data + sizeof type, size);
  if (q->tail) {
    q->tail->next = item;
  } else {
    q->head = item;
  }
  q->tail = item;
  st->msg_qnum++;
  st->msg_cbytes += size;
  st->msg_lspid = getpid();
  st->msg_stime = __c_file_time();
  return 0;
}

static inline ssize_t msgrcv(int id, void *data, size_t size, long type, int flags) {
  if (id < 0 || size > (size_t)LONG_MAX) {
    return __c_queue_error(EINVAL);
  }
  if ((flags & MSG_COPY) && (!(flags & IPC_NOWAIT) || (flags & MSG_EXCEPT))) {
    return __c_queue_error(EINVAL);
  }
  struct __c_queue *q = *__c_queue_slot(id);
  if (!q) {
    return __c_queue_error(EINVAL);
  }
  if (!(q->info.msg_perm.mode & 0400)) {
    return __c_queue_error(EACCES);
  }
  /* A negative selector requests the lowest type up to its magnitude.
   * Equal types retain insertion order, including nonadjacent entries. */
  struct __c_msg *match = NULL, *before = NULL, *prev = NULL;
  unsigned long pos = 0;
  for (struct __c_msg *item = q->head; item; prev = item, item = item->next) {
    if (flags & MSG_COPY) {
      if (pos++ != (unsigned long)type) {
        continue;
      }
    } else if (type < 0) {
      if ((unsigned long)item->type > 0UL - (unsigned long)type ||
          (match && match->type <= item->type)) {
        continue;
      }
    } else if (type && ((item->type == type) == !!(flags & MSG_EXCEPT))) {
      continue;
    }
    match = item;
    before = prev;
    if (type >= 0 || (flags & MSG_COPY) || item->type == 1) {
      break;
    }
  }
  if (!match) {
    return __c_queue_error((flags & IPC_NOWAIT) ? ENOMSG : ENOTSUP);
  }
  if (match->size > size && !(flags & MSG_NOERROR)) {
    return __c_queue_error(E2BIG);
  }
  if (!data) {
    return __c_queue_error(EFAULT);
  }
  size_t copied = match->size < size ? match->size : size;
  memcpy(data, &match->type, sizeof type);
  memcpy((char *)data + sizeof type, match + 1, copied);
  if (!(flags & MSG_COPY)) {
    if (before) {
      before->next = match->next;
    } else {
      q->head = match->next;
    }
    if (q->tail == match) {
      q->tail = before;
    }
    q->info.msg_qnum--;
    q->info.msg_cbytes -= match->size;
    q->info.msg_lrpid = getpid();
    q->info.msg_rtime = __c_file_time();
    free(match);
  }
  return (ssize_t)copied;
}
#endif
