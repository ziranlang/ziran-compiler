#ifndef ZIRAN_UNISTD_H
#define ZIRAN_UNISTD_H
#include <__ssize.h>
#include <__environ.h>
#include <__identity.h>
#include <__clock_wait.h>

#include <__sysconf.h>
#include <__intervals.h>
#include <sys/utsname.h>

#include <__resources.h>

static inline int nice(int increment) {
  zx_value data;
  if (__c_resources(5, increment, 0, &data) < 0) {
    return -1;
  }
  return (int)__c_info_field(data, 1);
}

static inline int __c_system_name(char *buffer, size_t capacity, int domain) {
  struct utsname names;
  if (uname(&names) < 0) {
    return -1;
  }
  const char *name = domain ? names.domainname : names.nodename;
  size_t length = 0;
  while (name[length]) {
    length++;
  }
  if (length >= capacity) {
    errno = domain ? EINVAL : ENAMETOOLONG;
    return -1;
  }
  for (size_t i = 0; i <= length; i++) {
    buffer[i] = name[i];
  }
  if (domain) {
    for (size_t i = length + 1; i < capacity; i++) {
      buffer[i] = 0;
    }
  }
  return 0;
}

static inline int gethostname(char *buffer, size_t capacity) {
  return __c_system_name(buffer, capacity, 0);
}

static inline int getdomainname(char *buffer, size_t capacity) {
  return __c_system_name(buffer, capacity, 1);
}

typedef unsigned useconds_t;

/* Only a caught signal interrupts pause, even with SA_RESTART. The image
 * can wait for a real-time alarm without changing the host's signal mask. */
static inline int pause(void) {
  unsigned long before = __c_signal_handled;
  for (;;) {
    __c_signal_flush();
    long long left = __c_interval_poll();
    if (__c_signal_handled != before) {
      errno = EINTR;
      return -1;
    }
    if (!left || sigismember(&__c_blocked, SIGALRM) || __c_signals[SIGALRM].ignored ||
        !__c_signals[SIGALRM].action.sa_handler) {
      errno = ENOTSUP;
      return -1;
    }
    struct timespec delay = {(time_t)(left / 1000000LL),
                             (long)(left % 1000000LL) * 1000};
    if (nanosleep(&delay, NULL) < 0 && errno != EINTR) {
      return -1;
    }
  }
}

static inline int usleep(useconds_t micros) {
  struct timespec delay = {micros / 1000000U, (micros % 1000000U) * 1000U};
  return nanosleep(&delay, NULL);
}

static inline unsigned sleep(unsigned seconds) {
  struct timespec delay = {seconds, 0}, remaining = delay;
  if (nanosleep(&delay, &remaining) == 0) {
    return 0;
  }
  return (unsigned)remaining.tv_sec + (remaining.tv_nsec != 0);
}

#include <fcntl.h>
#include <__file_owner.h>
#include <__pathconf.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#ifdef _GNU_SOURCE
#include <getopt.h>
#endif

static inline int pipe2(int result[2], int flags) {
  if (flags & ~(O_NONBLOCK | O_CLOEXEC)) {
    return __c_path_error(EINVAL);
  }
  int r = __c_endpoint_new(__C_PIPE, flags | O_RDONLY);
  if (r < 0) {
    return -1;
  }
  struct __c_endpoint *e = __c_slots[r].description->endpoint;
  e->reader = 1;
  e->bytes = malloc(__C_PIPE_SIZE);
  if (!e->bytes) {
    __c_close_fd(r);
    return __c_path_error(ENOMEM);
  }
  int w = __c_endpoint_fd(e, flags | O_WRONLY);
  if (w < 0) {
    __c_close_fd(r);
    return -1;
  }
  e->writer = 1;
  result[0] = r;
  result[1] = w;
  return 0;
}

static inline int pipe(int result[2]) {
  return pipe2(result, 0);
}

static inline void _exit(int status) {
  _Exit(status);
}

static inline void swab(const void *src, void *dst, ssize_t n) {
  const unsigned char *s = src;
  unsigned char *d = dst;
  while (n >= 2) {
    unsigned char first = s[0];
    d[0] = s[1];
    d[1] = first;
    s += 2;
    d += 2;
    n -= 2;
  }
}

#include <__login.h>
#endif
