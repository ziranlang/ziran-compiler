#ifndef ZIRAN_C99_SYSCONF_H
#define ZIRAN_C99_SYSCONF_H
#include <limits.h>
#include <__fd_limits.h>
#include <sys/sysinfo.h>

/* Android selector numbers are independent of those of the host libc. */
#define _SC_ARG_MAX 0
#define _SC_BC_BASE_MAX 1
#define _SC_BC_DIM_MAX 2
#define _SC_BC_SCALE_MAX 3
#define _SC_BC_STRING_MAX 4
#define _SC_CHILD_MAX 5
#define _SC_CLK_TCK 6
#define _SC_COLL_WEIGHTS_MAX 7
#define _SC_EXPR_NEST_MAX 8
#define _SC_LINE_MAX 9
#define _SC_NGROUPS_MAX 10
#define _SC_OPEN_MAX 11
#define _SC_PASS_MAX 12
#define _SC_2_C_BIND 13
#define _SC_2_C_DEV 14
#define _SC_2_C_VERSION 15
#define _SC_2_CHAR_TERM 16
#define _SC_2_FORT_DEV 17
#define _SC_2_FORT_RUN 18
#define _SC_2_LOCALEDEF 19
#define _SC_2_SW_DEV 20
#define _SC_2_UPE 21
#define _SC_2_VERSION 22
#define _SC_JOB_CONTROL 23
#define _SC_SAVED_IDS 24
#define _SC_VERSION 25
#define _SC_RE_DUP_MAX 26
#define _SC_STREAM_MAX 27
#define _SC_TZNAME_MAX 28
#define _SC_XOPEN_CRYPT 29
#define _SC_XOPEN_ENH_I18N 30
#define _SC_XOPEN_SHM 31
#define _SC_XOPEN_VERSION 32
#define _SC_XOPEN_XCU_VERSION 33
#define _SC_XOPEN_REALTIME 34
#define _SC_XOPEN_REALTIME_THREADS 35
#define _SC_XOPEN_LEGACY 36
#define _SC_ATEXIT_MAX 37
#define _SC_IOV_MAX 38
#define _SC_UIO_MAXIOV _SC_IOV_MAX
#define _SC_PAGESIZE 39
#define _SC_PAGE_SIZE 40
#define _SC_XOPEN_UNIX 41
#define _SC_XBS5_ILP32_OFF32 42
#define _SC_XBS5_ILP32_OFFBIG 43
#define _SC_XBS5_LP64_OFF64 44
#define _SC_XBS5_LPBIG_OFFBIG 45
#define _SC_AIO_LISTIO_MAX 46
#define _SC_AIO_MAX 47
#define _SC_AIO_PRIO_DELTA_MAX 48
#define _SC_DELAYTIMER_MAX 49
#define _SC_MQ_OPEN_MAX 50
#define _SC_MQ_PRIO_MAX 51
#define _SC_RTSIG_MAX 52
#define _SC_SEM_NSEMS_MAX 53
#define _SC_SEM_VALUE_MAX 54
#define _SC_SIGQUEUE_MAX 55
#define _SC_TIMER_MAX 56
#define _SC_ASYNCHRONOUS_IO 57
#define _SC_FSYNC 58
#define _SC_MAPPED_FILES 59
#define _SC_MEMLOCK 60
#define _SC_MEMLOCK_RANGE 61
#define _SC_MEMORY_PROTECTION 62
#define _SC_MESSAGE_PASSING 63
#define _SC_PRIORITIZED_IO 64
#define _SC_PRIORITY_SCHEDULING 65
#define _SC_REALTIME_SIGNALS 66
#define _SC_SEMAPHORES 67
#define _SC_SHARED_MEMORY_OBJECTS 68
#define _SC_SYNCHRONIZED_IO 69
#define _SC_TIMERS 70
#define _SC_GETGR_R_SIZE_MAX 71
#define _SC_GETPW_R_SIZE_MAX 72
#define _SC_LOGIN_NAME_MAX 73
#define _SC_THREAD_DESTRUCTOR_ITERATIONS 74
#define _SC_THREAD_KEYS_MAX 75
#define _SC_THREAD_STACK_MIN 76
#define _SC_THREAD_THREADS_MAX 77
#define _SC_TTY_NAME_MAX 78
#define _SC_THREADS 79
#define _SC_THREAD_ATTR_STACKADDR 80
#define _SC_THREAD_ATTR_STACKSIZE 81
#define _SC_THREAD_PRIORITY_SCHEDULING 82
#define _SC_THREAD_PRIO_INHERIT 83
#define _SC_THREAD_PRIO_PROTECT 84
#define _SC_THREAD_SAFE_FUNCTIONS 85
#define _SC_NPROCESSORS_CONF 96
#define _SC_NPROCESSORS_ONLN 97
#define _SC_PHYS_PAGES 98
#define _SC_AVPHYS_PAGES 99
#define _SC_MONOTONIC_CLOCK 100
#define _SC_2_PBS 101
#define _SC_2_PBS_ACCOUNTING 102
#define _SC_2_PBS_CHECKPOINT 103
#define _SC_2_PBS_LOCATE 104
#define _SC_2_PBS_MESSAGE 105
#define _SC_2_PBS_TRACK 106
#define _SC_ADVISORY_INFO 107
#define _SC_BARRIERS 108
#define _SC_CLOCK_SELECTION 109
#define _SC_CPUTIME 110
#define _SC_HOST_NAME_MAX 111
#define _SC_IPV6 112
#define _SC_RAW_SOCKETS 113
#define _SC_READER_WRITER_LOCKS 114
#define _SC_REGEXP 115
#define _SC_SHELL 116
#define _SC_SPAWN 117
#define _SC_SPIN_LOCKS 118
#define _SC_SPORADIC_SERVER 119
#define _SC_SS_REPL_MAX 120
#define _SC_SYMLOOP_MAX 121
#define _SC_THREAD_CPUTIME 122
#define _SC_THREAD_PROCESS_SHARED 123
#define _SC_THREAD_ROBUST_PRIO_INHERIT 124
#define _SC_THREAD_ROBUST_PRIO_PROTECT 125
#define _SC_THREAD_SPORADIC_SERVER 126
#define _SC_TIMEOUTS 127
#define _SC_TRACE 128
#define _SC_TRACE_EVENT_FILTER 129
#define _SC_TRACE_EVENT_NAME_MAX 130
#define _SC_TRACE_INHERIT 131
#define _SC_TRACE_LOG 132
#define _SC_TRACE_NAME_MAX 133
#define _SC_TRACE_SYS_MAX 134
#define _SC_TRACE_USER_EVENT_MAX 135
#define _SC_TYPED_MEMORY_OBJECTS 136
#define _SC_V7_ILP32_OFF32 137
#define _SC_V7_ILP32_OFFBIG 138
#define _SC_V7_LP64_OFF64 139
#define _SC_V7_LPBIG_OFFBIG 140
#define _SC_XOPEN_STREAMS 141
#define _SC_XOPEN_UUCP 142
#define _SC_LEVEL1_ICACHE_SIZE 143
#define _SC_LEVEL1_ICACHE_ASSOC 144
#define _SC_LEVEL1_ICACHE_LINESIZE 145
#define _SC_LEVEL1_DCACHE_SIZE 146
#define _SC_LEVEL1_DCACHE_ASSOC 147
#define _SC_LEVEL1_DCACHE_LINESIZE 148
#define _SC_LEVEL2_CACHE_SIZE 149
#define _SC_LEVEL2_CACHE_ASSOC 150
#define _SC_LEVEL2_CACHE_LINESIZE 151
#define _SC_LEVEL3_CACHE_SIZE 152
#define _SC_LEVEL3_CACHE_ASSOC 153
#define _SC_LEVEL3_CACHE_LINESIZE 154
#define _SC_LEVEL4_CACHE_SIZE 155
#define _SC_LEVEL4_CACHE_ASSOC 156
#define _SC_LEVEL4_CACHE_LINESIZE 157
#define _SC_NSIG 158

