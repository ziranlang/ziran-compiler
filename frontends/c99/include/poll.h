#ifndef ZIRAN_C99_POLL_H
#define ZIRAN_C99_POLL_H
#include <fcntl.h>
#include <__clock_wait.h>
#include <signal.h>

typedef unsigned nfds_t;

struct pollfd {
  int fd;
  short events, revents;
};

#define POLLIN 1
#define POLLPRI 2
#define POLLOUT 4
#define POLLERR 8
#define POLLHUP 16
#define POLLNVAL 32
#define POLLRDNORM 64
#define POLLRDBAND 128
#define POLLWRNORM 256
#define POLLWRBAND 512
#define POLLRDHUP 8192

static inline unsigned __c_watch_ready(struct __c_watch *w);

static inline unsigned __c_ready(struct __c_description *d) {
  if (d->file) {
    return POLLIN | POLLRDNORM | POLLOUT | POLLWRNORM;
  }
  struct __c_endpoint *e = d->endpoint;
  if (!e) {
    /* Output channels accept writes. Input readiness is host-dependent. */
    return d->channel == 1 ? 0 : POLLOUT | POLLWRNORM;
  }
  if (e->socket) {
    struct __c_socket *s = e->socket;
    if (s->listening) {
      return s->first ? POLLIN | POLLRDNORM : 0;
    }
    unsigned events = 0;
    if (s->head || s->read_closed) {
      events |= POLLIN | POLLRDNORM;
    }
    if (s->read_closed) {
      events |= POLLRDHUP;
    }
    if (s->read_closed && s->write_closed) {
      events |= POLLHUP;
    }
    if (!s->peer || s->peer->length < __C_SOCKET_CAPACITY) {
      events |= POLLOUT | POLLWRNORM;
    }
    return events;
  }
  if (e->notifications) {
    return e->notifications->first ? POLLIN | POLLRDNORM : 0;
  }
  if (e->kind == __C_TIMERFD) {
    if (__c_timer_refresh(e) < 0) {
      return POLLERR;
    }
    return e->value ? POLLIN : 0;
  }
  if (e->kind == __C_SIGNALFD) {
    e->readable = __c_signal_generation + 1;
    return __c_pending_signal(&e->mask, 0) ? POLLIN : 0;
  }
  if (e->kind == __C_COUNTER) {
    return (e->value ? POLLIN : 0) | (e->value < UINT64_MAX - 1 ? POLLOUT : 0);
  }
  if (e->kind == __C_PIPE) {
    int access = d->flags & O_ACCMODE;
    unsigned events = 0;
    if (access != O_WRONLY) {
      if (e->length) {
        events |= POLLIN | POLLRDNORM;
      }
      if (!e->writer && (!e->fifo || e->fifo_epoch != d->fifo_epoch)) {
        events |= POLLHUP;
      }
    }
    if (access != O_RDONLY) {
      if (e->capacity - e->length >= __C_PIPE_ATOMIC) {
        events |= POLLOUT | POLLWRNORM;
      }
      if (!e->reader) {
        events |= POLLERR;
      }
    }
    return events;
  }
  for (struct __c_watch *w = e->watches; w; w = w->next) {
    if (__c_watch_ready(w)) {
      return POLLIN | POLLRDNORM;
    }
  }
  return 0;
}

/* Count read and write notifications independently. In particular a drain
 * and refill can occur between waits without a sampled empty state. */
static inline unsigned __c_watch_ready(struct __c_watch *w) {
  if (w->disabled) {
    return 0;
  }
  unsigned ready = __c_ready(w->target) & (w->events | POLLERR | POLLHUP);
  if (w->events & (1U << 31)) {
    struct __c_endpoint *e = w->target->endpoint;
    if ((!(ready & (POLLIN | POLLRDNORM | POLLRDHUP | POLLHUP)) ||
         w->seen_read == e->readable) &&
        (!(ready & (POLLOUT | POLLWRNORM | POLLERR)) || w->seen_write == e->writable)) {
      return 0;
    }
  }
  return ready;
}

static inline int __c_bad_timeout(const struct timespec *timeout) {
  return timeout && (timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000 ||
                     timeout->tv_sec < 0);
}

/* Ready descriptors take priority over waiting. Only exchange the mask
 * for a wait that could sleep, then restore it before reporting EINTR. */
static inline int __c_wait_empty(const struct timespec *timeout, const sigset_t *mask) {
  if (mask && __c_interrupt_mask(*mask)) {
    return __c_path_error(EINTR);
  }
  if (timeout && !timeout->tv_sec && !timeout->tv_nsec) {
    return 0;
  }
  /* Only the executing image thread can mutate these descriptors. Without
   * a deadline or pending signal, no other thread can wake it. */
  return timeout ? nanosleep(timeout, NULL) : __c_path_error(ENOTSUP);
}

