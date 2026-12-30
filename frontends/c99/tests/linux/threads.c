/* Atomic operations and thread-local data with real threads. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

static atomic_int total;
static _Atomic(uint64_t) mask;
static atomic_uchar tiny;
static atomic_flag held = ATOMIC_FLAG_INIT;
static _Atomic(void *) shared;
static long plain;
static _Thread_local int own = 1;

static void *work(void *argument) {
  int number = (int)(intptr_t)argument;
  for (int i = 0; i < 20000; i++) {
    atomic_fetch_add(&total, 1);
    atomic_fetch_xor_explicit(&mask, 1ull << (number + 40), memory_order_relaxed);
    int old = atomic_load(&total);
    while (!atomic_compare_exchange_weak(&total, &old, old + 2)) {
      __builtin_ia32_pause();
    }
    while (atomic_flag_test_and_set(&held)) {
    }
    plain++;
    atomic_flag_clear(&held);
    __atomic_fetch_add(&tiny, 1, __ATOMIC_RELAXED);
    own++;
  }
  atomic_fetch_or(&mask, 1u << number);
  return (void *)(intptr_t)own;
}

int main(void) {
  pthread_t threads[4];
  long all = 0;
  for (int i = 0; i < 4; i++) {
    pthread_create(&threads[i], NULL, work, (void *)(intptr_t)i);
  }
  for (int i = 0; i < 4; i++) {
    void *result;
    pthread_join(threads[i], &result);
    all += (intptr_t)result;
  }
  printf("%d %llx %d %ld %ld %d\n", atomic_load(&total), (unsigned long long)mask,
         atomic_load(&tiny), plain, all, own);
  uint64_t a = atomic_exchange(&mask, 5), b = atomic_fetch_sub(&mask, 1);
  uint64_t c = atomic_fetch_and(&mask, 6);
  printf("%llu %llu %llu %llu\n", (unsigned long long)a, (unsigned long long)b,
         (unsigned long long)c, (unsigned long long)atomic_load(&mask));
  void *found = shared;
  shared = &all;
  printf("%d %d\n", found == NULL, atomic_load(&shared) == &all);
  uint64_t expected = 3;
  int done = atomic_compare_exchange_strong(&mask, &expected, 9);
  printf("%d %llu %llu\n", done, (unsigned long long)expected,
         (unsigned long long)mask);
  atomic_thread_fence(memory_order_seq_cst);
  atomic_signal_fence(memory_order_acquire);
  atomic_store_explicit(&total, 12, memory_order_release);
  printf("%d\n", atomic_load_explicit(&total, memory_order_acquire));
  return 0;
}
