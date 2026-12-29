#ifndef ZIRAN_C99_SYS_SOCKET_H
#define ZIRAN_C99_SYS_SOCKET_H
#include <fcntl.h>
#include <__identity.h>
#include <netinet/in.h>
#include <__iovec.h>
#include <__timespec.h>

typedef unsigned short sa_family_t;

struct sockaddr {
  sa_family_t sa_family;
  char sa_data[14];
};

struct sockaddr_storage {
  sa_family_t ss_family;
  unsigned char __padding[126];
};

#define AF_UNSPEC 0
#define AF_PACKET 17
#define AF_UNIX 1
#define AF_LOCAL AF_UNIX
#define PF_INET AF_INET
#define PF_INET6 AF_INET6
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_UNIX
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK O_NONBLOCK
#define SOCK_CLOEXEC O_CLOEXEC
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_OOB 1
#define MSG_PEEK 2
#define MSG_DONTROUTE 4
#define MSG_CTRUNC 8
#define MSG_TRUNC 32
#define MSG_DONTWAIT 64
#define MSG_EOR 128
#define MSG_WAITALL 256
#define MSG_NOSIGNAL 16384
#define MSG_MORE 32768
#define MSG_WAITFORONE 65536
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_KEEPALIVE 9
#define SO_PEERCRED 17
#define SO_ACCEPTCONN 30
#define SO_PROTOCOL 38
#define SO_DOMAIN 39

static inline struct __c_description *__c_socket_get(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (d && (!d->endpoint || !d->endpoint->socket)) {
    errno = ENOTSOCK;
    return NULL;
  }
  return d;
}

static inline int __c_socket_new(int type, int flags) {
  struct __c_socket *s = calloc(1, sizeof *s);
  if (!s) {
    return __c_path_error(ENOMEM);
  }
  int fd = __c_endpoint_new(__C_SOCKET, O_RDWR | flags);
  if (fd < 0) {
    free(s);
    return -1;
  }
  s->local.length = sizeof(sa_family_t);
  s->local.bytes[0] = AF_UNIX;
  s->type = type;
  s->owner = __c_slots[fd].description->endpoint;
  s->owner->socket = s;
  return fd;
}

static inline int __socket(int domain, int type, int protocol) {
  int flags = type & (SOCK_NONBLOCK | SOCK_CLOEXEC);
  type &= ~flags;
  /* Linux rejects values above SOCK_PACKET before family dispatch. */
  if (type < 0 || type > 10) {
    return __c_path_error(EINVAL);
  }
  if (domain != AF_UNIX) {
    return __c_path_error(EAFNOSUPPORT);
  }
  if (protocol && protocol != PF_UNIX) {
    return __c_path_error(EPROTONOSUPPORT);
  }
  if (type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_SEQPACKET) {
    return __c_path_error(ESOCKTNOSUPPORT);
  }
  return __c_socket_new(type, flags);
}

static inline int socket(int domain, int type, int protocol) {
  return __socket(domain, type, protocol);
}

/* Local endpoints live in this process. Snapshot the caller at listen,
 * connect or socketpair, never the descriptor holder at getsockopt time. */
static inline void __c_socket_credentials(struct __c_socket *s) {
  int saved = errno;
  struct ucred c;
  c.pid = getpid();
  if (c.pid < 0 || __c_file_identity(&c.uid, &c.gid) < 0) {
    s->credential_error = errno;
  } else if (!c.pid || c.uid == (uid_t)-1 || c.gid == (gid_t)-1) {
    s->credential_error = EIO;
  } else {
    s->credentials = c;
    s->credential_error = 0;
  }
  errno = saved;
}

static inline void __c_socket_pair(struct __c_endpoint *x, struct __c_endpoint *y) {
  x->socket->peer = y;
  y->socket->peer = x;
  x->socket->connected = y->socket->connected = 1;
  x->socket->remote = y->socket->local;
  y->socket->remote = x->socket->local;
}

static inline int socketpair(int domain, int type, int protocol, int pair[2]) {
  if (!pair) {
    return __c_path_error(EFAULT);
  }
  int a = socket(domain, type, protocol);
  if (a < 0) {
    return -1;
  }
  int b = socket(domain, type, protocol);
  if (b < 0) {
    close(a);
    return -1;
  }
  struct __c_endpoint *x = __c_slots[a].description->endpoint,
                      *y = __c_slots[b].description->endpoint;
  __c_socket_credentials(x->socket);
  y->socket->credentials = x->socket->credentials;
  y->socket->credential_error = x->socket->credential_error;
  __c_socket_pair(x, y);
  pair[0] = a;
  pair[1] = b;
  return 0;
}

static inline int shutdown(int fd, int how) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (how < SHUT_RD || how > SHUT_RDWR) {
    return __c_path_error(EINVAL);
  }
  struct __c_endpoint *e = d->endpoint;
  struct __c_socket *s = e->socket;
  if (how != SHUT_WR) {
    s->read_closed = 1;
    e->readable++;
  }
  if (how != SHUT_RD) {
    s->write_closed = 1;
    e->writable++;
  }
  if (s->peer && s->type != SOCK_DGRAM) {
    if (how != SHUT_WR) {
      s->peer->socket->write_closed = 1;
      s->peer->writable++;
    }
    if (how != SHUT_RD) {
      s->peer->socket->read_closed = 1;
      s->peer->readable++;
    }
  }
  return 0;
}

static inline int __c_socket_name(int fd, struct sockaddr *addr, socklen_t *length,
                                  int peer) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_socket *s = d->endpoint->socket;
  if (peer && !s->connected) {
    return __c_path_error(ENOTCONN);
  }
  if (!addr || !length) {
    return __c_path_error(EFAULT);
  }
  struct __c_local_name *name = peer ? &s->remote : &s->local;
  memcpy(addr, name->bytes, *length < name->length ? *length : name->length);
  *length = name->length;
  return 0;
}

