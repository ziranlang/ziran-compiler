#ifndef ZIRAN_SIGNAL_H
#define ZIRAN_SIGNAL_H
#include <__signal_core.h>
#include <__signal_wait.h>

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE)
#include <__signal_names.h>

#include <stdio.h>

static inline void psignal(int number, const char *message) {
  if (message && *message) {
    fputs(message, stderr);
    fputs(": ", stderr);
  }
  fputs(strsignal(number), stderr);
  fputc('\n', stderr);
}

static inline void psiginfo(const siginfo_t *info, const char *message) {
  psignal(info->si_signo, message);
}
#endif
#endif
