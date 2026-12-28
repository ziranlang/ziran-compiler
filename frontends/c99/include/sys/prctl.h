#ifndef ZIRAN_SYS_PRCTL_H
#define ZIRAN_SYS_PRCTL_H

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>

#define PR_SET_NAME 15
#define PR_GET_NAME 16

/* Both interfaces name the calling host thread. Unlike pthread_setname_np,
 * PR_SET_NAME truncates the name to 15 bytes, even inside a UTF-8 sequence. */
static inline int prctl(int op, ...) {
  if (op != PR_GET_NAME && op != PR_SET_NAME) {
    errno = EINVAL;
    return -1;
  }
  va_list args;
  va_start(args, op);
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
