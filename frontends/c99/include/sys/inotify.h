#ifndef ZIRAN_C99_SYS_INOTIFY_H
#define ZIRAN_C99_SYS_INOTIFY_H
#include <fcntl.h>

struct inotify_event {
  int wd;
  uint32_t mask, cookie, len;
  char name[];
};

#define IN_ACCESS __C_IN_ACCESS
#define IN_MODIFY __C_IN_MODIFY
#define IN_ATTRIB __C_IN_ATTRIB
#define IN_CLOSE_WRITE __C_IN_CLOSE_WRITE
#define IN_CLOSE_NOWRITE __C_IN_CLOSE_NOWRITE
#define IN_OPEN __C_IN_OPEN
#define IN_MOVED_FROM __C_IN_MOVED_FROM
#define IN_MOVED_TO __C_IN_MOVED_TO
#define IN_CREATE __C_IN_CREATE
#define IN_DELETE __C_IN_DELETE
#define IN_DELETE_SELF __C_IN_DELETE_SELF
#define IN_MOVE_SELF __C_IN_MOVE_SELF
#define IN_UNMOUNT 0x00002000U
#define IN_Q_OVERFLOW 0x00004000U
#define IN_IGNORED 0x00008000U
#define IN_ONLYDIR 0x01000000U
#define IN_DONT_FOLLOW 0x02000000U
#define IN_EXCL_UNLINK 0x04000000U
#define IN_MASK_CREATE 0x10000000U
#define IN_MASK_ADD 0x20000000U
#define IN_ISDIR 0x40000000U
#define IN_ONESHOT 0x80000000U
#define IN_NONBLOCK O_NONBLOCK
#define IN_CLOEXEC O_CLOEXEC
#define IN_CLOSE (IN_CLOSE_WRITE | IN_CLOSE_NOWRITE)
#define IN_MOVE (IN_MOVED_FROM | IN_MOVED_TO)
#define IN_ALL_EVENTS 0xfffU

/* A short read must leave the next whole event queued. Name payloads are
 * padded to a multiple of the event header, including the terminating NUL. */
static inline void __c_notify_send(struct __c_notifications *q, int wd, unsigned mask,
                                   unsigned cookie, const char *name) {
  size_t size = name ? strlen(name) + 1 : 0;
  size_t len = (size + 15) & ~15U;
  struct __c_notice *n = q->last;
  if (n && n->event.wd == wd && n->event.mask == mask && n->event.cookie == cookie &&
      n->event.len == len && (!name || !strcmp((char *)(n + 1), name))) {
    return;
  }
  if (q->last == &q->overflow) {
    return;
  }
  n = q->count >= 16384 ? NULL : calloc(1, sizeof *n + len);
  if (!n) {
    n = &q->overflow;
    n->next = NULL;
    n->event.wd = -1;
    n->event.mask = IN_Q_OVERFLOW;
  } else {
    n->event.wd = wd;
    n->event.mask = mask;
    n->event.cookie = cookie;
    n->event.len = len;
    if (size) {
      memcpy(n + 1, name, size);
    }
  }
  if (q->last) {
    q->last->next = n;
  } else {
    q->first = n;
  }
  q->last = n;
  q->count++;
  q->endpoint->readable++;
}

static inline void __c_notify_drop(struct __c_notifications *q, struct __c_mark **at) {
  struct __c_mark *w = *at;
  *at = w->next;
  __c_notify_send(q, w->wd, IN_IGNORED, 0, NULL);
  free(w);
}

