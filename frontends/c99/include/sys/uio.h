#ifndef ZIRAN_C99_LIBC_SYS_UIO_H
#define ZIRAN_C99_LIBC_SYS_UIO_H
#include <fcntl.h>

#include <__iovec.h>

static inline ssize_t __c_vector_io(int fd, const struct iovec *list, int count,
                                    off64_t offset, int positioned, int writing) {
  if (count < 0 || count > IOV_MAX || (positioned && offset < 0)) {
    return __c_path_error(EINVAL);
  }
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if ((d->flags & O_ACCMODE) == (writing ? O_RDONLY : O_WRONLY)) {
    return __c_path_error(EBADF);
  }
  if (positioned && !d->file) {
    return __c_path_error(ESPIPE);
  }
  size_t length = 0;
  for (int i = 0; i < count; ++i) {
    if (list[i].iov_len > INT_MAX - length) {
      return __c_path_error(EINVAL);
    }
    length += list[i].iov_len;
  }
  if (positioned && offset > LONG_MAX - (off64_t)length) {
    return __c_path_error(EINVAL);
  }
  if (d->endpoint && d->endpoint->socket) {
    if (!count) {
      return 0;
    }
    return __c_socket_vector(d, list, count, 0, writing, NULL, NULL, NULL);
  }
  ssize_t total = 0;
  for (int i = 0; i < count; ++i) {
    size_t n = list[i].iov_len;
    if (!n) {
      continue;
    }
    void *bytes = list[i].iov_base;
    ssize_t done = writing ? __c_fd_write(fd, bytes, n, offset + total, positioned)
                           : __c_fd_read(fd, bytes, n, offset + total, positioned);
    if (done < 0) {
      return total ? total : -1;
    }
    total += done;
    if ((size_t)done < n) {
      break;
    }
  }
  return total;
}

static inline ssize_t readv(int fd, const struct iovec *list, int count) {
  return __c_vector_io(fd, list, count, 0, 0, 0);
}

static inline ssize_t writev(int fd, const struct iovec *list, int count) {
  return __c_vector_io(fd, list, count, 0, 0, 1);
}

static inline ssize_t preadv64(int fd, const struct iovec *list, int count,
                               off64_t offset) {
  return __c_vector_io(fd, list, count, offset, 1, 0);
}

static inline ssize_t pwritev64(int fd, const struct iovec *list, int count,
                                off64_t offset) {
  return __c_vector_io(fd, list, count, offset, 1, 1);
}

static inline ssize_t preadv(int fd, const struct iovec *list, int count,
                             off_t offset) {
  return preadv64(fd, list, count, offset);
}

static inline ssize_t pwritev(int fd, const struct iovec *list, int count,
                              off_t offset) {
  return pwritev64(fd, list, count, offset);
}

#include <linux/fs.h>

static inline ssize_t __c_vector_io2(int fd, const struct iovec *list, int count,
                                     off64_t offset, int flags, int writing) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (offset < -1) {
    return __c_path_error(EINVAL);
  }
  if (flags & ~(RWF_HIPRI | RWF_DSYNC | RWF_SYNC | RWF_APPEND)) {
    return __c_path_error(EOPNOTSUPP);
  }
  if (writing && (flags & RWF_APPEND) && d->file) {
    off64_t end = d->file->length;
    ssize_t result = __c_vector_io(fd, list, count, end, 1, 1);
    if (result > 0 && offset == -1) {
      d->offset = end + result;
    }
    return result;
  }
  return __c_vector_io(fd, list, count, offset == -1 ? 0 : offset, offset != -1,
                       writing);
}

static inline ssize_t preadv2(int fd, const struct iovec *list, int count, off_t offset,
                              int flags) {
  return __c_vector_io2(fd, list, count, offset, flags, 0);
}

static inline ssize_t pwritev2(int fd, const struct iovec *list, int count,
                               off_t offset, int flags) {
  return __c_vector_io2(fd, list, count, offset, flags, 1);
}

static inline ssize_t preadv64v2(int fd, const struct iovec *list, int count,
                                 off64_t offset, int flags) {
  return __c_vector_io2(fd, list, count, offset, flags, 0);
}

