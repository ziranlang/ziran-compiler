#ifndef __ziran_stdatomic
#define __ziran_stdatomic

#include <stddef.h>
#include <stdint.h>

typedef enum {
  memory_order_relaxed = __ATOMIC_RELAXED,
  memory_order_consume = __ATOMIC_CONSUME,
  memory_order_acquire = __ATOMIC_ACQUIRE,
  memory_order_release = __ATOMIC_RELEASE,
  memory_order_acq_rel = __ATOMIC_ACQ_REL,
  memory_order_seq_cst = __ATOMIC_SEQ_CST
} memory_order;

typedef _Atomic(_Bool) atomic_bool;
typedef _Atomic(char) atomic_char;
typedef _Atomic(signed char) atomic_schar;
typedef _Atomic(unsigned char) atomic_uchar;
typedef _Atomic(short) atomic_short;
typedef _Atomic(unsigned short) atomic_ushort;
typedef _Atomic(int) atomic_int;
typedef _Atomic(unsigned int) atomic_uint;
typedef _Atomic(long) atomic_long;
typedef _Atomic(unsigned long) atomic_ulong;
typedef _Atomic(long long) atomic_llong;
typedef _Atomic(unsigned long long) atomic_ullong;
typedef _Atomic(intptr_t) atomic_intptr_t;
typedef _Atomic(uintptr_t) atomic_uintptr_t;
typedef _Atomic(size_t) atomic_size_t;
typedef _Atomic(ptrdiff_t) atomic_ptrdiff_t;
typedef _Atomic(intmax_t) atomic_intmax_t;
typedef _Atomic(uintmax_t) atomic_uintmax_t;

typedef struct {
  _Atomic(_Bool) __val;
} atomic_flag;

#define ATOMIC_FLAG_INIT {0}
#define ATOMIC_VAR_INIT(value) (value)
#define ATOMIC_BOOL_LOCK_FREE 2
#define ATOMIC_CHAR_LOCK_FREE 2
#define ATOMIC_SHORT_LOCK_FREE 2
#define ATOMIC_INT_LOCK_FREE 2
#define ATOMIC_LONG_LOCK_FREE 2
#define ATOMIC_LLONG_LOCK_FREE 2
#define ATOMIC_POINTER_LOCK_FREE 2
#define atomic_is_lock_free(object) (sizeof *(object) <= 8)
#define atomic_init(object, value)                                                     \
  atomic_store_explicit(object, value, __ATOMIC_RELAXED)
#define atomic_thread_fence(order) __atomic_thread_fence(order)
#define atomic_signal_fence(order) __atomic_signal_fence(order)

#define atomic_load_explicit(object, order) __atomic_load_n(object, order)
#define atomic_store_explicit(object, value, order)                                    \
  __atomic_store_n(object, value, order)
#define atomic_exchange_explicit(object, value, order)                                 \
  __atomic_exchange_n(object, value, order)
#define atomic_compare_exchange_strong_explicit(object, expected, value, yes, no)      \
  __atomic_compare_exchange_n(object, expected, value, 0, yes, no)
#define atomic_compare_exchange_weak_explicit(object, expected, value, yes, no)        \
  __atomic_compare_exchange_n(object, expected, value, 1, yes, no)
#define atomic_fetch_add_explicit(object, value, order)                                \
  __atomic_fetch_add(object, value, order)
#define atomic_fetch_sub_explicit(object, value, order)                                \
  __atomic_fetch_sub(object, value, order)
#define atomic_fetch_and_explicit(object, value, order)                                \
  __atomic_fetch_and(object, value, order)
#define atomic_fetch_or_explicit(object, value, order)                                 \
  __atomic_fetch_or(object, value, order)
#define atomic_fetch_xor_explicit(object, value, order)                                \
  __atomic_fetch_xor(object, value, order)

#define atomic_load(object) atomic_load_explicit(object, __ATOMIC_SEQ_CST)
#define atomic_store(object, value)                                                    \
  atomic_store_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_exchange(object, value)                                                 \
  atomic_exchange_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_compare_exchange_strong(object, expected, value)                        \
  atomic_compare_exchange_strong_explicit(object, expected, value, __ATOMIC_SEQ_CST,   \
                                          __ATOMIC_SEQ_CST)
#define atomic_compare_exchange_weak(object, expected, value)                          \
  atomic_compare_exchange_weak_explicit(object, expected, value, __ATOMIC_SEQ_CST,     \
                                        __ATOMIC_SEQ_CST)
#define atomic_fetch_add(object, value)                                                \
  atomic_fetch_add_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_fetch_sub(object, value)                                                \
  atomic_fetch_sub_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_fetch_and(object, value)                                                \
  atomic_fetch_and_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_fetch_or(object, value)                                                 \
  atomic_fetch_or_explicit(object, value, __ATOMIC_SEQ_CST)
#define atomic_fetch_xor(object, value)                                                \
  atomic_fetch_xor_explicit(object, value, __ATOMIC_SEQ_CST)

#define atomic_flag_test_and_set_explicit(flag, order)                                 \
  atomic_exchange_explicit(&(flag)->__val, 1, order)
#define atomic_flag_test_and_set(flag)                                                 \
  atomic_flag_test_and_set_explicit(flag, __ATOMIC_SEQ_CST)
#define atomic_flag_clear_explicit(flag, order)                                        \
  atomic_store_explicit(&(flag)->__val, 0, order)
#define atomic_flag_clear(flag) atomic_flag_clear_explicit(flag, __ATOMIC_SEQ_CST)

#endif
