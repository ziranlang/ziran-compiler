#ifndef ZIRAN_C99_ERR_H
#define ZIRAN_C99_ERR_H
#include <stdio.h>

static inline void __c_warn_message(const char *format, va_list args, int show_reason) {
  int saved = errno;
  const char *name = getprogname();
  if (name) {
    fputs(name, stderr);
  }
  fputs(": ", stderr);
  if (format) {
    vfprintf(stderr, format, args);
    if (show_reason) {
      fputs(": ", stderr);
    }
  }
  if (show_reason) {
    fputs(strerror(saved), stderr);
  }
  fputc('\n', stderr);
  errno = saved;
}

static inline void vwarn(const char *format, va_list args) {
  __c_warn_message(format, args, 1);
}

static inline void vwarnx(const char *format, va_list args) {
  __c_warn_message(format, args, 0);
}

static inline void warn(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vwarn(format, args);
  va_end(args);
}

static inline void warnx(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vwarnx(format, args);
  va_end(args);
}

static inline void verr(int status, const char *format, va_list args) {
  vwarn(format, args);
  exit(status);
}

static inline void verrx(int status, const char *format, va_list args) {
  vwarnx(format, args);
  exit(status);
}

static inline void err(int status, const char *format, ...) {
  va_list args;
  va_start(args, format);
  vwarn(format, args);
  va_end(args);
  exit(status);
}

static inline void errx(int status, const char *format, ...) {
  va_list args;
  va_start(args, format);
  vwarnx(format, args);
  va_end(args);
  exit(status);
}
#endif
