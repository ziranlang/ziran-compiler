#ifndef ZIRAN_C99_ANDROID_LOOPER_H
#define ZIRAN_C99_ANDROID_LOOPER_H
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

typedef struct ALooper ALooper;
typedef int (*ALooper_callbackFunc)(int, int, void *);

enum {
  ALOOPER_PREPARE_ALLOW_NON_CALLBACKS = 1,
  ALOOPER_POLL_WAKE = -1,
  ALOOPER_POLL_CALLBACK = -2,
  ALOOPER_POLL_TIMEOUT = -3,
  ALOOPER_POLL_ERROR = -4,
  ALOOPER_EVENT_INPUT = 1,
  ALOOPER_EVENT_OUTPUT = 2,
  ALOOPER_EVENT_ERROR = 4,
  ALOOPER_EVENT_HANGUP = 8,
  ALOOPER_EVENT_INVALID = 16
};

struct __c_looper_request {
  int fd, ident, events;
  unsigned sequence;
  ALooper_callbackFunc callback;
  void *data;
  struct __c_looper_request *next;
};

struct ALooper {
  int queue, wake, options, refs;
  unsigned sequence;
  struct __c_looper_request *requests;
  struct __c_looper_request ready[16];
  int index, count;
};

/* A C image has a single calling thread. Its binding owns one reference. */
ALooper *__c_thread_looper;

static inline ALooper *ALooper_forThread(void) {
  return __c_thread_looper;
}

static inline void ALooper_acquire(ALooper *loop) {
  loop->refs++;
}

static inline void ALooper_release(ALooper *loop) {
  if (--loop->refs) {
    return;
  }
  while (loop->requests) {
    struct __c_looper_request *r = loop->requests;
    loop->requests = r->next;
    free(r);
  }
  close(loop->queue);
  close(loop->wake);
  if (loop == __c_thread_looper) {
    __c_thread_looper = NULL;
  }
  free(loop);
}

static inline ALooper *ALooper_prepare(int options) {
  if (__c_thread_looper) {
    return __c_thread_looper;
  }
  ALooper *loop = calloc(1, sizeof *loop);
  if (!loop) {
    return NULL;
  }
  loop->options = options;
  loop->refs = 1;
  loop->queue = epoll_create1(EPOLL_CLOEXEC);
  loop->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  struct epoll_event event = {0};
  event.events = EPOLLIN;
  if (loop->queue < 0 || loop->wake < 0 ||
      epoll_ctl(loop->queue, EPOLL_CTL_ADD, loop->wake, &event)) {
    if (loop->queue >= 0) {
      close(loop->queue);
    }
    if (loop->wake >= 0) {
      close(loop->wake);
    }
    free(loop);
    return NULL;
  }
  __c_thread_looper = loop;
  return loop;
}

static inline void ALooper_wake(ALooper *loop) {
  eventfd_write(loop->wake, 1);
}

static inline struct __c_looper_request **__c_looper_slot(ALooper *loop, int fd) {
  struct __c_looper_request **p = &loop->requests;
  while (*p && (*p)->fd != fd) {
    p = &(*p)->next;
  }
  return p;
}

static inline int ALooper_addFd(ALooper *loop, int fd, int ident, int events,
                                ALooper_callbackFunc callback, void *data) {
  if (!callback &&
      (ident < 0 || !(loop->options & ALOOPER_PREPARE_ALLOW_NON_CALLBACKS))) {
    return -1;
  }
  struct __c_looper_request **slot = __c_looper_slot(loop, fd);
  struct __c_looper_request *r = *slot;
  struct epoll_event event = {0};
  if (events & ALOOPER_EVENT_INPUT) {
    event.events |= EPOLLIN;
  }
  if (events & ALOOPER_EVENT_OUTPUT) {
    event.events |= EPOLLOUT;
  }
  /* Sequence zero is reserved for the event counter. A reused descriptor can
   * still have a watch on an older open file description through dup(). */
  if (!++loop->sequence) {
    ++loop->sequence;
  }
  event.data.u32 = loop->sequence;
  if (!r) {
    r = calloc(1, sizeof *r);
    if (!r) {
      return -1;
    }
    if (epoll_ctl(loop->queue, EPOLL_CTL_ADD, fd, &event)) {
      free(r);
      return -1;
    }
    *slot = r;
  } else if (epoll_ctl(loop->queue, EPOLL_CTL_MOD, fd, &event)) {
    if (errno != ENOENT || epoll_ctl(loop->queue, EPOLL_CTL_ADD, fd, &event)) {
      return -1;
    }
  }
  r->fd = fd;
  r->ident = callback ? ALOOPER_POLL_CALLBACK : ident;
  r->callback = callback;
  r->data = data;
  r->sequence = loop->sequence;
  return 1;
}

