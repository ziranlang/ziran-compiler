#ifndef ZIRAN_C99_SOCKET_MESSAGES_H
#define ZIRAN_C99_SOCKET_MESSAGES_H

struct msghdr {
  void *msg_name;
  socklen_t msg_namelen;
  struct iovec *msg_iov;
  size_t msg_iovlen;
  void *msg_control;
  size_t msg_controllen;
  int msg_flags;
};

struct mmsghdr {
  struct msghdr msg_hdr;
  unsigned msg_len;
};

struct cmsghdr {
  size_t cmsg_len;
  int cmsg_level, cmsg_type;
};

#define CMSG_ALIGN(n) (((n) + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1))
#define CMSG_LEN(n) (CMSG_ALIGN(sizeof(struct cmsghdr)) + (n))
#define CMSG_SPACE(n) CMSG_LEN(CMSG_ALIGN(n))
#define CMSG_DATA(c) ((unsigned char *)(c) + CMSG_LEN(0))
#define CMSG_FIRSTHDR(m)                                                               \
  ((m)->msg_controllen >= sizeof(struct cmsghdr) ? (struct cmsghdr *)(m)->msg_control  \
                                                 : NULL)
#define CMSG_NXTHDR(m, c) __cmsg_nxthdr((m), (c))

static inline struct cmsghdr *__cmsg_nxthdr(struct msghdr *m, struct cmsghdr *c) {
  size_t offset = (unsigned char *)c - (unsigned char *)m->msg_control;
  if (offset > m->msg_controllen) {
    return NULL;
  }
  size_t left = m->msg_controllen - offset;
  if (left < sizeof *c || c->cmsg_len > left - sizeof *c) {
    return NULL;
  }
  size_t step = CMSG_ALIGN(c->cmsg_len);
  if (step > left - sizeof *c) {
    return NULL;
  }
  return (struct cmsghdr *)((unsigned char *)c + step);
}

#define SCM_RIGHTS 1
#define MSG_CMSG_CLOEXEC 1073741824

/* Validate every header and descriptor before retaining any references.
 * Linux accepts at most 253 descriptors across all SCM_RIGHTS headers. */
static inline int __c_rights_collect(const struct msghdr *m, struct __c_rights **out) {
  if (!m->msg_controllen) {
    return 0;
  }
  if (!m->msg_control) {
    return __c_path_error(EFAULT);
  }
  struct __c_description *files[253];
  unsigned count = 0;
  const unsigned char *data = m->msg_control;
  size_t left = m->msg_controllen;
  while (left >= sizeof(struct cmsghdr)) {
    struct cmsghdr h;
    memcpy(&h, data, sizeof h);
    if (h.cmsg_len < CMSG_LEN(0) || h.cmsg_len > left) {
      return __c_path_error(EINVAL);
    }
    if (h.cmsg_level != SOL_SOCKET || h.cmsg_type != SCM_RIGHTS) {
      return __c_path_error(EOPNOTSUPP);
    }
    size_t n = (h.cmsg_len - CMSG_LEN(0)) / sizeof(int);
    if (n > 253 - count) {
      return __c_path_error(EINVAL);
    }
    for (size_t i = 0; i < n; i++) {
      int fd;
      memcpy(&fd, data + CMSG_LEN(0) + i * sizeof fd, sizeof fd);
      struct __c_description *d = __c_get_fd(fd);
      if (!d) {
        return -1;
      }
      /* Passing sockets can create cycles between receive queues. */
      if (d->endpoint && (d->endpoint->socket || d->endpoint->kind == __C_EPOLL)) {
        return __c_path_error(EOPNOTSUPP);
      }
      files[count++] = d;
    }
    size_t step = CMSG_ALIGN(h.cmsg_len);
    if (step < h.cmsg_len || step >= left) {
      break;
    }
    left -= step;
    data += step;
  }
  if (!count) {
    return 0;
  }
  struct __c_rights *r = malloc(sizeof *r);
  if (!r) {
    return __c_path_error(ENOMEM);
  }
  r->items = malloc(count * sizeof *r->items);
  if (!r->items) {
    free(r);
    return __c_path_error(ENOMEM);
  }
  r->count = count;
  for (unsigned i = 0; i < count; i++) {
    r->items[i] = files[i];
    files[i]->references++;
  }
  *out = r;
  return 0;
}

