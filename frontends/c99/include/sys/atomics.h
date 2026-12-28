#ifndef ZIRAN_C99_SYS_ATOMICS_H
#define ZIRAN_C99_SYS_ATOMICS_H

/* Legacy Bionic ARM ABI. The comparison returns zero on success. The other
 * operations return the previous word, including at the signed boundaries. */
static inline int __atomic_cmpxchg(int expected, int desired, volatile int *word) {
  return !__atomic_compare_exchange_n(word, &expected, desired, 0, __ATOMIC_SEQ_CST,
                                      __ATOMIC_SEQ_CST);
}

static inline int __atomic_swap(int desired, volatile int *word) {
  return __atomic_exchange_n(word, desired, __ATOMIC_SEQ_CST);
}

static inline int __atomic_inc(volatile int *word) {
  return __atomic_fetch_add(word, 1, __ATOMIC_SEQ_CST);
}

static inline int __atomic_dec(volatile int *word) {
  return __atomic_fetch_sub(word, 1, __ATOMIC_SEQ_CST);
}

#endif