static inline int ALooper_removeFd(ALooper *loop, int fd) {
  struct __c_looper_request **slot = __c_looper_slot(loop, fd);
  struct __c_looper_request *r = *slot;
  if (!r) {
    return 0;
  }
  *slot = r->next;
  free(r);
  if (epoll_ctl(loop->queue, EPOLL_CTL_DEL, fd, NULL) && errno != EBADF &&
      errno != ENOENT) {
    return -1;
  }
  return 1;
}

static inline int __c_looper_dispatch(ALooper *loop, int ms) {
  struct epoll_event batch[16];
  int n = epoll_wait(loop->queue, batch, 16, ms);
  if (n < 0) {
    return errno == EINTR ? ALOOPER_POLL_WAKE : ALOOPER_POLL_ERROR;
  }
  if (!n) {
    return ALOOPER_POLL_TIMEOUT;
  }
  int result = ALOOPER_POLL_WAKE;
  /* Snapshot the whole batch before a callback can replace another watch. */
  for (int i = 0; i < n; ++i) {
    unsigned seq = batch[i].data.u32;
    if (!seq) {
      eventfd_t value;
      eventfd_read(loop->wake, &value);
      continue;
    }
    struct __c_looper_request *r = loop->requests;
    while (r && r->sequence != seq) {
      r = r->next;
    }
    if (!r) {
      continue;
    }
    struct __c_looper_request *out = &loop->ready[loop->count++];
    *out = *r;
    unsigned mask = batch[i].events;
    out->events = 0;
    if (mask & EPOLLIN) {
      out->events |= ALOOPER_EVENT_INPUT;
    }
    if (mask & EPOLLOUT) {
      out->events |= ALOOPER_EVENT_OUTPUT;
    }
    if (mask & EPOLLERR) {
      out->events |= ALOOPER_EVENT_ERROR;
    }
    if (mask & EPOLLHUP) {
      out->events |= ALOOPER_EVENT_HANGUP;
    }
  }
  for (int i = 0; i < loop->count; ++i) {
    struct __c_looper_request *r = &loop->ready[i];
    if (!r->callback) {
      continue;
    }
    result = ALOOPER_POLL_CALLBACK;
    if (!r->callback(r->fd, r->events, r->data)) {
      struct __c_looper_request *current = *__c_looper_slot(loop, r->fd);
      if (current && current->sequence == r->sequence) {
        ALooper_removeFd(loop, r->fd);
      }
    }
  }
  while (loop->count && loop->ready[loop->count - 1].callback) {
    --loop->count;
  }
  return result;
}

static inline int ALooper_pollOnce(int ms, int *fd, int *events, void **data) {
  ALooper *loop = ALooper_forThread();
  int result = ALOOPER_POLL_ERROR;
  if (loop) {
    if (loop->index == loop->count) {
      loop->index = loop->count = 0;
      result = __c_looper_dispatch(loop, ms);
    }
    while (loop->index < loop->count) {
      struct __c_looper_request *r = &loop->ready[loop->index++];
      if (r->callback) {
        continue;
      }
      if (fd) {
        *fd = r->fd;
      }
      if (events) {
        *events = r->events;
      }
      if (data) {
        *data = r->data;
      }
      return r->ident;
    }
  }
  if (fd) {
    *fd = 0;
  }
  if (events) {
    *events = 0;
  }
  if (data) {
    *data = NULL;
  }
  return result;
}

static inline int64_t __c_looper_now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static inline int ALooper_pollAll(int ms, int *fd, int *events, void **data) {
  int64_t deadline = ms > 0 ? __c_looper_now() + (int64_t)ms * 1000000 : 0;
  for (;;) {
    int result = ALooper_pollOnce(ms, fd, events, data);
    if (result != ALOOPER_POLL_CALLBACK) {
      return result;
    }
    if (ms > 0) {
      int64_t left = deadline - __c_looper_now();
      if (left <= 0) {
        return ALOOPER_POLL_TIMEOUT;
      }
      ms = (int)((left + 999999) / 1000000);
    }
  }
}
#endif
