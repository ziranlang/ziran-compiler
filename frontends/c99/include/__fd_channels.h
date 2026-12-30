#ifndef ZIRAN_C99_LIBC_CHANNELS_H
#define ZIRAN_C99_LIBC_CHANNELS_H
#include <signal.h>

/* A watch refers to a number and its open description. Closing the last
 * alias removes it from the queue even if the number has since been reused. */
struct __c_watch {
  struct __c_watch *next, *at_target;
  struct __c_description *target;
  struct __c_endpoint *queue;
  int fd, disabled;
  unsigned events;
  uint64_t data, seen_read, seen_write;
};

enum {
  __C_COUNTER = 1,
  __C_PIPE,
  __C_EPOLL,
  __C_SIGNALFD,
  __C_TIMERFD,
  __C_SOCKET,
  __C_INOTIFY,
  __C_NULL_DEVICE,
  __C_PIDFD
};

#define __C_PIPE_SIZE 65536
#define __C_PIPE_ATOMIC PIPE_BUF

struct __c_endpoint {
  int kind, semaphore, clock;
  unsigned long ino;
  long created;
  uid_t uid;
  gid_t gid;
  int owner_error;
  zx_value process_handle;
  zx_value (*process_call)(zx_value);
  ssize_t (*spawn_io)(struct __c_endpoint *, int, int, void *, size_t);
  int64_t deadline, interval;
  sigset_t mask;
  uint64_t value, readable, writable;
  unsigned char *bytes;
  size_t start, length, capacity;
  int reader, writer;
  uint64_t fifo_epoch;
  __c_file *fifo;
  struct __c_watch *watches;
  struct __c_pipe_span *spans;
  struct __c_socket *socket;
  struct __c_notifications *notifications;
};

/* Only exported pipes and owned pidfds bind this callback. Local descriptor
 * polling and closure require no process service. */
static inline zx_value __c_child_call(zx_value request) {
  return zxv_call1(zxv_value_service("process"), request);
}

#include <__pipe_spans.h>

static inline void __c_unwatch(struct __c_watch *watch) {
  struct __c_watch **p = &watch->queue->watches;
  while (*p != watch) {
    p = &(*p)->next;
  }
  *p = watch->next;
  p = &watch->target->watchers;
  while (*p != watch) {
    p = &(*p)->at_target;
  }
  *p = watch->at_target;
  free(watch);
}

static inline void __c_unwatch_all(struct __c_description *d) {
  while (d->watchers) {
    __c_unwatch(d->watchers);
  }
}

static inline void __c_socket_close(struct __c_socket *s);

/* Only a nonblocking call can report EAGAIN. An image running a single
 * synchronous C thread cannot wait for another thread to change its data. */
static inline int __c_would_wait(struct __c_description *d) {
  return __c_path_error((d->flags & O_NONBLOCK) ? EAGAIN : ENOTSUP);
}

#include <__notify_queue.h>

static inline void __c_endpoint_close(struct __c_description *d) {
  struct __c_endpoint *e = d->endpoint;
  if (e->kind == __C_PIDFD && e->process_call) {
    e->process_call(
        zxv_record("child", zxv_string("pidfd_close"), "handle", e->process_handle));
  }
  if (e->kind == __C_PIPE) {
    int access = d->flags & O_ACCMODE;
    if (e->spawn_io) {
      e->spawn_io(e, 1, d->flags, NULL, 0);
    }
    if (access != O_WRONLY && !--e->reader) {
      e->writable++;
    }
    if (access != O_RDONLY && !--e->writer) {
      e->readable++;
    }
  }
  if (e->socket) {
    __c_socket_close(e->socket);
  }
  free(d);
  if (!e->reader && !e->writer) {
    while (e->watches) {
      __c_unwatch(e->watches);
    }
    if (e->kind == __C_PIPE) {
      __c_pipe_consume(e, e->length);
      if (e->fifo) {
        e->fifo->fifo = NULL;
        e->fifo->handles--;
        __c_dispose(e->fifo);
      }
    }
    if (e->notifications) {
      __c_notify_free(e->notifications);
    }
    free(e->bytes);
    free(e);
  }
}

static inline int __c_endpoint_fd(struct __c_endpoint *e, int flags) {
  int fd = __c_free_fd(0);
  if (fd < 0) {
    return -1;
  }
  struct __c_description *d = calloc(1, sizeof *d);
  if (!d) {
    return __c_path_error(ENOMEM);
  }
  /* Both ends of a pipe share one identity. Accepted sockets get an
   * identity when their endpoint first acquires a descriptor. */
  if (!e->ino && (e->kind == __C_SOCKET || e->kind == __C_PIPE)) {
    int saved = errno;
    e->ino = __c_next_ino++;
    e->created = __c_file_time();
    if (__c_file_identity(&e->uid, &e->gid) < 0) {
      e->owner_error = errno;
    }
    errno = saved;
  }
  d->references = 1;
  d->flags = flags & ~O_CLOEXEC;
  d->endpoint = e;
  __c_slots[fd].description = d;
  __c_slots[fd].flags = (flags & O_CLOEXEC) ? FD_CLOEXEC : 0;
  return fd;
}

static inline int __c_endpoint_new(int kind, int flags) {
  struct __c_endpoint *e = calloc(1, sizeof *e);
  if (!e) {
    return __c_path_error(ENOMEM);
  }
  e->kind = kind;
  e->readable = e->writable = 1;
  int fd = __c_endpoint_fd(e, flags);
  if (fd < 0) {
    free(e);
  }
  return fd;
}

