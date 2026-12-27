#ifndef ZIRAN_SIGNAL_NAMES_H
#define ZIRAN_SIGNAL_NAMES_H

/* Linux signal numbers and Bionic's application-visible real-time range.
 * These tables describe signal numbers, independent of delivery. */
#define _NSIG 65
#define NSIG _NSIG
static const char *const sys_signame[_NSIG] = {
    0,        "HUP",  "INT",    "QUIT", "ILL",   "TRAP", "ABRT", "BUS",
    "FPE",    "KILL", "USR1",   "SEGV", "USR2",  "PIPE", "ALRM", "TERM",
    "STKFLT", "CHLD", "CONT",   "STOP", "TSTP",  "TTIN", "TTOU", "URG",
    "XCPU",   "XFSZ", "VTALRM", "PROF", "WINCH", "IO",   "PWR",  "SYS"};
static const char *const sys_siglist[_NSIG] = {0,
                                               "Hangup",
                                               "Interrupt",
                                               "Quit",
                                               "Illegal instruction",
                                               "Trap",
                                               "Aborted",
                                               "Bus error",
                                               "Floating point exception",
                                               "Killed",
                                               "User signal 1",
                                               "Segmentation fault",
                                               "User signal 2",
                                               "Broken pipe",
                                               "Alarm clock",
                                               "Terminated",
                                               "Stack fault",
                                               "Child exited",
                                               "Continue",
                                               "Stopped (signal)",
                                               "Stopped",
                                               "Stopped (tty input)",
                                               "Stopped (tty output)",
                                               "Urgent I/O condition",
                                               "CPU time limit exceeded",
                                               "File size limit exceeded",
                                               "Virtual timer expired",
                                               "Profiling timer expired",
                                               "Window size changed",
                                               "I/O possible",
                                               "Power failure",
                                               "Bad system call"};

static inline int __libc_current_sigrtmin(void) {
  return 42;
}

static inline int __libc_current_sigrtmax(void) {
  return _NSIG - 1;
}

#define SIGRTMIN (__libc_current_sigrtmin())
#define SIGRTMAX (__libc_current_sigrtmax())
#endif