/* Bionic discovers the complete CPU cache hierarchy on the first query.
 * Missing sysfs data sets errno on discovery only. Each image keeps its own
 * snapshot, shared by all translation units. */
int __c_cache_discovered;
long __c_cache_metrics[15];

static inline long __c_cache_query(int index) {
  if (!__c_cache_discovered) {
    zx_value data;
    if (__c_machine(3, 0, &data) < 0) {
      return -1;
    }
    int error = (int)__c_info_field(data, 1);
    if (error) {
      errno = error;
    }
    for (int i = 0; i < 15; i++) {
      __c_cache_metrics[i] = (long)__c_info_field(data, i + 2);
    }
    __c_cache_discovered = 1;
  }
  return __c_cache_metrics[index];
}

static inline int getpagesize(void) {
  return (int)__c_conf_value(0);
}

/* Ask the provider for live process, processor and memory limits. POSIX
 * feature levels describe the target C library, independent of the host. */
static inline long sysconf(int key) {
  if (key >= _SC_LEVEL1_ICACHE_SIZE && key <= _SC_LEVEL4_CACHE_LINESIZE) {
    return __c_cache_query(key - _SC_LEVEL1_ICACHE_SIZE);
  }
  switch (key) {
  case _SC_PAGE_SIZE:
  case _SC_PAGESIZE:
    return getpagesize();
  case _SC_CLK_TCK:
    return __c_conf_value(1);
  case _SC_NPROCESSORS_CONF:
    return get_nprocs_conf();
  case _SC_NPROCESSORS_ONLN:
    return get_nprocs();
  case _SC_ARG_MAX:
    return __c_conf_value(4);
  case _SC_CHILD_MAX:
    return __c_conf_value(5);
  case _SC_OPEN_MAX:
    return __c_nofile.changed ? (long)__c_nofile.current : __c_conf_value(6);
  case _SC_PHYS_PAGES:
    return get_phys_pages();
  case _SC_AVPHYS_PAGES:
    return get_avphys_pages();
  case _SC_ATEXIT_MAX:
    return LONG_MAX;
  case _SC_SEM_VALUE_MAX:
    return SEM_VALUE_MAX;
  case _SC_THREAD_KEYS_MAX:
    return PTHREAD_KEYS_MAX;
  case _SC_THREAD_DESTRUCTOR_ITERATIONS:
    return PTHREAD_DESTRUCTOR_ITERATIONS;
  case _SC_THREAD_STACK_MIN:
    return sizeof(long) == 8 ? 16384 : 8192;
  case _SC_V7_ILP32_OFF32:
    return sizeof(long) == 4 ? 1 : -1;
  case _SC_V7_LP64_OFF64:
  case _SC_V7_LPBIG_OFFBIG:
    return sizeof(long) == 8 ? 1 : -1;
  case _SC_BC_BASE_MAX:
  case _SC_BC_SCALE_MAX:
    return 99;
  case _SC_BC_DIM_MAX:
  case _SC_LINE_MAX:
    return 2048;
  case _SC_BC_STRING_MAX:
    return 1000;
  case _SC_COLL_WEIGHTS_MAX:
  case _SC_AIO_LISTIO_MAX:
    return 2;
  case _SC_EXPR_NEST_MAX:
  case _SC_DELAYTIMER_MAX:
  case _SC_MQ_PRIO_MAX:
  case _SC_RTSIG_MAX:
  case _SC_SIGQUEUE_MAX:
  case _SC_TIMER_MAX:
  case _SC_TTY_NAME_MAX:
    return 32;
  case _SC_NGROUPS_MAX:
    return 65536;
  case _SC_PASS_MAX:
    return 128;
  case _SC_RE_DUP_MAX:
  case _SC_HOST_NAME_MAX:
    return 255;
  case _SC_STREAM_MAX:
    return 20;
  case _SC_TZNAME_MAX:
    return 6;
  case _SC_XOPEN_VERSION:
    return 700;
  case _SC_IOV_MAX:
  case _SC_GETGR_R_SIZE_MAX:
  case _SC_GETPW_R_SIZE_MAX:
    return 1024;
  case _SC_AIO_PRIO_DELTA_MAX:
    return 0;
  case _SC_MQ_OPEN_MAX:
  case _SC_SYMLOOP_MAX:
    return 8;
  case _SC_SEM_NSEMS_MAX:
  case _SC_LOGIN_NAME_MAX:
    return 256;
  case _SC_NSIG:
    return 65;
  case _SC_SAVED_IDS:
  case _SC_XOPEN_ENH_I18N:
  case _SC_XOPEN_SHM:
  case _SC_XOPEN_REALTIME:
  case _SC_XOPEN_REALTIME_THREADS:
  case _SC_XOPEN_UNIX:
  case _SC_AIO_MAX:
  case _SC_REGEXP:
  case _SC_SHELL:
    return 1;
  case _SC_2_C_BIND:
  case _SC_2_CHAR_TERM:
  case _SC_2_VERSION:
  case _SC_JOB_CONTROL:
  case _SC_VERSION:
  case _SC_FSYNC:
  case _SC_MAPPED_FILES:
  case _SC_MEMLOCK:
  case _SC_MEMLOCK_RANGE:
  case _SC_MEMORY_PROTECTION:
  case _SC_PRIORITY_SCHEDULING:
  case _SC_REALTIME_SIGNALS:
  case _SC_SEMAPHORES:
  case _SC_SYNCHRONIZED_IO:
  case _SC_TIMERS:
  case _SC_THREADS:
  case _SC_THREAD_ATTR_STACKADDR:
  case _SC_THREAD_ATTR_STACKSIZE:
  case _SC_THREAD_PRIORITY_SCHEDULING:
  case _SC_THREAD_SAFE_FUNCTIONS:
  case _SC_MONOTONIC_CLOCK:
  case _SC_ADVISORY_INFO:
  case _SC_BARRIERS:
  case _SC_CLOCK_SELECTION:
  case _SC_CPUTIME:
  case _SC_IPV6:
  case _SC_RAW_SOCKETS:
  case _SC_READER_WRITER_LOCKS:
  case _SC_SPAWN:
  case _SC_SPIN_LOCKS:
  case _SC_THREAD_CPUTIME:
  case _SC_THREAD_PROCESS_SHARED:
  case _SC_TIMEOUTS:
    return 200809;
  case _SC_2_C_DEV:
  case _SC_2_FORT_DEV:
  case _SC_2_FORT_RUN:
  case _SC_2_LOCALEDEF:
  case _SC_2_SW_DEV:
  case _SC_2_UPE:
  case _SC_XOPEN_CRYPT:
  case _SC_XOPEN_LEGACY:
  case _SC_ASYNCHRONOUS_IO:
  case _SC_MESSAGE_PASSING:
  case _SC_PRIORITIZED_IO:
  case _SC_SHARED_MEMORY_OBJECTS:
  case _SC_THREAD_THREADS_MAX:
  case _SC_THREAD_PRIO_INHERIT:
  case _SC_THREAD_PRIO_PROTECT:
  case _SC_2_PBS:
  case _SC_2_PBS_ACCOUNTING:
  case _SC_2_PBS_CHECKPOINT:
  case _SC_2_PBS_LOCATE:
  case _SC_2_PBS_MESSAGE:
  case _SC_2_PBS_TRACK:
  case _SC_SPORADIC_SERVER:
  case _SC_SS_REPL_MAX:
  case _SC_THREAD_ROBUST_PRIO_INHERIT:
  case _SC_THREAD_ROBUST_PRIO_PROTECT:
  case _SC_THREAD_SPORADIC_SERVER:
  case _SC_TRACE:
  case _SC_TRACE_EVENT_FILTER:
  case _SC_TRACE_EVENT_NAME_MAX:
  case _SC_TRACE_INHERIT:
  case _SC_TRACE_LOG:
  case _SC_TRACE_NAME_MAX:
  case _SC_TRACE_SYS_MAX:
  case _SC_TRACE_USER_EVENT_MAX:
  case _SC_TYPED_MEMORY_OBJECTS:
  case _SC_V7_ILP32_OFFBIG:
  case _SC_XOPEN_STREAMS:
  case _SC_XOPEN_UUCP:
    return -1;
  default:
    errno = EINVAL;
    return -1;
  }
}
#endif