#include <__fd_socket.h>
#include <__fd_timer.h>

/* Linux signalfd exchanges fixed-size records even on LP32. */
struct signalfd_siginfo {
  uint32_t ssi_signo;
  int32_t ssi_errno, ssi_code;
  uint32_t ssi_pid, ssi_uid;
  int32_t ssi_fd;
  uint32_t ssi_tid, ssi_band, ssi_overrun, ssi_trapno;
  int32_t ssi_status, ssi_int;
  uint64_t ssi_ptr, ssi_utime, ssi_stime, ssi_addr;
  uint16_t ssi_addr_lsb, __pad2;
  int32_t ssi_syscall;
  uint64_t ssi_call_addr;
  uint32_t ssi_arch;
  unsigned char __pad[28];
};

static inline ssize_t __c_signal_read(struct __c_description *d, void *buffer,
                                      size_t n) {
  struct signalfd_siginfo record;
  if (n < sizeof record) {
    return __c_path_error(EINVAL);
  }
  size_t offset = 0;
  while (n - offset >= sizeof record) {
    struct __c_sigrecord signal;
    int number = __c_take_signal(&d->endpoint->mask, 1, &signal);
    if (!number) {
      break;
    }
    memset(&record, 0, sizeof record);
    record.ssi_signo = number;
    record.ssi_code = signal.code;
    record.ssi_int = signal.value.sival_int;
    record.ssi_ptr = (uintptr_t)signal.value.sival_ptr;
    record.ssi_pid = signal.code == SI_KERNEL ? 0 : getpid();
    record.ssi_uid = signal.code == SI_KERNEL ? 0 : getuid();
    memcpy((unsigned char *)buffer + offset, &record, sizeof record);
    offset += sizeof record;
  }
  return offset ? (ssize_t)offset : __c_would_wait(d);
}

static inline ssize_t __c_endpoint_read(struct __c_description *d, void *buffer,
                                        size_t n) {
  struct __c_endpoint *e = d->endpoint;
  if (e->kind == __C_NULL_DEVICE) {
    return 0;
  }
  if (e->spawn_io) {
    return e->spawn_io(e, 2, d->flags, buffer, n);
  }
  if (e->socket) {
    return __c_socket_recv(d, buffer, n, 0, NULL, NULL);
  }
  if (e->kind == __C_TIMERFD) {
    return __c_timer_read(d, buffer, n);
  } else if (e->notifications) {
    return __c_notify_read(d, buffer, n);
  }
  if (e->kind == __C_SIGNALFD) {
    return __c_signal_read(d, buffer, n);
  }
  if (e->kind == __C_COUNTER) {
    if (n < sizeof(uint64_t)) {
      return __c_path_error(EINVAL);
    }
    if (!e->value) {
      return __c_would_wait(d);
    }
    uint64_t value = e->semaphore ? 1 : e->value;
    memcpy(buffer, &value, sizeof value);
    e->value -= value;
    e->writable++;
    return sizeof value;
  }
  if (e->kind != __C_PIPE) {
    return __c_path_error(EINVAL);
  }
  if (!n || (!e->length && !e->writer)) {
    return 0;
  }
  if (!e->length) {
    return __c_would_wait(d);
  }
  if (n > e->length) {
    n = e->length;
  }
  size_t done = 0;
  while (done < n) {
    size_t count = n - done;
    struct __c_pipe_span *span = __c_pipe_chunk(e, done, &count);
    if (!count) {
      break;
    }
    memcpy((unsigned char *)buffer + done, __c_pipe_data(e, span, done), count);
    done += count;
  }
  if (done) {
    __c_pipe_consume(e, done);
  }
  return (ssize_t)done;
}

static inline ssize_t __c_endpoint_write(struct __c_description *d, const void *buffer,
                                         size_t n) {
  struct __c_endpoint *e = d->endpoint;
  if (e->kind == __C_NULL_DEVICE) {
    return (ssize_t)n;
  }
  if (e->spawn_io) {
    return e->spawn_io(e, 3, d->flags, (void *)buffer, n);
  }
  if (e->socket) {
    return __c_socket_send(d, buffer, n, 0, NULL);
  }
  if (e->kind == __C_COUNTER) {
    if (n != sizeof(uint64_t)) {
      return __c_path_error(EINVAL);
    }
    uint64_t value;
    memcpy(&value, buffer, sizeof value);
    if (value == UINT64_MAX) {
      return __c_path_error(EINVAL);
    }
    if (value > UINT64_MAX - 1 - e->value) {
      return __c_would_wait(d);
    }
    e->value += value;
    e->readable++;
    return sizeof value;
  }
  if (e->kind != __C_PIPE) {
    return __c_path_error(EINVAL);
  }
  if (!n) {
    return 0;
  }
  if (!e->reader) {
    raise(SIGPIPE);
    return __c_path_error(EPIPE);
  }
  size_t space = e->capacity - e->length;
  if (!space || (n <= __C_PIPE_ATOMIC && n > space)) {
    return __c_would_wait(d);
  }
  if (n > space) {
    n = space;
  }
  size_t start = (e->start + e->length) % e->capacity;
  size_t first = e->capacity - start;
  if (first > n) {
    first = n;
  }
  memcpy(e->bytes + start, buffer, first);
  if (n > first) {
    memcpy(e->bytes, (const unsigned char *)buffer + first, n - first);
  }
  e->length += n;
  e->readable++;
  return (ssize_t)n;
}
#endif
