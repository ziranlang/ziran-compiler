#ifndef ZIRAN_C99_LIBC_SYS_UIO_H
#define ZIRAN_C99_LIBC_SYS_UIO_H
#include <fcntl.h>

#include <__iovec.h>

static inline ssize_t __c_vector_io(int fd, const struct iovec *list, int count,
                                    off64_t offset, int positioned, int writing) {
  if (count < 0 || count > IOV_MAX || (positioned && offset < 0)) {
    return __c_path_error(EINVAL);
  }
  struct __c_description *d = __c_get_fd(fd);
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
  struct __c_description *d = __c_get_fd(fd);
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
#endif
