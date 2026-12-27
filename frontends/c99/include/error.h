#ifndef ZIRAN_C99_ERROR_H
#define ZIRAN_C99_ERROR_H
#include <stdio.h>

unsigned int error_message_count;
int error_one_per_line;
void (*error_print_progname)(void);
const char *__c_last_error_file;
unsigned int __c_last_error_line;

static inline void __c_report_error(int code, const char *file, unsigned int line,
                                    const char *format, va_list args) {
  fflush(stdout);
  if (error_print_progname) {
    error_print_progname();
  } else {
    const char *name = getprogname();
    if (name) {
      fputs(name, stderr);
    }
    fputc(':', stderr);
  }
  if (file) {
    fprintf(stderr, "%s:%d:", file, (int)line);
  }
  fputc(' ', stderr);
  vfprintf(stderr, format, args);
  if (code) {
    fprintf(stderr, ": %s", strerror(code));
  }
  fputc('\n', stderr);
  error_message_count++;
}

static inline void error(int status, int code, const char *format, ...) {
  va_list args;
  va_start(args, format);
  __c_report_error(code, NULL, 0, format, args);
  va_end(args);
  if (status) {
    exit(status);
  }
}

static inline void error_at_line(int status, int code, const char *file,
                                 unsigned int line, const char *format, ...) {
  /* Only filtered calls participate in the remembered location. */
  if (error_one_per_line) {
    if (__c_last_error_file && line == __c_last_error_line &&
        !strcmp(file, __c_last_error_file)) {
      return;
    }
    __c_last_error_file = file;
    __c_last_error_line = line;
  }
  va_list args;
  va_start(args, format);
  __c_report_error(code, file, line, format, args);
  va_end(args);
  if (status) {
    exit(status);
  }
}
#endif
