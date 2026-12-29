#ifndef ZIRAN_C99_SOCKET_NAMES_H
#define ZIRAN_C99_SOCKET_NAMES_H

/* The leading NUL selects the abstract namespace. Every subsequent byte,
 * including embedded and trailing NULs, is part of the address. */
static inline int __c_local_address(struct __c_local_name *name,
                                    const struct sockaddr *addr, socklen_t length) {
  if (!addr) {
    return __c_path_error(EFAULT);
  }
  if (length < sizeof(sa_family_t) || length > sizeof name->bytes ||
      addr->sa_family != AF_UNIX) {
    return __c_path_error(EINVAL);
  }
  if (length > sizeof(sa_family_t) && addr->sa_data[0]) {
    return __c_path_error(ENOTSUP);
  }
  memcpy(name->bytes, addr, length);
  name->length = length;
  return 0;
}

static inline struct __c_socket *__c_local_find(const struct __c_local_name *name,
                                                int type) {
  for (struct __c_socket *s = __c_bindings; s; s = s->bound_next) {
    if (s->type == type && s->local.length == name->length &&
        !memcmp(s->local.bytes, name->bytes, name->length)) {
      return s;
    }
  }
  return NULL;
}

static inline int bind(int fd, const struct sockaddr *addr, socklen_t length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_socket *s = d->endpoint->socket;
  if (s->local.length > sizeof(sa_family_t)) {
    return __c_path_error(EINVAL);
  }
  struct __c_local_name name = {0};
  if (__c_local_address(&name, addr, length)) {
    return -1;
  }
  if (length == sizeof(sa_family_t)) {
    name.length = length + 6;
    unsigned tries = 0;
    do {
      if (tries++ == 1048576) {
        return __c_path_error(ENOSPC);
      }
      unsigned v = __c_autobind++;
      for (int i = 5; i > 0; i--) {
        name.bytes[length + i] = "0123456789abcdef"[v & 15];
        v >>= 4;
      }
    } while (__c_local_find(&name, s->type));
  } else if (__c_local_find(&name, s->type)) {
    return __c_path_error(EADDRINUSE);
  }
  s->local = name;
  s->bound_next = __c_bindings;
  __c_bindings = s;
  return 0;
}

static inline int listen(int fd, int backlog) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_socket *s = d->endpoint->socket;
  if (s->type == SOCK_DGRAM) {
    return __c_path_error(EOPNOTSUPP);
  }
  if (s->local.length == sizeof(sa_family_t) || s->connected) {
    return __c_path_error(EINVAL);
  }
  s->backlog = backlog < 0 ? 0 : (unsigned)backlog;
  __c_socket_credentials(s);
  s->listening = 1;
  return 0;
}

static inline int __connect(int fd, const struct sockaddr *addr, socklen_t length) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_socket *s = d->endpoint->socket;
  if (s->type == SOCK_DGRAM && addr && length >= sizeof(sa_family_t) &&
      addr->sa_family == AF_UNSPEC) {
    s->peer = NULL;
    s->credentials.pid = 0;
    s->connected = 0;
    return 0;
  }
  if (s->connected && s->type != SOCK_DGRAM) {
    return __c_path_error(EISCONN);
  }
  if (s->listening) {
    return __c_path_error(EINVAL);
  }
  struct __c_local_name name = {0};
  if (__c_local_address(&name, addr, length)) {
    return -1;
  }
  struct __c_socket *server = __c_local_find(&name, s->type);
  if (!server) {
    return __c_path_error(ECONNREFUSED);
  }
  if (s->type == SOCK_DGRAM) {
    if (server->peer && server->peer != d->endpoint) {
      return __c_path_error(EPERM);
    }
    /* Named datagrams have no authenticated connection handshake. */
    s->credentials.pid = 0;
    s->credential_error = EOPNOTSUPP;
    s->peer = server->owner;
    s->remote = server->local;
    s->connected = 1;
    return 0;
  }
  if (!server->listening) {
    return __c_path_error(ECONNREFUSED);
  }
  if (server->pending > server->backlog) {
    return __c_would_wait(d);
  }
  struct __c_endpoint *child = calloc(1, sizeof *child);
  if (!child) {
    return __c_path_error(ENOMEM);
  }
  child->socket = calloc(1, sizeof *child->socket);
  if (!child->socket) {
    free(child);
    return __c_path_error(ENOMEM);
  }
  child->kind = __C_SOCKET;
  child->readable = child->writable = 1;
  child->socket->owner = child;
  child->socket->type = s->type;
  child->socket->local = server->local;
  __c_socket_credentials(child->socket);
  s->credentials = server->credentials;
  s->credential_error = server->credential_error;
  __c_socket_pair(d->endpoint, child);
  if (server->last) {
    server->last->socket->next = child;
  } else {
    server->first = child;
  }
  server->last = child;
  server->pending++;
  server->owner->readable++;
  return 0;
}

static inline int connect(int fd, const struct sockaddr *addr, socklen_t length) {
  return __connect(fd, addr, length);
}

static inline int accept4(int fd, struct sockaddr *addr, socklen_t *length, int flags) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  struct __c_socket *s = d->endpoint->socket;
  if (flags & ~(SOCK_CLOEXEC | SOCK_NONBLOCK)) {
    return __c_path_error(EINVAL);
  }
  if (s->type == SOCK_DGRAM) {
    return __c_path_error(EOPNOTSUPP);
  }
  if (!s->listening) {
    return __c_path_error(EINVAL);
  }
  if (addr && !length) {
    return __c_path_error(EFAULT);
  }
  if (!s->first) {
    return __c_would_wait(d);
  }
  struct __c_endpoint *child = s->first;
  int result = __c_endpoint_fd(child, O_RDWR | flags);
  if (result < 0) {
    return -1;
  }
  s->first = child->socket->next;
  if (!s->first) {
    s->last = NULL;
  }
  child->socket->next = NULL;
  s->pending--;
  if (addr) {
    getpeername(result, addr, length);
  }
  return result;
}

static inline int accept(int fd, struct sockaddr *addr, socklen_t *length) {
  return accept4(fd, addr, length, 0);
}
#endif
