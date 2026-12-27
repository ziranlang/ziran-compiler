#ifndef ZIRAN_SCHED_H
#define ZIRAN_SCHED_H

#define SCHED_OTHER 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_IDLE 5
#define SCHED_DEADLINE 6
#define SCHED_EXT 7
#define SCHED_RESET_ON_FORK 0x40000000

#include <errno.h>

static inline int __c_priority_limit(int policy, int realtime) {
  switch (policy) {
  case SCHED_FIFO:
  case SCHED_RR:
    return realtime;
  case SCHED_OTHER:
  case SCHED_BATCH:
  case SCHED_IDLE:
  case SCHED_DEADLINE:
  case SCHED_EXT:
    return 0;
  default:
    errno = EINVAL;
    return -1;
  }
}

static inline int sched_get_priority_min(int policy) {
  return __c_priority_limit(policy, 1);
}

static inline int sched_get_priority_max(int policy) {
  return __c_priority_limit(policy, 99);
}

struct sched_param {
  int sched_priority;
};

#ifdef _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#define CPU_SETSIZE 1024

typedef struct {
  unsigned char bits[CPU_SETSIZE / 8];
} cpu_set_t;

#define CPU_ALLOC_SIZE(n) ((((size_t)(n) + 63) / 64) * 8)

static inline cpu_set_t *__sched_cpualloc(size_t count) {
  if (count > (size_t)-1 - 63) {
    errno = ENOMEM;
    return NULL;
  }
  return calloc(1, CPU_ALLOC_SIZE(count));
}

static inline void __sched_cpufree(cpu_set_t *set) {
  free(set);
}

static inline int __sched_cpucount(size_t size, const cpu_set_t *set) {
  const unsigned char *bytes = (const unsigned char *)set;
  int total = 0;
  for (size_t i = 0; i < size; i++) {
    unsigned value = bytes[i];
    while (value) {
      value &= value - 1;
      total++;
    }
  }
  return total;
}

static inline void __c_cpu_set(size_t cpu, size_t size, cpu_set_t *set, int enabled) {
  if (cpu / 8 < size) {
    unsigned char *byte = (unsigned char *)set + cpu / 8;
    unsigned mask = 1U << (cpu % 8);
    *byte = enabled ? *byte | mask : *byte & ~mask;
  }
}

static inline int __c_cpu_isset(size_t cpu, size_t size, const cpu_set_t *set) {
  const unsigned char *bytes = (const unsigned char *)set;
  return cpu / 8 < size && (bytes[cpu / 8] & (1U << (cpu % 8))) != 0;
}

#define CPU_ALLOC(n) __sched_cpualloc(n)
#define CPU_FREE(set) __sched_cpufree(set)
#define CPU_ZERO_S(n, set) ((void)memset((set), 0, (n)))
#define CPU_SET_S(cpu, n, set) __c_cpu_set((cpu), (n), (set), 1)
#define CPU_CLR_S(cpu, n, set) __c_cpu_set((cpu), (n), (set), 0)
#define CPU_ISSET_S(cpu, n, set) __c_cpu_isset((cpu), (n), (set))
#define CPU_COUNT_S(n, set) __sched_cpucount((n), (set))
#define CPU_ZERO(set) CPU_ZERO_S(sizeof(cpu_set_t), set)
#define CPU_SET(cpu, set) CPU_SET_S(cpu, sizeof(cpu_set_t), set)
#define CPU_CLR(cpu, set) CPU_CLR_S(cpu, sizeof(cpu_set_t), set)
#define CPU_ISSET(cpu, set) CPU_ISSET_S(cpu, sizeof(cpu_set_t), set)
#define CPU_COUNT(set) CPU_COUNT_S(sizeof(cpu_set_t), set)
#endif
#endif
