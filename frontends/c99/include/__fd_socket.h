#ifndef ZIRAN_C99_FD_SOCKET_H
#define ZIRAN_C99_FD_SOCKET_H
#include <__iovec.h>
#include <__id_types.h>

/* A stream may cross queue entries in one receive. A datagram or a
 * sequenced packet occupies one entry even if its payload is empty. */
#define __C_SOCKET_CAPACITY 212992

struct __c_local_name {
  unsigned length;
  unsigned char bytes[110];
};

static inline int __c_description_put(struct __c_description *d);

struct __c_rights {
  unsigned count;
  struct __c_description **items;
};

static inline void __c_rights_discard(struct __c_rights *r) {
  if (r) {
    for (unsigned i = 0; i < r->count; i++) {
      __c_description_put(r->items[i]);
    }
    free(r->items);
    free(r);
  }
}

struct __c_packet {
  struct __c_rights *rights;
  struct __c_local_name sender;
  struct __c_packet *next;
  size_t offset, size;
  unsigned char *data;
};

struct ucred {
  pid_t pid;
  uid_t uid;
  gid_t gid;
};

struct __c_socket {
  struct ucred credentials;
  int credential_error;
  struct __c_local_name local, remote;
  struct __c_socket *bound_next;
  struct __c_endpoint *owner, *first, *last, *next;
  unsigned backlog, pending;
  int listening, connected;
  struct __c_endpoint *peer;
  struct __c_packet *head, *tail;
  int type, read_closed, write_closed;
  int reuse, keepalive, broadcast;
};

enum {
  __C_STREAM = 1,
  __C_DGRAM = 2,
  __C_SEQPACKET = 5,
  __C_PEEK = 2,
  __C_TRUNC = 32,
  __C_DONTWAIT = 64,
  __C_NOSIGNAL = 16384
};

static inline void __c_packet_pop(struct __c_socket *s) {
  struct __c_packet *p = s->head;
  s->head = p->next;
  if (!s->head) {
    s->tail = NULL;
  }
  __c_rights_discard(p->rights);
  free(p->data);
  free(p);
}
/* Bindings belong to open descriptions. Pending connections have no
 * descriptor until accept succeeds and the queue owns them until then. */
struct __c_socket *__c_bindings;
unsigned __c_autobind;

static inline void __c_socket_close(struct __c_socket *s) {
  struct __c_socket **link = &__c_bindings;
  while (*link && *link != s) {
    link = &(*link)->bound_next;
  }
  if (*link) {
    *link = s->bound_next;
  }
  while (s->first) {
    struct __c_endpoint *child = s->first;
    s->first = child->socket->next;
    __c_socket_close(child->socket);
    free(child);
  }
  /* Datagram associations are directional. Closing a destination removes
   * references to that endpoint without disconnecting unrelated senders. */
  if (s->type == __C_DGRAM) {
    for (int i = 0; i < __C_FD_LIMIT; i++) {
      struct __c_description *d = __c_slots[i].description;
      struct __c_endpoint *e = d ? d->endpoint : NULL;
      if (e && e->socket && e->socket->peer == s->owner) {
        e->socket->peer = NULL;
        e->writable++;
      }
    }
  } else if (s->peer) {
    struct __c_socket *other = s->peer->socket;
    other->peer = NULL;
    other->read_closed = other->write_closed = 1;
    s->peer->readable++;
    s->peer->writable++;
  }
  while (s->head) {
    __c_packet_pop(s);
  }
  free(s);
}

static inline int __c_socket_wait(struct __c_description *d, int flags) {
  return flags & __C_DONTWAIT ? __c_path_error(EAGAIN) : __c_would_wait(d);
}

static inline ssize_t __c_socket_send_control(struct __c_description *d,
                                              const void *data, size_t size, int flags,
                                              struct __c_endpoint *dest,
                                              struct __c_rights **rights) {
  struct __c_socket *s = d->endpoint->socket;
  struct __c_endpoint *peer = dest ? dest : s->peer;
  if (peer && s->type == __C_DGRAM && peer->socket->peer &&
      peer->socket->peer != d->endpoint) {
    return __c_path_error(EPERM);
  }
  if (!peer && s->type == __C_DGRAM) {
    return __c_path_error(s->connected ? ECONNREFUSED : ENOTCONN);
  }
  if (!peer || s->write_closed || peer->socket->read_closed) {
    if (!(flags & __C_NOSIGNAL) && s->type == __C_STREAM) {
      raise(SIGPIPE);
    }
    return __c_path_error(EPIPE);
  }
  if (!size && s->type == __C_STREAM) {
    return 0;
  }
  if (size && !data) {
    return __c_path_error(EFAULT);
  }
  size_t space = __C_SOCKET_CAPACITY - peer->length;
  if (s->type != __C_STREAM && size > __C_SOCKET_CAPACITY) {
    return __c_path_error(EMSGSIZE);
  }
  if (!space || (s->type != __C_STREAM && size > space)) {
    return __c_socket_wait(d, flags);
  }
  if (size > space) {
    size = space;
  }
  struct __c_packet *p = calloc(1, sizeof *p);
  if (!p) {
    return __c_path_error(ENOMEM);
  }
  if (size) {
    p->data = malloc(size);
    if (!p->data) {
      free(p);
      return __c_path_error(ENOMEM);
    }
    memcpy(p->data, data, size);
  }
  if (rights) {
    p->rights = *rights;
    *rights = NULL;
  }
  p->size = size;
  if (s->type == __C_DGRAM && s->local.length > 2) {
    p->sender = s->local;
  }
  struct __c_socket *other = peer->socket;
  if (other->tail) {
    other->tail->next = p;
  } else {
    other->head = p;
  }
  other->tail = p;
  peer->length += size ? size : 1;
  peer->readable++;
  return size;
}