/* Among the requested read events only an armed timer can become ready
 * while the image sleeps. Include watches when polling an epoll queue. */
static inline int64_t __c_timer_limit(struct __c_description *d, unsigned events,
                                      int64_t limit) {
  struct __c_endpoint *e = d->endpoint;
  if (!e || !(events & POLLIN)) {
    return limit;
  }
  if (e->kind == __C_EPOLL) {
    for (struct __c_watch *w = e->watches; w; w = w->next) {
      if (!w->disabled) {
        limit = __c_timer_limit(w->target, w->events, limit);
      }
    }
  } else if (e->kind == __C_TIMERFD && !e->value && e->deadline) {
    int64_t left = __c_timer_refresh(e);
    if (left < 0 || e->value) {
      return 0;
    }
    if (limit < 0 || left < limit) {
      limit = left;
    }
  }
  return limit;
}

/* A positive result asks the caller to sample all descriptors again. */
static inline int __c_wait_timers(int64_t limit, const struct timespec *timeout,
                                  const sigset_t *mask) {
  if (limit < 0) {
    return __c_wait_empty(timeout, mask);
  }
  if (timeout && __c_timer_ns(timeout) < limit) {
    return __c_wait_empty(timeout, mask) < 0 ? -1 : 1;
  }
  struct timespec delay = __c_timer_split(limit);
  return __c_wait_empty(&delay, mask) < 0 ? -1 : 1;
}

/* Bionic filters reserved signals at the public API boundary. Raw calls
 * use the supplied kernel mask without changing the caller's storage. */
static inline const sigset64_t *__c_public_wait_mask(const sigset64_t *mask,
                                                     sigset64_t *filtered) {
  if (!mask) {
    return NULL;
  }
  *filtered = *mask;
  __c_mask_sanitize(filtered);
  return filtered;
}

/* Linux updates the caller's timespec for direct ppoll and pselect6 calls.
 * Keep absolute times separate to avoid overflowing long waits. */
static inline int __c_wait_start(const struct timespec *timeout,
                                 struct timespec *start) {
  if (__c_bad_timeout(timeout)) {
    return __c_path_error(EINVAL);
  }
  if (timeout && (timeout->tv_sec || timeout->tv_nsec)) {
    return clock_gettime(CLOCK_MONOTONIC, start);
  }
  return 0;
}

static inline int __c_wait_finish(int result, struct timespec *timeout,
                                  const struct timespec *start) {
  if (!timeout || (!timeout->tv_sec && !timeout->tv_nsec) ||
      (result < 0 && errno != EINTR)) {
    return result;
  }
  if (!result) {
    timeout->tv_sec = timeout->tv_nsec = 0;
    return 0;
  }
  struct timespec end;
  if (clock_gettime(CLOCK_MONOTONIC, &end) < 0) {
    return -1;
  }
  timeout->tv_sec -= end.tv_sec - start->tv_sec;
  timeout->tv_nsec -= end.tv_nsec - start->tv_nsec;
  if (timeout->tv_nsec < 0) {
    timeout->tv_nsec += 1000000000;
    timeout->tv_sec--;
  } else if (timeout->tv_nsec >= 1000000000) {
    timeout->tv_nsec -= 1000000000;
    timeout->tv_sec++;
  }
  if (timeout->tv_sec < 0) {
    timeout->tv_sec = timeout->tv_nsec = 0;
  }
  return result;
}