static inline int getsockname(int fd, struct sockaddr *addr, socklen_t *length) {
  return __c_socket_name(fd, addr, length, 0);
}

static inline int getpeername(int fd, struct sockaddr *addr, socklen_t *length) {
  return __c_socket_name(fd, addr, length, 1);
}

static inline int *__c_socket_option(struct __c_socket *s, int option) {
  if (option == SO_REUSEADDR) {
    return &s->reuse;
  }
  if (option == SO_KEEPALIVE) {
    return &s->keepalive;
  }
  if (option == SO_BROADCAST) {
    return &s->broadcast;
  }
  return NULL;
}

static inline int getsockopt(int fd, int level, int option, void *value,
                             socklen_t *length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (level != SOL_SOCKET) {
    return __c_path_error(EOPNOTSUPP);
  }
  if (!length || (!value && *length)) {
    return __c_path_error(EFAULT);
  }
  struct __c_socket *s = d->endpoint->socket;
  if (option == SO_PEERCRED) {
    if (!s->connected) {
      return __c_path_error(ENOTCONN);
    }
    if (s->credential_error || !s->credentials.pid) {
      return __c_path_error(s->credential_error ? s->credential_error : EOPNOTSUPP);
    }
    if ((int)*length < 0) {
      return __c_path_error(EINVAL);
    }
    if (*length > sizeof s->credentials) {
      *length = sizeof s->credentials;
    }
    if (*length) {
      memcpy(value, &s->credentials, *length);
    }
    return 0;
  }
  int *setting = __c_socket_option(s, option);
  int result = 0;
  if (setting) {
    result = *setting;
  } else if (option == SO_TYPE) {
    result = s->type;
  } else if (option == SO_DOMAIN) {
    result = AF_UNIX;
  } else if (option == SO_ACCEPTCONN) {
    result = s->listening;
  } else if (option != SO_PROTOCOL && option != SO_ERROR) {
    return __c_path_error(ENOPROTOOPT);
  }
  if (*length > sizeof result) {
    *length = sizeof result;
  }
  if (*length) {
    memcpy(value, &result, *length);
  }
  return 0;
}

static inline int setsockopt(int fd, int level, int option, const void *value,
                             socklen_t length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (level != SOL_SOCKET) {
    return __c_path_error(EOPNOTSUPP);
  }
  int *setting = __c_socket_option(d->endpoint->socket, option);
  if (!setting) {
    return __c_path_error(ENOPROTOOPT);
  }
  if (length < sizeof(int)) {
    return __c_path_error(EINVAL);
  }
  if (!value) {
    return __c_path_error(EFAULT);
  }
  int v;
  memcpy(&v, value, sizeof v);
  *setting = v != 0;
  return 0;
}

#include <__socket_names.h>

static inline int __c_socket_dest(struct __c_description *d,
                                  const struct sockaddr *addr, socklen_t length,
                                  struct __c_endpoint **dest) {
  *dest = NULL;
  if (!addr || !length) {
    return 0;
  }
  if (d->endpoint->socket->type != SOCK_DGRAM) {
    return __c_path_error(EISCONN);
  }
  struct __c_local_name name = {0};
  if (__c_local_address(&name, addr, length)) {
    return -1;
  }
  struct __c_socket *server = __c_local_find(&name, SOCK_DGRAM);
  if (!server) {
    return __c_path_error(ECONNREFUSED);
  }
  *dest = server->owner;
  return 0;
}

static inline void __c_sender_name(struct __c_local_name *sender, void *addr,
                                   socklen_t *length) {
  if (addr && length) {
    memcpy(addr, sender->bytes, *length < sender->length ? *length : sender->length);
    *length = sender->length;
  }
}

static inline ssize_t sendto(int fd, const void *data, size_t n, int flags,
                             const struct sockaddr *addr, socklen_t length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_endpoint *dest;
  if (__c_socket_dest(d, addr, length, &dest)) {
    return -1;
  }
  if (flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL | MSG_MORE | MSG_EOR | MSG_DONTROUTE)) {
    return __c_path_error(EOPNOTSUPP);
  }
  return __c_socket_send(d, data, n, flags, dest);
}

static inline ssize_t recvfrom(int fd, void *data, size_t n, int flags,
                               struct sockaddr *addr, socklen_t *length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (flags & ~(MSG_DONTWAIT | MSG_PEEK | MSG_WAITALL | MSG_TRUNC)) {
    return __c_path_error(EOPNOTSUPP);
  }
  struct __c_local_name sender = {0};
  ssize_t count = __c_socket_recv(d, data, n, flags, NULL, &sender);
  if (count >= 0) {
    __c_sender_name(&sender, addr, length);
  }
  return count;
}

static inline ssize_t send(int fd, const void *data, size_t n, int flags) {
  return sendto(fd, data, n, flags, NULL, 0);
}

static inline ssize_t recv(int fd, void *data, size_t n, int flags) {
  return recvfrom(fd, data, n, flags, NULL, NULL);
}

static inline ssize_t __sendto_chk(int fd, const void *data, size_t n, size_t capacity,
                                   int flags, const struct sockaddr *addr,
                                   socklen_t length) {
  __c_check_io_size(n, capacity);
  return sendto(fd, data, n, flags, addr, length);
}

static inline ssize_t __recvfrom_chk(int fd, void *data, size_t n, size_t capacity,
                                     int flags, struct sockaddr *addr,
                                     socklen_t *length) {
  __c_check_io_size(n, capacity);
  return recvfrom(fd, data, n, flags, addr, length);
}

#include <__socket_messages.h>
#endif