static inline ssize_t pwritev64v2(int fd, const struct iovec *list, int count,
                                  off64_t offset, int flags) {
  return __c_vector_io2(fd, list, count, offset, flags, 1);
}

#include <__identity.h>
#include <__page_state.h>
#include <__sysconf.h>

/* Import the vector tables before writing any bytes. In particular, a
 * destination in the caller's own memory can overlap either table. */
static inline int __c_vm_import(const struct iovec *list, unsigned long count,
                                struct iovec **out) {
  if (count > IOV_MAX) {
    return __c_path_error(EINVAL);
  }
  if (!count) {
    return 0;
  }
  size_t bytes = count * sizeof *list;
  if (!list || !__c_page_span(list, bytes, 0, 0)) {
    return __c_path_error(EFAULT);
  }
  struct iovec *copy = malloc(bytes);
  if (!copy) {
    return __c_path_error(ENOMEM);
  }
  *out = copy;
  memcpy(copy, (const void *)__c_page_span(list, bytes, 0, 1), bytes);
  int nonempty = 0;
  for (unsigned long i = 0; i < count; ++i) {
    if (copy[i].iov_len > INT_MAX) {
      return __c_path_error(EINVAL);
    }
    if (copy[i].iov_len) {
      nonempty = 1;
    }
  }
  return nonempty;
}

/* Stop at the first inaccessible page on either side. Resolve shared views
 * only after both spans are valid, so a failed write cannot touch its target. */
static inline ssize_t __c_vm_copy(struct iovec *src, unsigned long ns,
                                  struct iovec *dst, unsigned long nd) {
  size_t page = getpagesize();
  size_t total = 0;
  while (ns && nd && total < INT_MAX) {
    if (!src->iov_len) {
      ++src;
      --ns;
      continue;
    }
    if (!dst->iov_len) {
      ++dst;
      --nd;
      continue;
    }
    unsigned char *from = src->iov_base, *to = dst->iov_base;
    size_t length = src->iov_len < dst->iov_len ? src->iov_len : dst->iov_len;
    size_t read_limit = page - (uintptr_t)from % page;
    size_t write_limit = page - (uintptr_t)to % page;
    if (length > read_limit) {
      length = read_limit;
    }
    if (length > write_limit) {
      length = write_limit;
    }
    if (length > INT_MAX - total) {
      length = INT_MAX - total;
    }
    if (!from || !to || !__c_page_span(from, length, 0, 0) ||
        !__c_page_span(to, length, 1, 0)) {
      return total ? (ssize_t)total : __c_path_error(EFAULT);
    }
    memmove((void *)__c_page_span(to, length, 1, 1),
            (const void *)__c_page_span(from, length, 0, 1), length);
    src->iov_base = from + length;
    dst->iov_base = to + length;
    src->iov_len -= length;
    dst->iov_len -= length;
    total += length;
  }
  return total;
}

/* The image owns one address space. Never forward a guest address to a
 * host process or use the host's process_vm system calls. */
static inline ssize_t __c_vm_transfer(pid_t pid, const struct iovec *local,
                                      unsigned long nl, const struct iovec *remote,
                                      unsigned long nr, unsigned long flags,
                                      int writing) {
  if (flags) {
    return __c_path_error(EINVAL);
  }
  struct iovec *l = NULL, *r = NULL;
  ssize_t result = __c_vm_import(local, nl, &l);
  if (result > 0) {
    result = __c_vm_import(remote, nr, &r);
  }
  if (result > 0) {
    if (pid != getpid()) {
      result = __c_path_error(ESRCH);
    } else {
      result = writing ? __c_vm_copy(l, nl, r, nr) : __c_vm_copy(r, nr, l, nl);
    }
  }
  free(r);
  free(l);
  return result;
}

static inline ssize_t process_vm_readv(pid_t pid, const struct iovec *local,
                                       unsigned long nl, const struct iovec *remote,
                                       unsigned long nr, unsigned long flags) {
  return __c_vm_transfer(pid, local, nl, remote, nr, flags, 0);
}

static inline ssize_t process_vm_writev(pid_t pid, const struct iovec *local,
                                        unsigned long nl, const struct iovec *remote,
                                        unsigned long nr, unsigned long flags) {
  return __c_vm_transfer(pid, local, nl, remote, nr, flags, 1);
}
#endif
