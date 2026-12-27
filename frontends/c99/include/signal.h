#ifndef ZIRAN_SIGNAL_H
#define ZIRAN_SIGNAL_H
/* Synchronous C signal delivery within a ZX image. Host process signals
 * remain the responsibility of the embedding application. */
typedef int sig_atomic_t;
typedef void (*__c_handler)(int);
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGSTKFLT 16
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXCPU 24
#define SIGXFSZ 25
#define SIGVTALRM 26
#define SIGPROF 27
#define SIGWINCH 28
#define SIGIO 29
#define SIGPWR 30
#define SIGSYS 31

static inline void __c_ignore(int number) {
  (void)number;
}

static inline void __c_signal_error(int number) {
  (void)number;
}

#define SIG_IGN __c_ignore
#define SIG_ERR __c_signal_error
#define SIG_DFL ((__c_handler)0)
#include <__signal_mask.h>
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
