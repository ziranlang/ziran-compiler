#ifndef ZIRAN_C99_LIBC_FD_TRANSFER_H
#define ZIRAN_C99_LIBC_FD_TRANSFER_H
#include <linux/close_range.h>

/* The image has one descriptor table, already private to this execution. */
static inline int close_range(unsigned first, unsigned last, int flags) {
  if (first > last || (flags & ~(CLOSE_RANGE_CLOEXEC | CLOSE_RANGE_UNSHARE))) {
    return __c_path_error(EINVAL);
  }
  __c_fd_init();
  for (unsigned fd = first; fd < __C_FD_LIMIT && fd <= last; fd++) {
    if (__c_slots[fd].description) {
      if (flags & CLOSE_RANGE_CLOEXEC) {
        __c_slots[fd].flags |= FD_CLOEXEC;
      } else {
        __c_close_fd(fd);
      }
    }
  }
  return 0;
}

/* Explicit offsets are in/out parameters. Missing offsets select the shared
 * open file description, including when it has other descriptor aliases. */
static inline ssize_t __c_transfer(int in, off64_t *from, int out, off64_t *to,
                                   size_t count, int copy) {
  struct __c_description *src = __c_get_io_fd(in);
  struct __c_description *dst = __c_get_io_fd(out);
  if (!src || !dst || (src->flags & O_ACCMODE) == O_WRONLY ||
      (dst->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EBADF);
  }
  if (dst->flags & O_APPEND) {
    return __c_path_error(copy ? EBADF : EINVAL);
  }
  if (!src->file || (copy && !dst->file)) {
    return __c_path_error(EINVAL);
  }
  if (src->file->directory) {
    return __c_path_error(copy ? EISDIR : EINVAL);
  }
  off64_t a = from ? *from : src->offset;
  off64_t b = to ? *to : dst->offset;
  if (a < 0 || b < 0) {
    return __c_path_error(EINVAL);
  }
  if (!count || a >= (off64_t)src->file->length) {
    return 0;
  }
  size_t available = src->file->length - (size_t)a;
  if (count > available) {
    count = available;
  }
  if (count > 0x7ffff000U) {
    count = 0x7ffff000U;
  }
  if (src->file == dst->file) {
    if (copy && (a > b ? a - b : b - a) < (off64_t)count) {
      return __c_path_error(EINVAL);
    }
    /* Reserve before taking the source pointer. Extending the destination
     * can relocate the shared inode buffer, even via a different hard link. */
    if (b > INT_MAX - (off64_t)count) {
      return __c_path_error(EFBIG);
    }
    if (__c_reserve_file(dst->file, b + (off64_t)count)) {
      return -1;
    }
  }
  ssize_t done = __c_fd_write(out, src->file->data + a, count, b, to != NULL);
  if (done > 0) {
    if (from) {
      *from = a + done;
    } else {
      src->offset = a + done;
    }
    if (to) {
      *to = b + done;
    }
    src->file->accessed = __c_file_time();
    src->file->accessed_ns = 0;
  }
  return done;
}

static inline ssize_t copy_file_range(int in, off64_t *from, int out, off64_t *to,
                                      size_t count, unsigned flags) {
  if (flags) {
    return __c_path_error(EINVAL);
  }
  return __c_transfer(in, from, out, to, count, 1);
}

#define SYNC_FILE_RANGE_WAIT_BEFORE 1
#define SYNC_FILE_RANGE_WRITE 2
#define SYNC_FILE_RANGE_WAIT_AFTER 4

static inline int sync_file_range(int fd, off64_t offset, off64_t length,
                                  unsigned flags) {
  if ((flags & ~7U) || offset < 0 || length < 0 || offset > LONG_MAX - length) {
    return __c_path_error(EINVAL);
  }
  return fsync(fd);
}

static inline ssize_t readahead(int fd, off64_t offset, size_t length) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d || (d->flags & O_ACCMODE) == O_WRONLY) {
    return __c_path_error(EBADF);
  }
  if (!d->file || d->file->directory) {
    return __c_path_error(EINVAL);
  }
  return 0;
}
#endif
