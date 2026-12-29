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

#include <__host_info.h>
#include <__identity.h>
#include <__timespec.h>

static inline int __c_scheduler(int kind, pid_t pid, size_t size, zx_value *data) {
  *data = zxv_call3(zxv_native("host.scheduler"), zxv_number(kind), zxv_number(pid),
                    zxv_number(size));
  return __c_info_status(*data);
}

static inline int sched_getscheduler(pid_t pid) {
  zx_value data;
  if (__c_scheduler(0, pid, 0, &data) < 0) {
    return -1;
  }
  return (int)__c_info_field(data, 1);
}

static inline int sched_getparam(pid_t pid, struct sched_param *param) {
  if (!param) {
    errno = EINVAL;
    return -1;
  }
  zx_value data;
  if (__c_scheduler(1, pid, 0, &data) < 0) {
    return -1;
  }
  param->sched_priority = (int)__c_info_field(data, 1);
  return 0;
}

static inline int sched_setparam(pid_t pid, const struct sched_param *param) {
  if (!param) {
    errno = EINVAL;
    return -1;
  }
  return __c_info_status(zxv_call3(zxv_native("host.scheduler"), zxv_number(8),
                                   zxv_number(pid), zxv_number(param->sched_priority)));
}

static inline int sched_setscheduler(pid_t pid, int policy,
                                     const struct sched_param *param) {
  if (!param) {
    errno = EINVAL;
    return -1;
  }
  zx_value args[4] = {zxv_number(9), zxv_number(pid), zxv_number(param->sched_priority),
                      zxv_number(policy)};
  return __c_info_status(
      zxv_call(zxv_native("host.scheduler"), zxv_array_from(args, 4)));
}

static inline int sched_rr_get_interval(pid_t pid, struct timespec *interval) {
  zx_value data;
  if (__c_scheduler(2, pid, 0, &data) < 0) {
    return -1;
  }
  if (!interval) {
    errno = EFAULT;
    return -1;
  }
  interval->tv_sec = (time_t)__c_info_field(data, 1);
  interval->tv_nsec = (long)__c_info_field(data, 2);
  return 0;
}

#include <__clock_wait.h>

static inline int sched_yield(void) {
  if (__ztask_live) {
    ztask_park(NULL, 0, NULL);
  }
  zx_value data;
  return __c_scheduler(5, 0, 0, &data);
}

#ifdef _GNU_SOURCE
#include <stdlib.h>
#include <string.h>

#define CPU_SETSIZE 1024

typedef struct {
  unsigned char bits[CPU_SETSIZE / 8];
} cpu_set_t;

/* Linux ignores the legacy cache pointer. Read both values together so
 * a migration between two host calls cannot mix different processors. */
static inline int __getcpu(unsigned *cpu, unsigned *node, void *cache) {
  (void)cache;
  zx_value data;
  if (__c_scheduler(11, 0, 0, &data) < 0) {
    return -1;
  }
  if (cpu) {
    *cpu = (unsigned)__c_info_field(data, 1);
  }
  if (node) {
    *node = (unsigned)__c_info_field(data, 2);
  }
  return 0;
}

static inline int sched_getcpu(void) {
  zx_value data;
  if (__c_scheduler(3, 0, 0, &data) < 0) {
    return -1;
  }
  return (int)__c_info_field(data, 1);
}

/* The kernel returns the number of bytes it wrote. Only the public
 * wrapper clears the rest of the caller's mask. */
static inline int __sched_getaffinity(pid_t pid, size_t size, cpu_set_t *set) {
  zx_value data;
  if (__c_scheduler(4, pid, size, &data) < 0) {
    return -1;
  }
  if (!set) {
    errno = EFAULT;
    return -1;
  }
  zx_value mask = zxv_get(data, zxv_number(1));
  unsigned char *bytes = (unsigned char *)set;
  size_t count = (size_t)zxv_length(mask);
  for (size_t i = 0; i < count; i++) {
    bytes[i] = (unsigned char)zxv_char_code(mask, i);
  }
  return (int)count;
}

static inline int sched_getaffinity(pid_t pid, size_t size, cpu_set_t *set) {
  int count = __sched_getaffinity(pid, size, set);
  if (count < 0) {
    return -1;
  }
  unsigned char *bytes = (unsigned char *)set;
  for (size_t i = (size_t)count; i < size; i++) {
    bytes[i] = 0;
  }
  return 0;
}

static inline int sched_setaffinity(pid_t pid, size_t size, const cpu_set_t *set) {
  if (!size || !set) {
    errno = size ? EFAULT : EINVAL;
    return -1;
  }
  return __c_info_status(zxv_call3(zxv_native("host.scheduler"), zxv_number(10),
                                   zxv_number(pid), zxv_bytes_from(set, size)));
}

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
#define CPU_EQUAL_S(n, a, b) (memcmp((a), (b), (n)) == 0)
#define CPU_ZERO(set) CPU_ZERO_S(sizeof(cpu_set_t), set)
#define CPU_SET(cpu, set) CPU_SET_S(cpu, sizeof(cpu_set_t), set)
#define CPU_CLR(cpu, set) CPU_CLR_S(cpu, sizeof(cpu_set_t), set)
#define CPU_ISSET(cpu, set) CPU_ISSET_S(cpu, sizeof(cpu_set_t), set)
#define CPU_COUNT(set) CPU_COUNT_S(sizeof(cpu_set_t), set)
#define CPU_EQUAL(a, b) CPU_EQUAL_S(sizeof(cpu_set_t), a, b)
#endif
#endif