static inline void __c_rights_deliver(struct msghdr *m, struct __c_rights *r,
                                      int flags) {
  size_t capacity = m->msg_control ? m->msg_controllen : 0;
  m->msg_controllen = 0;
  if (!r) {
    return;
  }
  int saved = errno;
  unsigned char *data = m->msg_control;
  unsigned n = 0;
  while (n < r->count && CMSG_LEN((n + 1) * sizeof(int)) <= capacity) {
    int fd = __c_free_fd(0);
    if (fd < 0) {
      break;
    }
    __c_slots[fd].description = r->items[n];
    r->items[n]->references++;
    __c_slots[fd].flags = (flags & MSG_CMSG_CLOEXEC) ? FD_CLOEXEC : 0;
    memcpy(data + CMSG_LEN(0) + n * sizeof fd, &fd, sizeof fd);
    n++;
  }
  if (n) {
    struct cmsghdr h = {CMSG_LEN(n * sizeof(int)), SOL_SOCKET, SCM_RIGHTS};
    memcpy(data, &h, sizeof h);
    size_t space = CMSG_SPACE(n * sizeof(int));
    m->msg_controllen = capacity < space ? capacity : space;
  }
  if (n < r->count) {
    m->msg_flags |= MSG_CTRUNC;
  }
  if (!(flags & MSG_PEEK)) {
    __c_rights_discard(r);
  }
  errno = saved;
}

static inline ssize_t sendmsg(int fd, const struct msghdr *m, int flags) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (!m) {
    return __c_path_error(EFAULT);
  }
  struct __c_endpoint *dest;
  if (__c_socket_dest(d, m->msg_name, m->msg_namelen, &dest)) {
    return -1;
  }
  if (flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL | MSG_MORE | MSG_EOR | MSG_DONTROUTE)) {
    return __c_path_error(EOPNOTSUPP);
  }
  struct __c_rights *r = NULL;
  if (__c_rights_collect(m, &r)) {
    return -1;
  }
  ssize_t n = __c_socket_vector_control(d, m->msg_iov, m->msg_iovlen, flags, 1, NULL,
                                        dest, NULL, &r);
  __c_rights_discard(r);
  return n;
}

static inline ssize_t recvmsg(int fd, struct msghdr *m, int flags) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (!m) {
    return __c_path_error(EFAULT);
  }
  if (flags & ~(MSG_DONTWAIT | MSG_PEEK | MSG_WAITALL | MSG_TRUNC | MSG_CMSG_CLOEXEC)) {
    return __c_path_error(EOPNOTSUPP);
  }
  struct __c_rights *r = NULL;
  int result = flags & MSG_CMSG_CLOEXEC;
  struct __c_local_name sender = {0};
  ssize_t n = __c_socket_vector_control(d, m->msg_iov, m->msg_iovlen, flags, 0, &result,
                                        NULL, &sender, &r);
  if (n >= 0) {
    m->msg_flags = result;
    __c_sender_name(&sender, m->msg_name, &m->msg_namelen);
    __c_rights_deliver(m, r, flags);
  }
  return n;
}

static inline int sendmmsg(int fd, const struct mmsghdr *messages, unsigned count,
                           int flags) {
  if (!__c_socket_get(fd)) {
    return -1;
  }
  if (count > IOV_MAX) {
    count = IOV_MAX;
  }
  for (unsigned i = 0; i < count; i++) {
    ssize_t n = sendmsg(fd, &messages[i].msg_hdr, flags);
    if (n < 0) {
      return i ? (int)i : -1;
    }
    /* Bionic declares the input vector const, but the kernel writes msg_len. */
    ((struct mmsghdr *)messages)[i].msg_len = n;
  }
  return count;
}

static inline int recvmmsg(int fd, struct mmsghdr *messages, unsigned count, int flags,
                           const struct timespec *timeout) {
  if (!__c_socket_get(fd)) {
    return -1;
  }
  if (timeout &&
      (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000)) {
    return __c_path_error(EINVAL);
  }
  for (unsigned i = 0; i < count; i++) {
    ssize_t n = recvmsg(fd, &messages[i].msg_hdr, flags & ~MSG_WAITFORONE);
    if (n < 0) {
      return i ? (int)i : -1;
    }
    messages[i].msg_len = n;
    if (flags & MSG_WAITFORONE) {
      flags |= MSG_DONTWAIT;
    }
  }
  return count;
}
#endif
