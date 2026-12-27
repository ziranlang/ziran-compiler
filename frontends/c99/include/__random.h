#ifndef ZIRAN_C99_LIBC_RANDOM_H
#define ZIRAN_C99_LIBC_RANDOM_H
#include <stddef.h>

#define RAND_MAX 2147483647

/* Bionic rand and random share one sequence. The first word in a saved
 * buffer holds its generator type and rear index. The other words hold
 * the actual sequence, so the caller can resume a suspended state. */
struct __c_random_state {
  char initial[128];
  char *buffer;
  unsigned type, degree, rear;
};
struct __c_random_state __c_random;

static inline unsigned __c_rand_next(unsigned *seed) {
  *seed = *seed * 1103515245U + 12345U;
  return *seed & RAND_MAX;
}

/* Caller-owned state can start at any byte offset. */
void *memcpy(void *, const void *, size_t);

static inline unsigned __c_random_load(const char *buffer, unsigned index) {
  unsigned value;
  memcpy(&value, buffer + index * sizeof value, sizeof value);
  return value;
}

static inline void __c_random_store(unsigned index, unsigned value) {
  memcpy(__c_random.buffer + index * sizeof value, &value, sizeof value);
}

static inline int __c_random_draw(void) {
  unsigned rear = __c_random_load(__c_random.buffer, __c_random.rear + 1);
  if (!__c_random.type) {
    unsigned value = __c_rand_next(&rear);
    __c_random_store(1, value);
    return (int)value;
  }
  unsigned lag = __c_random.type == 1 || __c_random.type == 3 ? 3 : 1;
  unsigned front = (__c_random.rear + lag) % __c_random.degree;
  unsigned sum = rear + __c_random_load(__c_random.buffer, front + 1);
  __c_random_store(front + 1, sum);
  __c_random.rear = (__c_random.rear + 1) % __c_random.degree;
  return (int)(sum >> 1);
}

static inline void __c_random_use(char *buffer, unsigned type, unsigned rear) {
  __c_random.buffer = buffer;
  __c_random.type = type;
  __c_random.degree = type ? (4U << type) - 1 : 1;
  __c_random.rear = rear;
}

static inline void srand(unsigned seed) {
  if (!__c_random.buffer) {
    __c_random_use(__c_random.initial, 3, 0);
  }
  __c_random.rear = 0;
  __c_random_store(1, seed);
  if (!__c_random.type) {
    return;
  }
  /* Schrage's form of the Park-Miller recurrence keeps intermediate
   * products in range. A zero residue maps to the modulus on Android. */
  int value = (int)seed;
  for (unsigned i = 1; i < __c_random.degree; ++i) {
    value = (value % 127773) * 16807 - (value / 127773) * 2836;
    if (value <= 0) {
      value += RAND_MAX;
    }
    __c_random_store(i + 1, (unsigned)value);
  }
  for (unsigned i = 0; i < 10 * __c_random.degree; ++i) {
    __c_random_draw();
  }
}

static inline int rand(void) {
  if (!__c_random.buffer) {
    srand(1);
  }
  return __c_random_draw();
}

#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE) || defined(_XOPEN_SOURCE)
static inline void srandom(unsigned seed) {
  srand(seed);
}

static inline long random(void) {
  return rand();
}

static inline char *__c_random_save(void) {
  if (!__c_random.buffer) {
    srand(1);
  }
  __c_random_store(0, __c_random.type + 5 * __c_random.rear);
  return __c_random.buffer;
}

static inline char *initstate(unsigned seed, char *state, size_t size) {
  if (size < 8) {
    return NULL;
  }
  char *prior = __c_random_save();
  unsigned type = size < 32 ? 0 : size < 64 ? 1 : size < 128 ? 2 : size < 256 ? 3 : 4;
  __c_random_use(state, type, 0);
  __c_random_store(0, type);
  srand(seed);
  return prior;
}

static inline char *setstate(char *state) {
  unsigned saved = __c_random_load(state, 0);
  unsigned type = saved % 5;
  unsigned rear = saved / 5;
  unsigned degree = type ? (4U << type) - 1 : 1;
  if (rear >= degree) {
    return NULL;
  }
  char *prior = __c_random_save();
  __c_random_use(state, type, rear);
  return prior;
}
#endif
#endif
