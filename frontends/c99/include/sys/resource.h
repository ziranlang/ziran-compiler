#ifndef ZIRAN_SYS_RESOURCE_H
#define ZIRAN_SYS_RESOURCE_H
#include <__id_types.h>
#include <__resources.h>
#include <__fd_limits.h>
#include <sys/time.h>

#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2
#define PRIO_MIN (-20)
#define PRIO_MAX 20

static inline int getpriority(int which, id_t who) {
  zx_value data;
  if (__c_resources(1, which, who, &data) < 0) {
    return -1;
  }
  return (int)__c_info_field(data, 1);
}

/* Linux encodes nice values from -20 through 19 as 40 through 1.
 * A nice value of -1 is valid, so check the provider status separately. */
static inline int __getpriority(int which, id_t who) {
  zx_value data;
  if (__c_resources(1, which, who, &data) < 0) {
    return -1;
  }
  return 20 - (int)__c_info_field(data, 1);
}

static inline int setpriority(int which, id_t who, int priority) {
  zx_value args[4] = {zxv_number(4), zxv_number(which), zxv_number(who),
                      zxv_number(priority)};
  return __c_info_status(
      zxv_call(zxv_native("host.resources"), zxv_array_from(args, 4)));
}

#define RLIMIT_CPU 0
#define RLIMIT_FSIZE 1
#define RLIMIT_DATA 2
#define RLIMIT_STACK 3
#define RLIMIT_CORE 4
#define RLIMIT_RSS 5
#define RLIMIT_NPROC 6
#define RLIMIT_NOFILE 7
#define RLIMIT_MEMLOCK 8
#define RLIMIT_AS 9
#define RLIMIT_LOCKS 10
#define RLIMIT_SIGPENDING 11
#define RLIMIT_MSGQUEUE 12
#define RLIMIT_NICE 13
#define RLIMIT_RTPRIO 14
#define RLIMIT_RTTIME 15
#define RLIM_NLIMITS 16
#define RLIM_INFINITY (~0UL)
#define RLIM64_INFINITY (~0ULL)
#define RLIM_SAVED_CUR RLIM_INFINITY
#define RLIM_SAVED_MAX RLIM_INFINITY

typedef unsigned long rlim_t;

struct rlimit {
  rlim_t rlim_cur, rlim_max;
};

struct rlimit64 {
  unsigned long long rlim_cur, rlim_max;
};

/* The provider sends each unsigned limit as two exact 32-bit words. */
static inline unsigned long long __c_limit_pair(zx_value data, int first) {
  unsigned long long low = (unsigned)__c_info_field(data, first);
  unsigned long long high = (unsigned)__c_info_field(data, first + 1);
  return (high << 32) | low;
}

static inline int getrlimit64(int resource, struct rlimit64 *limit) {
  zx_value data;
  if (resource == RLIMIT_NOFILE && __c_nofile.changed) {
    if (!limit) {
      errno = EFAULT;
      return -1;
    }
    limit->rlim_cur = __c_nofile.current;
    limit->rlim_max = __c_nofile.maximum;
    return 0;
  }
  if (__c_resources(0, resource, 0, &data) < 0) {
    return -1;
  }
  if (!limit) {
    errno = EFAULT;
    return -1;
  }
  limit->rlim_cur = __c_limit_pair(data, 1);
  limit->rlim_max = __c_limit_pair(data, 3);
  return 0;
}

static inline int getrlimit(int resource, struct rlimit *limit) {
  struct rlimit64 wide;
  if (getrlimit64(resource, &wide) < 0) {
    return -1;
  }
  if (!limit) {
    errno = EFAULT;
    return -1;
  }
  limit->rlim_cur = (rlim_t)wide.rlim_cur;
  limit->rlim_max = (rlim_t)wide.rlim_max;
  return 0;
}

#include <__prlimit.h>

#define RUSAGE_SELF 0
#define RUSAGE_CHILDREN (-1)
#define RUSAGE_THREAD 1

struct rusage {
  struct timeval ru_utime, ru_stime;
  long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt, ru_majflt, ru_nswap;
  long ru_inblock, ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw;
};

static inline void __c_usage_fields(zx_value data, struct rusage *usage) {
  usage->ru_utime.tv_sec = (long)__c_info_field(data, 1);
  usage->ru_utime.tv_usec = (long)__c_info_field(data, 2);
  usage->ru_stime.tv_sec = (long)__c_info_field(data, 3);
  usage->ru_stime.tv_usec = (long)__c_info_field(data, 4);
  usage->ru_maxrss = (long)__c_info_field(data, 5);
  usage->ru_ixrss = (long)__c_info_field(data, 6);
  usage->ru_idrss = (long)__c_info_field(data, 7);
  usage->ru_isrss = (long)__c_info_field(data, 8);
  usage->ru_minflt = (long)__c_info_field(data, 9);
  usage->ru_majflt = (long)__c_info_field(data, 10);
  usage->ru_nswap = (long)__c_info_field(data, 11);
  usage->ru_inblock = (long)__c_info_field(data, 12);
  usage->ru_oublock = (long)__c_info_field(data, 13);
  usage->ru_msgsnd = (long)__c_info_field(data, 14);
  usage->ru_msgrcv = (long)__c_info_field(data, 15);
  usage->ru_nsignals = (long)__c_info_field(data, 16);
  usage->ru_nvcsw = (long)__c_info_field(data, 17);
  usage->ru_nivcsw = (long)__c_info_field(data, 18);
}

static inline int getrusage(int who, struct rusage *usage) {
  zx_value data;
  if (__c_resources(2, who, 0, &data) < 0) {
    return -1;
  }
  if (!usage) {
    errno = EFAULT;
    return -1;
  }
  __c_usage_fields(data, usage);
  return 0;
}
#endif
