#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void) {
  int fds[2];
  assert(!pipe2(fds, O_NONBLOCK));
  int writer = dup(fds[1]);
  assert(writer >= 0);
  assert(fcntl(writer, F_SETPIPE_SZ, 4097) == 8192);
  assert(fcntl(fds[0], F_GETPIPE_SZ) == 8192);
  unsigned char bytes[8192], out[8192];
  for (int i = 0; i < 8192; i++) bytes[i] = (unsigned char)(i / 31);
  assert(write(writer, bytes, 8192) == 8192);
  assert(fcntl(fds[0], F_SETPIPE_SZ, 4096) == -1 && errno == EBUSY);
  assert(fcntl(fds[1], F_GETPIPE_SZ) == 8192);
  struct pollfd poller = {writer, POLLOUT, 0};
  assert(!poll(&poller, 1, 0));
  assert(read(fds[0], out, 4096) == 4096 && !memcmp(out, bytes, 4096));
  assert(poll(&poller, 1, 0) == 1 && (poller.revents & POLLOUT));
  assert(write(fds[1], bytes, 4096) == 4096);
  assert(fcntl(writer, F_SETPIPE_SZ, 16384) == 16384);
  assert(read(fds[0], out, 8192) == 8192);
  assert(!memcmp(out, bytes + 4096, 4096) && !memcmp(out + 4096, bytes, 4096));
  assert(!close(writer));
  assert(fcntl(fds[0], F_SETPIPE_SZ, 1) == 4096);
  assert(write(fds[1], bytes, 8192) == 4096);
  assert(write(fds[1], bytes, 1) == -1 && errno == EAGAIN);
  assert(read(fds[0], out, 8192) == 4096 && !memcmp(out, bytes, 4096));
  assert(!close(fds[0]) && !close(fds[1]));
  assert(fcntl(writer, F_GETPIPE_SZ) == -1 && errno == EBADF);
  puts("pipe size, wrapping, aliases and readiness passed");
  return 0;
}
