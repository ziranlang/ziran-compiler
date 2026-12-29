#define _GNU_SOURCE
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int peer(int fd) {
  struct ucred c;
  socklen_t n = sizeof c + 1;
  if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n) || n != sizeof c ||
      c.pid != getpid() || c.uid != geteuid() || c.gid != getegid()) {
    return 0;
  }
  c.pid = 0;
  c.uid = (uid_t)-1;
  n = sizeof c.pid;
  return !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n) && n == sizeof c.pid &&
         c.pid == getpid() && c.uid == (uid_t)-1;
}

static int unavailable(int fd, int error) {
  struct ucred c = {123, 456, 789};
  socklen_t n = sizeof c;
  int rc = getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &c, &n);
#ifdef ZIRAN_C99_SYS_SOCKET_H
  return rc == -1 && errno == error && c.pid == 123 && c.uid == 456 && c.gid == 789;
#else
  /* Linux returns an invalid credential tuple for an unconnected socket. */
  return rc == 0 && !c.pid && c.uid == (uid_t)-1 && c.gid == (gid_t)-1;
#endif
}

int main(void) {
  int types[] = {SOCK_STREAM, SOCK_SEQPACKET, SOCK_DGRAM};
  for (int i = 0; i < 3; i++) {
    int pair[2];
    if (socketpair(AF_UNIX, types[i], 0, pair) || !peer(pair[0]) || !peer(pair[1])) {
      return 1;
    }
    int alias = dup(pair[0]);
    close(pair[0]);
    close(pair[1]);
    if (!peer(alias)) {
      return 2;
    }
    close(alias);
  }
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  struct sockaddr *name = (struct sockaddr *)&addr;
  socklen_t len = offsetof(struct sockaddr_un, sun_path);
  int server = socket(AF_UNIX, SOCK_STREAM, 0);
  int client = socket(AF_UNIX, SOCK_STREAM, 0);
  if (!unavailable(client, ENOTCONN) || bind(server, name, len) || listen(server, 1)) {
    return 3;
  }
  len = sizeof addr;
  if (getsockname(server, name, &len) || connect(client, name, len) || !peer(client)) {
    return 4;
  }
  close(client);
  int child = accept(server, NULL, NULL);
  close(server);
  if (!peer(child)) {
    return 5;
  }
  struct ucred c;
  socklen_t n = sizeof c;
  if (getsockopt(child, SOL_SOCKET, SO_PEERCRED, NULL, &n) != -1 || errno != EFAULT ||
      setsockopt(child, SOL_SOCKET, SO_PEERCRED, &c, n) != -1 || errno != ENOPROTOOPT) {
    return 6;
  }
  close(child);
  server = socket(AF_UNIX, SOCK_DGRAM, 0);
  client = socket(AF_UNIX, SOCK_DGRAM, 0);
  len = sizeof addr;
  if (bind(server, name, offsetof(struct sockaddr_un, sun_path)) ||
      getsockname(server, name, &len) || connect(client, name, len) ||
      !unavailable(client, EOPNOTSUPP)) {
    return 7;
  }
  close(client);
  close(server);
  puts("peer credentials ok");
  return 0;
}
