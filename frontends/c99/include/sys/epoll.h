#ifndef ZIRAN_SYS_EPOLL_H
#define ZIRAN_SYS_EPOLL_H
#include <poll.h>
#define EPOLL_CLOEXEC O_CLOEXEC
#define EPOLL_CTL_ADD 1
#define EPOLL_CTL_DEL 2
#define EPOLL_CTL_MOD 3
#define EPOLLIN POLLIN
#define EPOLLOUT POLLOUT
#define EPOLLERR POLLERR
#define EPOLLHUP POLLHUP
#define EPOLLPRI POLLPRI
#define EPOLLRDNORM POLLRDNORM
#define EPOLLWRNORM POLLWRNORM
#define EPOLLRDHUP POLLRDHUP
#define EPOLLONESHOT (1U << 30)
#define EPOLLET (1U << 31)

typedef union epoll_data {
  void *ptr;
  int fd;
  uint32_t u32;
  uint64_t u64;
} epoll_data_t;

struct epoll_event {
  uint32_t events;
  epoll_data_t data;
};

static inline int epoll_create1(int flags) {
  if (flags & ~EPOLL_CLOEXEC) {
    return __c_path_error(EINVAL);
  }
  return __c_endpoint_new(__C_EPOLL, O_RDWR | flags);
}

static inline int epoll_create(int size) {
  return size > 0 ? epoll_create1(0) : __c_path_error(EINVAL);
}

static inline int epoll_ctl(int ep, int op, int fd, struct epoll_event *event) {
  struct __c_description *handle = __c_get_fd(ep);
  struct __c_description *target = __c_get_fd(fd);
  if (!handle || !target) {
    return -1;
  }
  struct __c_endpoint *queue = handle->endpoint;
  if (!queue || queue->kind != __C_EPOLL || handle == target || op < 1 || op > 3) {
    return __c_path_error(EINVAL);
  }
  if (target->file) {
    return __c_path_error(EPERM);
  }
  if (!target->endpoint || target->endpoint->kind == __C_EPOLL) {
    return __c_path_error(ENOTSUP);
  }
  if (op != EPOLL_CTL_DEL && !event) {
    return __c_path_error(EFAULT);
  }
  struct __c_watch *w = queue->watches;
  while (w && (w->fd != fd || w->target != target)) {
    w = w->next;
  }
  if (op == EPOLL_CTL_ADD) {
    if (w) {
      return __c_path_error(EEXIST);
    }
    w = calloc(1, sizeof *w);
    if (!w) {
      return __c_path_error(ENOMEM);
    }
    w->queue = queue;
    w->target = target;
    w->fd = fd;
    w->next = queue->watches;
    queue->watches = w;
    w->at_target = target->watchers;
    target->watchers = w;
  } else if (!w) {
    return __c_path_error(ENOENT);
  } else if (op == EPOLL_CTL_DEL) {
    __c_unwatch(w);
    return 0;
  }
  w->events = event->events;
  memcpy(&w->data, &event->data, sizeof w->data);
  w->disabled = 0;
  w->seen_read = w->seen_write = 0;
  return 0;
}

/* Move delivered watches to the back. A partial batch must not starve a
 * second ready watch when both still have level-triggered data. */
static inline int __c_epoll_pwait(int fd, struct epoll_event *out, int maximum,
                                  const struct timespec *timeout,
                                  const sigset64_t *mask) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  struct __c_endpoint *queue = d->endpoint;
  if (!queue || queue->kind != __C_EPOLL || maximum <= 0 || __c_bad_timeout(timeout)) {
    return __c_path_error(EINVAL);
  }
  if (!out) {
    return __c_path_error(EFAULT);
  }
  int count = 0;
  struct __c_watch *delivered = NULL;
  struct __c_watch **tail = &delivered;
  struct __c_watch **p = &queue->watches;
  int waited = 0;
scan:
  while (*p && count < maximum) {
    struct __c_watch *w = *p;
    unsigned ready = __c_watch_ready(w);
    if (!ready) {
      p = &w->next;
      continue;
    }
    out[count].events = ready;
    memcpy(&out[count].data, &w->data, sizeof w->data);
    count++;
    w->disabled = (w->events & EPOLLONESHOT) != 0;
    w->seen_read = w->target->endpoint->readable;
    w->seen_write = w->target->endpoint->writable;
    *p = w->next;
    w->next = NULL;
    *tail = w;
    tail = &w->next;
  }
  if (!count) {
    if (waited) {
      return 0;
    }
    waited = __c_wait_timers(__c_timer_limit(d, POLLIN, -1), timeout, mask);
    if (waited <= 0) {
      return waited;
    }
    p = &queue->watches;
    goto scan;
  }
  while (*p) {
    p = &(*p)->next;
  }
  *p = delivered;
  return count;
}

static inline int __epoll_pwait(int fd, struct epoll_event *out, int maximum, int ms,
                                const sigset64_t *mask, size_t size) {
  if (mask && size != sizeof *mask) {
    return __c_path_error(EINVAL);
  }
  struct timespec timeout = {ms / 1000, (ms % 1000) * 1000000};
  return __c_epoll_pwait(fd, out, maximum, ms < 0 ? NULL : &timeout, mask);
}

static inline int epoll_pwait2_64(int fd, struct epoll_event *out, int maximum,
                                  const struct timespec *timeout,
                                  const sigset64_t *mask) {
  sigset64_t filtered;
  return __c_epoll_pwait(fd, out, maximum, timeout,
                         __c_public_wait_mask(mask, &filtered));
}

static inline int epoll_pwait2(int fd, struct epoll_event *out, int maximum,
                               const struct timespec *timeout, const sigset_t *mask) {
  return epoll_pwait2_64(fd, out, maximum, timeout, mask);
}

static inline int epoll_pwait64(int fd, struct epoll_event *out, int maximum, int ms,
                                const sigset64_t *mask) {
  sigset64_t filtered;
  return __epoll_pwait(fd, out, maximum, ms, __c_public_wait_mask(mask, &filtered),
                       sizeof filtered);
}

static inline int epoll_pwait(int fd, struct epoll_event *out, int maximum, int ms,
                              const sigset_t *mask) {
  return epoll_pwait64(fd, out, maximum, ms, mask);
}

static inline int epoll_wait(int fd, struct epoll_event *out, int maximum, int ms) {
  return epoll_pwait(fd, out, maximum, ms, NULL);
}
#endif