static inline void __c_notify_emit(__c_file *file, const char *path, unsigned mask,
                                   unsigned cookie) {
  const char *slash = path ? strrchr(path, '/') : NULL;
  size_t prefix = slash ? (size_t)(slash - path) : 0;
  if (slash && !prefix) {
    prefix = 1;
  }
  for (struct __c_notifications *q = __c_notification_queues; q; q = q->next) {
    struct __c_mark **at = &q->marks;
    while (*at) {
      struct __c_mark *w = *at;
      int self = w->file == file;
      int parent = slash && w->file->directory && w->file->name &&
                   strlen(w->file->name) == prefix &&
                   !strncmp(w->file->name, path, prefix);
      int deliver = (w->mask & mask) &&
                    (parent || (self && !(mask & (IN_CREATE | IN_DELETE | IN_MOVE))));
      if (deliver) {
        unsigned flags =
            file->directory && mask != IN_DELETE_SELF && mask != IN_MOVE_SELF ? IN_ISDIR
                                                                              : 0;
        __c_notify_send(q, w->wd, mask | flags, cookie, parent ? slash + 1 : NULL);
      }
      if ((self && mask == IN_DELETE_SELF) || (deliver && (w->mask & IN_ONESHOT))) {
        __c_notify_drop(q, at);
      } else {
        at = &w->next;
      }
    }
  }
}

static inline int inotify_init1(int flags) {
  if (flags & ~(IN_NONBLOCK | IN_CLOEXEC)) {
    return __c_path_error(EINVAL);
  }
  struct __c_notifications *q = calloc(1, sizeof *q);
  if (!q) {
    return __c_path_error(ENOMEM);
  }
  int fd = __c_endpoint_new(__C_INOTIFY, flags);
  if (fd < 0) {
    free(q);
    return -1;
  }
  q->endpoint = __c_slots[fd].description->endpoint;
  q->endpoint->notifications = q;
  q->next = __c_notification_queues;
  __c_notification_queues = q;
  __c_observer_state.emit = __c_notify_emit;
  return fd;
}

static inline int inotify_init(void) {
  return inotify_init1(0);
}

static inline struct __c_notifications *__c_notify_queue(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return NULL;
  }
  if (!d->endpoint || !d->endpoint->notifications) {
    errno = EINVAL;
    return NULL;
  }
  return d->endpoint->notifications;
}

static inline int inotify_add_watch(int fd, const char *path, uint32_t mask) {
  unsigned allowed = IN_ALL_EVENTS | IN_UNMOUNT | IN_Q_OVERFLOW | IN_IGNORED |
                     IN_ONLYDIR | IN_DONT_FOLLOW | IN_EXCL_UNLINK | IN_MASK_CREATE |
                     IN_MASK_ADD | IN_ISDIR | IN_ONESHOT;
  if (!mask || (mask & ~allowed) || ((mask & IN_MASK_CREATE) && (mask & IN_MASK_ADD))) {
    return __c_path_error(EINVAL);
  }
  struct __c_notifications *q = __c_notify_queue(fd);
  if (!q) {
    return -1;
  }
  __c_file *file = __c_find_path(path, !(mask & IN_DONT_FOLLOW));
  if (!file) {
    return -1;
  }
  if ((mask & IN_ONLYDIR) && !file->directory) {
    return __c_path_error(ENOTDIR);
  }
  if (!(file->mode & 0400)) {
    return __c_path_error(EACCES);
  }
  for (struct __c_mark *w = q->marks; w; w = w->next) {
    if (w->file == file) {
      if (mask & IN_MASK_CREATE) {
        return __c_path_error(EEXIST);
      }
      w->mask = (mask & IN_MASK_ADD) ? w->mask | mask : mask;
      return w->wd;
    }
  }
  if (q->next_wd == INT_MAX) {
    return __c_path_error(ENOSPC);
  }
  struct __c_mark *w = calloc(1, sizeof *w);
  if (!w) {
    return __c_path_error(ENOMEM);
  }
  w->file = file;
  w->mask = mask;
  w->wd = ++q->next_wd;
  w->next = q->marks;
  q->marks = w;
  return w->wd;
}

static inline int inotify_rm_watch(int fd, uint32_t wd) {
  struct __c_notifications *q = __c_notify_queue(fd);
  if (!q) {
    return -1;
  }
  struct __c_mark **at = &q->marks;
  while (*at && (unsigned)(*at)->wd != wd) {
    at = &(*at)->next;
  }
  if (!*at) {
    return __c_path_error(EINVAL);
  }
  __c_notify_drop(q, at);
  return 0;
}
#endif