static inline ssize_t __c_socket_send(struct __c_description *d, const void *data,
                                      size_t size, int flags,
                                      struct __c_endpoint *dest) {
  return __c_socket_send_control(d, data, size, flags, dest, NULL);
}

static inline ssize_t __c_socket_recv_control(struct __c_description *d, void *data,
                                              size_t size, int flags, int *result,
                                              struct __c_local_name *sender,
                                              struct __c_rights **rights) {
  struct __c_endpoint *e = d->endpoint;
  struct __c_socket *s = e->socket;
  if (!s->connected && s->type != __C_DGRAM) {
    return __c_path_error(EINVAL);
  }
  int packet = s->type != __C_STREAM;
  if (!size && !packet) {
    return 0;
  }
  if (!s->head) {
    if (s->read_closed && s->type != __C_DGRAM) {
      return 0;
    }
    return __c_socket_wait(d, flags);
  }
  if (size && !data) {
    return __c_path_error(EFAULT);
  }
  size_t total = 0;
  struct __c_packet *p = s->head;
  if (sender) {
    *sender = p->sender;
  }
  while (p) {
    size_t left = p->size - p->offset;
    size_t n = left < size - total ? left : size - total;
    if (n) {
      memcpy((unsigned char *)data + total, p->data + p->offset, n);
    }
    total += n;
    if (packet && n < left) {
      if (result) {
        *result |= __C_TRUNC;
      }
      if (flags & __C_TRUNC) {
        total = left;
      }
    }
    /* Only the first read of an entry can take its rights. A peek borrows
     * the list and leaves ownership with the receive queue. */
    int boundary = p->rights != NULL;
    if (boundary) {
      if (rights) {
        *rights = p->rights;
      }
      if (!(flags & __C_PEEK)) {
        if (!rights) {
          __c_rights_discard(p->rights);
        }
        p->rights = NULL;
      }
    }
    if (flags & __C_PEEK) {
      p = p->next;
    } else {
      if (s->peer) {
        s->peer->writable++;
      }
      if (packet || n == left) {
        e->length -= left ? left : 1;
        __c_packet_pop(s);
        p = s->head;
      } else {
        p->offset += n;
        e->length -= n;
      }
    }
    if (boundary || packet || total == size) {
      break;
    }
  }
  return total;
}

static inline ssize_t __c_socket_recv(struct __c_description *d, void *data,
                                      size_t size, int flags, int *result,
                                      struct __c_local_name *sender) {
  return __c_socket_recv_control(d, data, size, flags, result, sender, NULL);
}

/* Stage the vectors as one operation so packet boundaries, short reads and
 * MSG_PEEK apply to the message as a whole. Never allocate beyond the queue. */
static inline ssize_t __c_socket_vector_control(struct __c_description *d,
                                                const struct iovec *list, size_t count,
                                                int flags, int writing, int *result,
                                                struct __c_endpoint *dest,
                                                struct __c_local_name *sender,
                                                struct __c_rights **rights) {
  if (count > IOV_MAX) {
    return __c_path_error(EMSGSIZE);
  }
  if (count && !list) {
    return __c_path_error(EFAULT);
  }
  size_t bytes = 0;
  for (size_t i = 0; i < count; i++) {
    if (list[i].iov_len && !list[i].iov_base) {
      return __c_path_error(EFAULT);
    }
    if (list[i].iov_len > INT_MAX - bytes) {
      return __c_path_error(EINVAL);
    }
    bytes += list[i].iov_len;
  }
  if (bytes > __C_SOCKET_CAPACITY) {
    if (writing && d->endpoint->socket->type != __C_STREAM) {
      return __c_path_error(EMSGSIZE);
    }
    bytes = __C_SOCKET_CAPACITY;
  }
  unsigned char *buffer = bytes ? malloc(bytes) : NULL;
  if (bytes && !buffer) {
    return __c_path_error(ENOMEM);
  }
  ssize_t n = writing ? (ssize_t)bytes
                      : __c_socket_recv_control(d, buffer, bytes, flags, result, sender,
                                                rights);
  size_t offset = 0;
  for (size_t i = 0; i < count && n > 0 && offset < (size_t)n; i++) {
    size_t part = list[i].iov_len;
    if (part > (size_t)n - offset) {
      part = (size_t)n - offset;
    }
    if (!part) {
      continue;
    }
    if (writing) {
      memcpy(buffer + offset, list[i].iov_base, part);
    } else {
      memcpy(list[i].iov_base, buffer + offset, part);
    }
    offset += part;
  }
  if (writing) {
    n = __c_socket_send_control(d, buffer, bytes, flags, dest, rights);
  }
  free(buffer);
  return n;
}

static inline ssize_t __c_socket_vector(struct __c_description *d,
                                        const struct iovec *list, size_t count,
                                        int flags, int writing, int *result,
                                        struct __c_endpoint *dest,
                                        struct __c_local_name *sender) {
  return __c_socket_vector_control(d, list, count, flags, writing, result, dest, sender,
                                   NULL);
}
#endif
