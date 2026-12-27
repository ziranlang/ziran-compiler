#ifndef ZIRAN_PTY_H
#define ZIRAN_PTY_H
#include <termios.h>

static inline int openpty(int *master, int *slave, char *name,
                          const struct termios *settings, const struct winsize *size) {
  int m = getpt();
  if (m < 0) {
    return -1;
  }
  int s = -1;
  if (!grantpt(m) && !unlockpt(m)) {
    s = __c_port_open(__c_port(m), O_RDWR | O_NOCTTY);
  }
  if (s < 0) {
    int error = errno;
    close(m);
    errno = error;
    return -1;
  }
  if (settings) {
    tcsetattr(s, TCSAFLUSH, settings);
  }
  if (size) {
    tcsetwinsize(s, size);
  }
  if (name) {
    strcpy(name, __c_port(m)->peer);
  }
  *master = m;
  *slave = s;
  return 0;
}
#endif
