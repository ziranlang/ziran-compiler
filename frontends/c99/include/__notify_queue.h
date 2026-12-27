#ifndef ZIRAN_C99_NOTIFY_QUEUE_H
#define ZIRAN_C99_NOTIFY_QUEUE_H

/* Open descriptions own queues. Watches hold weak inode references that are
 * removed at final inode disposal. Queued records own all their name bytes. */
struct __c_mark {
  __c_file *file;
  int wd;
  unsigned mask;
  struct __c_mark *next;
};

struct __c_notice_header {
  int wd;
  unsigned mask, cookie, len;
};

struct __c_notice {
  struct __c_notice *next;
  struct __c_notice_header event;
};

struct __c_notifications {
  struct __c_notifications *next;
  struct __c_endpoint *endpoint;
  struct __c_mark *marks;
  struct __c_notice *first, *last;
  struct __c_notice overflow;
  unsigned count;
  int next_wd;
};
struct __c_notifications *__c_notification_queues;

static inline void __c_notify_free(struct __c_notifications *q) {
  struct __c_notifications **at = &__c_notification_queues;
  while (*at != q) {
    at = &(*at)->next;
  }
  *at = q->next;
  if (!__c_notification_queues) {
    __c_observer_state.emit = NULL;
  }
  while (q->marks) {
    struct __c_mark *w = q->marks;
    q->marks = w->next;
    free(w);
  }
  while (q->first) {
    struct __c_notice *n = q->first;
    q->first = n->next;
    if (n != &q->overflow) {
      free(n);
    }
  }
  free(q);
}

static inline ssize_t __c_notify_read(struct __c_description *d, void *buffer,
                                      size_t size) {
  struct __c_notifications *q = d->endpoint->notifications;
  if (!q->first) {
    return __c_would_wait(d);
  }
  unsigned char *out = buffer;
  size_t used = 0;
  while (q->first) {
    struct __c_notice *n = q->first;
    size_t len = sizeof n->event + n->event.len;
    if (len > size - used) {
      break;
    }
    memcpy(out + used, &n->event, sizeof n->event);
    if (n->event.len) {
      memcpy(out + used + sizeof n->event, n + 1, n->event.len);
    }
    used += len;
    q->first = n->next;
    if (!q->first) {
      q->last = NULL;
    }
    q->count--;
    if (n != &q->overflow) {
      free(n);
    }
  }
  return used ? (ssize_t)used : __c_path_error(EINVAL);
}
#endif
