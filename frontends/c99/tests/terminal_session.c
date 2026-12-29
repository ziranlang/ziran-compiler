/* Run only in a disposable child via terminal_session.py. */
#define _GNU_SOURCE
#include <errno.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define CHECK(test)                                                                    \
  do {                                                                                 \
    if (!(test)) {                                                                     \
      printf("line %d errno %d\n", __LINE__, errno);                                   \
      return 1;                                                                        \
    }                                                                                  \
  } while (0)

int main(void) {
  int pair[2];
#ifdef TEST_XCODE
  CHECK(!xcode_pty_open(24, 80, pair));
  CHECK(!xcode_pty_resize(pair[0], 42, 90));
  CHECK(!xcode_pty_nonblocking(pair[0]) && xcode_pty_eof(pair[0]));
  CHECK(!xcode_inherit_fds(pair + 1, 1));
#else
  CHECK(!openpty(&pair[0], &pair[1], NULL, NULL, NULL));
#endif
  CHECK(pair[0] > 2 && pair[1] > 2);
  CHECK(dup2(pair[1], STDIN_FILENO) == 0 && !close(pair[1]));
  CHECK(ioctl(pair[1], TIOCSCTTY, 0) == -1 && errno == EBADF);
  int ends[2];
  CHECK(!pipe(ends));
  CHECK(ioctl(ends[0], TIOCSCTTY, 0) == -1 && errno == ENOTTY);
  CHECK(!close(ends[0]) && !close(ends[1]));
#ifdef TEST_XCODE
  CHECK(!xcode_pty_configure());
#else
  CHECK(setsid() == getpid());
#ifdef ZIRAN_C99_TERMINAL_H
  CHECK(ioctl(pair[0], TIOCSCTTY, 0) == -1 && errno == EPERM);
  CHECK(ioctl(0, TIOCSCTTY, 1) == -1 && errno == EPERM);
#endif
  CHECK(!ioctl(0, TIOCSCTTY, 0));
#endif
  CHECK(getsid(0) == getpid() && tcgetsid(0) == getpid());
  CHECK(tcgetpgrp(0) == getpid() && getpgrp() == getpid());
  CHECK(setsid() == -1 && errno == EPERM);
  CHECK(signal(SIGHUP, SIG_IGN) != SIG_ERR);
  puts("private PTY session OK");
  return 0;
}