static inline int __c_poll_once(struct pollfd *items, nfds_t count,
                                const struct timespec *timeout,
                                const sigset64_t *mask) {
  if (__c_bad_timeout(timeout)) {
    return __c_path_error(EINVAL);
  }
  if (count && !items) {
    return __c_path_error(EFAULT);
  }
  __c_fd_init();
  zx_value (*process_call)(zx_value) = NULL;
  zx_value requests = zxv_undefined(), reply = zxv_undefined();
  unsigned index = 0;
  int waited = 0;
  int64_t limit = -1;
  int ready = 0;
scan:

  for (nfds_t i = 0; i < count; i++) {
    int fd = items[i].fd;
    unsigned flags = 0;
    if (fd >= 0) {
      struct __c_description *d = fd < __C_FD_LIMIT ? __c_slots[fd].description : NULL;
      if (d && (d->flags & O_PATH)) {
        d = NULL;
      }
      if (!waited && d) {
        limit = __c_timer_limit(d, items[i].events, limit);
      }
      struct __c_endpoint *e = d ? d->endpoint : NULL;
      if (e && e->process_call) {
        if (waited) {
          flags = (unsigned)__c_info_field(reply, index++);
        } else {
          if (!process_call) {
            process_call = e->process_call;
            requests = zxv_array();
          }
          int end = e->kind == __C_PIDFD ? -1 : (d->flags & O_ACCMODE);
          zxv_append(requests,
                     zxv_record("handle", e->process_handle, "end", zxv_number(end),
                                "events", zxv_number(items[i].events)));
        }
      } else {
        flags = d ? (__c_ready(d) & (items[i].events | POLLERR | POLLHUP)) : POLLNVAL;
      }
    }
    items[i].revents = flags;
    if (flags) {
      ready++;
    }
  }
  if (process_call && !waited) {
    /* Sample host descriptors even when a local descriptor is ready. A
     * guest timer can shorten the one kernel wait, never extend it. */
    int64_t ns = timeout ? __c_timer_ns(timeout) : -1;
    if (limit >= 0 && (ns < 0 || limit < ns)) {
      ns = limit;
    }
    if (ready || (mask && ((__c_pending.words[0] & ~mask->words[0]) ||
                           (__c_pending.words[1] & ~mask->words[1])))) {
      ns = 0;
    }
    struct timespec delay = __c_timer_split(ns < 0 ? 0 : ns);
    reply = process_call(zxv_record("child", zxv_string("poll"), "items", requests,
                                    "seconds", zxv_number(ns < 0 ? -1 : delay.tv_sec),
                                    "nanos", zxv_number(delay.tv_nsec)));
    if (__c_info_status(reply) < 0) {
      return -1;
    }
    reply = zxv_get(reply, zxv_number(1));
    ready = 0;
    waited = 1;
    goto scan;
  }
  if (ready || waited) {
    if (process_call && !ready && mask && __c_interrupt_mask(*mask)) {
      return __c_path_error(EINTR);
    }
    return ready;
  }
  waited = __c_wait_timers(limit, timeout, mask);
  if (waited > 0) {
    goto scan;
  }
  return waited;
}

static inline int __c_ppoll(struct pollfd *items, nfds_t count,
                            const struct timespec *timeout, const sigset64_t *mask) {
  if (!__ztask_live || (timeout && !timeout->tv_sec && !timeout->tv_nsec)) {
    return __c_poll_once(items, count, timeout, mask);
  }
  struct timespec start;
  if (__c_wait_start(timeout, &start) < 0) {
    return -1;
  }
  const struct timespec probe = {0, 0};
  for (;;) {
    /* Rebuild both local and host descriptor sets after each suspension. */
    int ready = __c_poll_once(items, count, &probe, mask);
    if (ready) {
      return ready;
    }
    int again = ztask_io_pause(&start, timeout);
    if (again <= 0) {
      return again;
    }
  }
}

static inline int __ppoll(struct pollfd *items, nfds_t count, struct timespec *timeout,
                          const sigset64_t *mask, size_t size) {
  if (mask && size != sizeof *mask) {
    return __c_path_error(EINVAL);
  }
  struct timespec start;
  if (__c_wait_start(timeout, &start) < 0) {
    return -1;
  }
  int result = __c_ppoll(items, count, timeout, mask);
  return __c_wait_finish(result, timeout, &start);
}

static inline int ppoll64(struct pollfd *items, nfds_t count,
                          const struct timespec *timeout, const sigset64_t *mask) {
  sigset64_t filtered;
  return __c_ppoll(items, count, timeout, __c_public_wait_mask(mask, &filtered));
}

static inline int ppoll(struct pollfd *items, nfds_t count,
                        const struct timespec *timeout, const sigset_t *mask) {
  return ppoll64(items, count, timeout, mask);
}

static inline int poll(struct pollfd *items, nfds_t count, int ms) {
  struct timespec timeout = {ms / 1000, (ms % 1000) * 1000000};
  return ppoll(items, count, ms < 0 ? NULL : &timeout, NULL);
}

static inline void __c_check_poll(nfds_t count, size_t capacity) {
  if (count > capacity / sizeof(struct pollfd)) {
    abort();
  }
}

static inline int __poll_chk(struct pollfd *items, nfds_t count, int ms,
                             size_t capacity) {
  __c_check_poll(count, capacity);
  return poll(items, count, ms);
}

static inline int __ppoll_chk(struct pollfd *items, nfds_t count,
                              const struct timespec *timeout, const sigset_t *mask,
                              size_t capacity) {
  __c_check_poll(count, capacity);
  return ppoll(items, count, timeout, mask);
}

static inline int __ppoll64_chk(struct pollfd *items, nfds_t count,
                                const struct timespec *timeout, const sigset64_t *mask,
                                size_t capacity) {
  __c_check_poll(count, capacity);
  return ppoll64(items, count, timeout, mask);
}
#endif
