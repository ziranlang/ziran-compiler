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
  if (m->msg_controllen ||
      (flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL | MSG_MORE | MSG_EOR | MSG_DONTROUTE))) {
    return __c_path_error(EOPNOTSUPP);
  }
  return __c_socket_vector(d, m->msg_iov, m->msg_iovlen, flags, 1, NULL, dest, NULL);
}

static inline ssize_t recvmsg(int fd, struct msghdr *m, int flags) {
  struct __c_description *d = __c_socket_get(fd);
  if (!d) {
    return -1;
  }
  if (!m) {
    return __c_path_error(EFAULT);
  }
  if (flags & ~(MSG_DONTWAIT | MSG_PEEK | MSG_WAITALL | MSG_TRUNC)) {
    return __c_path_error(EOPNOTSUPP);
  }
  int result = 0;
  struct __c_local_name sender = {0};
  ssize_t n =
      __c_socket_vector(d, m->msg_iov, m->msg_iovlen, flags, 0, &result, NULL, &sender);
  if (n >= 0) {
    m->msg_flags = result;
    __c_sender_name(&sender, m->msg_name, &m->msg_namelen);
    m->msg_controllen = 0;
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
