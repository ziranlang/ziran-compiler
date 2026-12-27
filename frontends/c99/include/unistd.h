#ifndef ZIRAN_UNISTD_H
#define ZIRAN_UNISTD_H
#include <__ssize.h>
#include <fcntl.h>
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#ifdef _GNU_SOURCE
#include <getopt.h>
#endif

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
#endif
