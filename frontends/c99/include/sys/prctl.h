#ifndef ZIRAN_SYS_PRCTL_H
#define ZIRAN_SYS_PRCTL_H

#include <__identity.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>

#define PR_SET_PDEATHSIG 1
#define PR_GET_PDEATHSIG 2
#define PR_GET_DUMPABLE 3
#define PR_SET_DUMPABLE 4
#define PR_SET_NAME 15
#define PR_GET_NAME 16

static inline int prctl(int op, ...) {
  if (op == PR_GET_DUMPABLE) {
    return (int)__c_identity_field(10, 0, 1);
  }
  va_list args;
  va_start(args, op);
  if (op == PR_GET_PDEATHSIG) {
    int *out = va_arg(args, int *);
    va_end(args);
    if (!out) {
      errno = EFAULT;
      return -1;
    }
    int value = (int)__c_identity_field(8, 0, 1);
    if (value < 0) {
      return -1;
    }
    *out = value;
    return 0;
  }
  if (op == PR_SET_PDEATHSIG) {
    int sig = va_arg(args, int);
    va_end(args);
    return (int)__c_identity_field(7, sig, 1);
  }
  if (op == PR_SET_DUMPABLE) {
    unsigned long flag = va_arg(args, unsigned long);
    va_end(args);
    if (flag > 1) {
      errno = EINVAL;
      return -1;
    }
    return (int)__c_identity_field(9, (int)flag, 1);
  }
  if (op != PR_GET_NAME && op != PR_SET_NAME) {
    va_end(args);
    errno = EINVAL;
    return -1;
  }
  /* PR_SET_NAME truncates to 15 bytes, even inside a UTF-8 sequence. */
  char *name = va_arg(args, char *);
  va_end(args);
  if (!name) {
    errno = EFAULT;
    return -1;
  }
  int error;
  if (op == PR_GET_NAME) {
    error = pthread_getname_np(pthread_self(), name, 16);
  } else {
    char buffer[16];
    int i = 0;
    while (i < 15 && name[i]) {
      buffer[i] = name[i];
      i++;
    }
    buffer[i] = 0;
    error = pthread_setname_np(pthread_self(), buffer);
  }
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}
#endif
