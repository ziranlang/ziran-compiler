#ifndef ZIRAN_C99_LIBC_TIMESPEC_H
#define ZIRAN_C99_LIBC_TIMESPEC_H
#include <__clock_type.h>

struct timespec {
  time_t tv_sec;
  long tv_nsec;
};

struct itimerspec {
  struct timespec it_interval, it_value;
};
#endif
