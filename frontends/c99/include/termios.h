#ifndef ZIRAN_TERMIOS_H
#define ZIRAN_TERMIOS_H
#include <errno.h>

/* Linux kernel terminal layout, including the 19 Android control bytes. */
typedef unsigned int tcflag_t;
typedef unsigned int speed_t;
typedef unsigned char cc_t;
#define NCCS 19

struct termios {
  tcflag_t c_iflag, c_oflag, c_cflag, c_lflag;
  cc_t c_line, c_cc[NCCS];
};

#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VSWTC 7
#define VSTART 8
#define VSTOP 9
#define VSUSP 10
#define VEOL 11
#define VREPRINT 12
#define VDISCARD 13
#define VWERASE 14
#define VLNEXT 15
#define VEOL2 16

#define IGNBRK 1
#define BRKINT 2
#define IGNPAR 4
#define PARMRK 8
#define INPCK 16
#define ISTRIP 32
#define INLCR 64
#define IGNCR 128
#define ICRNL 256
#define IXON 1024
#define IXOFF 4096
#define OPOST 1
#define ONLCR 4
#define ISIG 1
#define ICANON 2
#define ECHO 8
#define ECHONL 64
#define IEXTEN 0x8000
#define CSIZE 48
#define CS5 0
#define CS6 16
#define CS7 32
#define CS8 48
#define CSTOPB 64
#define CREAD 128
#define PARENB 256
#define PARODD 512
#define CLOCAL 2048
#define CBAUD 0x100fU
#define B0 0
#define B50 1
#define B75 2
#define B110 3
#define B134 4
#define B150 5
#define B200 6
#define B300 7
#define B600 8
#define B1200 9
#define B1800 10
#define B2400 11
#define B4800 12
#define B9600 13
#define B19200 14
#define B38400 15
#define B57600 4097
#define B115200 4098
#define B230400 4099
#define B460800 4100
#define B500000 4101
#define B576000 4102
#define B921600 4103
#define B1000000 4104
#define B1152000 4105
#define B1500000 4106
#define B2000000 4107
#define B2500000 4108
#define B3000000 4109
#define B3500000 4110
#define B4000000 4111

static inline speed_t cfgetospeed(const struct termios *t) {
  return t->c_cflag & CBAUD;
}

static inline speed_t cfgetispeed(const struct termios *t) {
  return cfgetospeed(t);
}

static inline int cfsetspeed(struct termios *t, speed_t speed) {
  if (speed & ~CBAUD) {
    errno = EINVAL;
    return -1;
  }
  t->c_cflag = (t->c_cflag & ~CBAUD) | speed;
  return 0;
}

static inline int cfsetispeed(struct termios *t, speed_t speed) {
  return cfsetspeed(t, speed);
}

static inline int cfsetospeed(struct termios *t, speed_t speed) {
  return cfsetspeed(t, speed);
}

static inline void cfmakeraw(struct termios *t) {
  t->c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
  t->c_oflag &= ~OPOST;
  t->c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
  t->c_cflag = (t->c_cflag & ~(CSIZE | PARENB)) | CS8;
  t->c_cc[VMIN] = 1;
  t->c_cc[VTIME] = 0;
}

#include <fcntl.h>
#include <sys/ioctl.h>
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define TCOOFF 0
#define TCOON 1
#define TCIOFF 2
#define TCION 3
#define TCIFLUSH 0
#define TCOFLUSH 1
#define TCIOFLUSH 2

static inline int tcgetattr(int fd, struct termios *t) {
  return __c_port_read(__c_port(fd), 4, t, sizeof *t);
}

static inline int tcsetattr(int fd, int action, const struct termios *t) {
  if (action < TCSANOW || action > TCSAFLUSH) {
    return __c_path_error(EINVAL);
  }
  return __c_port_send(__c_port(fd), 5, action, t, sizeof *t);
}

static inline int tcgetwinsize(int fd, struct winsize *size) {
  return __c_port_read(__c_port(fd), 6, size, sizeof *size);
}

static inline int tcsetwinsize(int fd, const struct winsize *size) {
  return __c_port_send(__c_port(fd), 7, 0, size, sizeof *size);
}

static inline int tcdrain(int fd) {
  return __c_port_op(__c_port(fd), 8, 0);
}

static inline int tcflow(int fd, int action) {
  return __c_port_op(__c_port(fd), 9, action);
}

static inline int tcflush(int fd, int queue) {
  return __c_port_op(__c_port(fd), 10, queue);
}

static inline int tcsendbreak(int fd, int duration) {
  return __c_port_op(__c_port(fd), 11, duration);
}

static inline pid_t tcgetsid(int fd) {
  return __c_port_op(__c_port(fd), 13, 0);
}
#endif
