#ifndef ZIRAN_SIGNAL_QUEUE_H
#define ZIRAN_SIGNAL_QUEUE_H
#include <__sigval.h>
#include <stddef.h>
void *__c_malloc(size_t);
void __c_free(void *);

#define SI_USER 0
#define SI_KERNEL 128
long long (*__c_poll_intervals)(void);
#define SI_QUEUE (-1)
#define SI_TKILL (-6)

/* Keep process and thread queues separate. A blocked standard signal keeps
 * the first payload in each queue. Real-time values remain in FIFO order. */
struct __c_sigrecord {
  int code;
  union sigval value;
  struct __c_sigrecord *next;
};

struct __c_sigqueue {
  struct __c_sigrecord *first, *last;
};
struct __c_sigqueue __c_sigqueues[2][65];

static inline int __c_enqueue(int number, int thread, int code, union sigval value) {
  struct __c_sigqueue *q = &__c_sigqueues[thread][number];
  if (number < 42 && q->first) {
    return 0;
  }
  struct __c_sigrecord *r = __c_malloc(sizeof *r);
  if (!r) {
    errno = EAGAIN;
    return -1;
  }
  r->code = code;
  r->value = value;
  r->next = NULL;
  if (q->last) {
    q->last->next = r;
  } else {
    q->first = r;
  }
  q->last = r;
  ++__c_signals[number].pending;
  ++__c_signal_generation;
  return sigaddset(&__c_pending, number);
}

static inline void __c_dequeue(int number, struct __c_sigrecord *out) {
  struct __c_sigqueue *q = &__c_sigqueues[1][number];
  if (!q->first) {
    q = &__c_sigqueues[0][number];
  }
  struct __c_sigrecord *r = q->first;
  q->first = r->next;
  if (!q->first) {
    q->last = NULL;
  }
  if (out) {
    out->code = r->code;
    out->value = r->value;
  }
  __c_free(r);
  if (!--__c_signals[number].pending) {
    sigdelset(&__c_pending, number);
  }
}

static inline int __c_next_signal(const sigset_t *mask) {
  for (int thread = 1; thread >= 0; thread--) {
    for (int i = 1; i <= 64; i++) {
      if (__c_sigqueues[thread][i].first && sigismember(mask, i)) {
        return i;
      }
    }
  }
  return 0;
}
#endif
