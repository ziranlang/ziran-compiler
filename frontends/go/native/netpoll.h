/* Go internal/poll waits on C99 descriptors. Only blocked goroutines have
 * entries in the poll array. Each read and write has its own deadline. */
#include <poll.h>
#ifndef GO_ON_ZX
extern int ppoll(struct pollfd *, nfds_t, const struct timespec *, const sigset_t *);
#endif

typedef struct {
  int fd;
  bool closing;
  int64_t deadline[2];
} GoPollDesc;

typedef struct GoPollWait {
  struct GoPollWait *next;
  GoPollDesc *desc;
  int writing, result;
} GoPollWait;

static GoPollWait *go_poll_waiters;
static struct pollfd *go_poll_fds;
static size_t go_poll_count, go_poll_room;
static void go_park(const void *key);

static void gort_internal_poll_runtime_pollServerInit(void) {
  if (go_poll_count < go_poll_room) {
    return;
  }
  size_t room = go_poll_room ? go_poll_room * 2 : 16;
  if (room <= go_poll_room || room > SIZE_MAX / sizeof *go_poll_fds) {
    go_fatal("too many descriptor waits");
  }
  struct pollfd *p = realloc(go_poll_fds, room * sizeof *p);
  if (!p) {
    go_fatal("out of memory for descriptor waits");
  }
  go_poll_fds = p;
  go_poll_room = room;
}

static void gort_internal_poll_runtime_pollOpen(uint64_t fd, uint64_t *ctx,
                                                int64_t *error) {
  struct stat st;
  *ctx = 0;
  if (fd > INT32_MAX || fstat((int)fd, &st) < 0) {
    *error = fd > INT32_MAX ? EBADF : errno;
    return;
  }
  if (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) {
    *error = EPERM;
    return;
  }
  GoPollDesc *d = calloc(1, sizeof *d);
  if (!d) {
    *error = ENOMEM;
    return;
  }
  d->fd = (int)fd;
  *ctx = (uint64_t)(uintptr_t)d;
  *error = 0;
}

static void go_poll_finish(GoPollWait **at, int result) {
  GoPollWait *w = *at;
  *at = w->next;
  go_poll_count--;
  w->result = result;
  go_wake(w, false);
}

static void gort_internal_poll_runtime_pollUnblock(uint64_t ctx) {
  GoPollDesc *d = (GoPollDesc *)(uintptr_t)ctx;
  d->closing = true;
  for (GoPollWait **at = &go_poll_waiters; *at;) {
    if ((*at)->desc == d) {
      go_poll_finish(at, 1);
    } else {
      at = &(*at)->next;
    }
  }
}

static void gort_internal_poll_runtime_pollClose(uint64_t ctx) {
  gort_internal_poll_runtime_pollUnblock(ctx);
  free((void *)(uintptr_t)ctx);
}

static void gort_internal_poll_runtime_pollSetDeadline(uint64_t ctx, int64_t delay,
                                                       int64_t mode) {
  GoPollDesc *d = (GoPollDesc *)(uintptr_t)ctx;
  int64_t now = gort_time_runtimeNano();
  int64_t end = delay <= 0 ? delay : delay > INT64_MAX - now ? INT64_MAX : now + delay;
  if (mode != 'w') {
    d->deadline[0] = end;
  }
  if (mode != 'r') {
    d->deadline[1] = end;
  }
}

/* Codes match convertErr in internal/poll/fd_poll_runtime.go. */
static int64_t gort_internal_poll_runtime_pollReset(uint64_t ctx, int64_t mode) {
  GoPollDesc *d = (GoPollDesc *)(uintptr_t)ctx;
  int64_t end = d->deadline[mode == 'w'];
  return d->closing ? 1 : end && end <= gort_time_runtimeNano() ? 2 : 0;
}

static int64_t gort_internal_poll_runtime_pollWait(uint64_t ctx, int64_t mode) {
  int64_t result = gort_internal_poll_runtime_pollReset(ctx, mode);
  if (result) {
    return result;
  }
  gort_internal_poll_runtime_pollServerInit();
  GoPollWait w = {go_poll_waiters, (GoPollDesc *)(uintptr_t)ctx, mode == 'w', 0};
  go_poll_waiters = &w;
  go_poll_count++;
  go_park(&w);
  return w.result;
}

/* Mask signals while checking the notification flag. ppoll releases the
 * mask atomically as it begins sleeping, avoiding a lost wakeup. */
static int go_poll_system(int64_t left) {
  struct timespec timeout = {left / 1000000000, left % 1000000000};
  const struct timespec *limit = left < 0 ? NULL : &timeout;
#ifndef GO_ON_ZX
  if (go_signal_waiting && go_signal_count && left) {
    sigset_t all, previous;
    sigfillset(&all);
    sigprocmask(SIG_BLOCK, &all, &previous);
    int result =
        go_signal_event ? 0 : ppoll(go_poll_fds, go_poll_count, limit, &previous);
    int saved = errno;
    sigprocmask(SIG_SETMASK, &previous, NULL);
    errno = saved;
    return result;
  }
#endif
  return ppoll(go_poll_fds, go_poll_count, limit, NULL);
}

static void go_poll_run(int64_t left) {
  int64_t now = gort_time_runtimeNano();
  size_t i = 0;
  for (GoPollWait *w = go_poll_waiters; w; w = w->next) {
    int64_t end = w->desc->deadline[w->writing];
    if (end) {
      int64_t remaining = end <= now ? 0 : end - now;
      if (left < 0 || remaining < left) {
        left = remaining;
      }
    }
    go_poll_fds[i++] = (struct pollfd){w->desc->fd, w->writing ? POLLOUT : POLLIN, 0};
  }
  if (go_poll_system(left) < 0) {
    if (errno == EINTR) {
      return;
    }
    if (errno == ENOTSUP && left < 0) {
      go_fatal("all goroutines are asleep - deadlock!");
    }
    go_fatal("descriptor poll failed");
  }
  now = gort_time_runtimeNano();
  i = 0;
  for (GoPollWait **at = &go_poll_waiters; *at;) {
    GoPollWait *w = *at;
    int64_t end = w->desc->deadline[w->writing];
    int events = go_poll_fds[i++].revents;
    if (end && end <= now) {
      go_poll_finish(at, 2);
    } else if (events) {
      go_poll_finish(at, events & POLLNVAL ? 3 : 0);
    } else {
      at = &w->next;
    }
  }
}
