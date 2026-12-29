#ifndef ZIRAN_C99_LIBC_FD_SPACE_H
#define ZIRAN_C99_LIBC_FD_SPACE_H

#define POSIX_FADV_NORMAL 0
#define POSIX_FADV_RANDOM 1
#define POSIX_FADV_SEQUENTIAL 2
#define POSIX_FADV_WILLNEED 3
#define POSIX_FADV_DONTNEED 4
#define POSIX_FADV_NOREUSE 5
#define FALLOC_FL_KEEP_SIZE 1
#define FALLOC_FL_PUNCH_HOLE 2
#define FALLOC_FL_ZERO_RANGE 16

/* Image files are always resident. Advice has no effect on the data and
 * descriptor writes are already visible to every handle of the inode. */
static inline int posix_fadvise64(int fd, off64_t offset, off64_t length, int advice) {
  int saved = errno;
  struct __c_description *d = __c_get_io_fd(fd);
  errno = saved;
  if (!d) {
    return EBADF;
  }
  if (!d->file) {
    return ESPIPE;
  }
  if (offset < 0 || length < 0 || advice < POSIX_FADV_NORMAL ||
      advice > POSIX_FADV_NOREUSE) {
    return EINVAL;
  }
  return 0;
}

/* Bionic's i686 syscall entry uses -1 and errno for failures. */
static inline int __fadvise64(int fd, off64_t offset, off64_t length, int advice) {
  int error = posix_fadvise64(fd, offset, length, advice);
  return error ? __c_path_error(error) : 0;
}

static inline int posix_fadvise(int fd, off_t offset, off_t length, int advice) {
  return posix_fadvise64(fd, offset, length, advice);
}

static inline int fsync(int fd) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  return d->file ? 0 : __c_path_error(EINVAL);
}

static inline int fdatasync(int fd) {
  return fsync(fd);
}

static inline int isatty(int fd) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (d && d->terminal) {
    return 1;
  }
  if (d) {
    errno = ENOTTY;
  }
  return 0;
}

static inline int fallocate64(int fd, int mode, off64_t offset, off64_t length) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (offset < 0 || length <= 0) {
    return __c_path_error(EINVAL);
  }
  int keep = mode & FALLOC_FL_KEEP_SIZE;
  int operation = mode & ~FALLOC_FL_KEEP_SIZE;
  if (operation && operation != FALLOC_FL_ZERO_RANGE &&
      !(keep && operation == FALLOC_FL_PUNCH_HOLE)) {
    return __c_path_error(EOPNOTSUPP);
  }
  if ((d->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EBADF);
  }
  __c_file *file = d->file;
  if (!file) {
    return __c_path_error(ESPIPE);
  }
  if (length > 2147483647L - offset) {
    return __c_path_error(EFBIG);
  }
  if (file->memfd && operation == FALLOC_FL_ZERO_RANGE) {
    return __c_path_error(EOPNOTSUPP);
  }
  if (operation == FALLOC_FL_PUNCH_HOLE &&
      (file->seals & (F_SEAL_WRITE | F_SEAL_FUTURE_WRITE))) {
    return __c_path_error(EPERM);
  }
  off64_t end = offset + length;
  if (operation != FALLOC_FL_PUNCH_HOLE && (size_t)end > file->length) {
    if (keep ? __c_reserve_file(file, end) : __c_resize_file(file, end)) {
      return -1;
    }
  }
  /* A punched hole reads as zeros. Never grow a file to punch a hole or
   * clear bytes outside the logical size of a keep-size allocation. */
  if (operation && (size_t)offset < file->length) {
    size_t stop = (size_t)end < file->length ? (size_t)end : file->length;
    memset(file->data + offset, 0, stop - (size_t)offset);
    file->modified = file->changed = __c_file_time();
    file->modified_ns = 0;
  }
  return 0;
}

static inline int fallocate(int fd, int mode, off_t offset, off_t length) {
  return fallocate64(fd, mode, offset, length);
}

static inline int posix_fallocate64(int fd, off64_t offset, off64_t length) {
  int saved = errno;
  int error = fallocate64(fd, 0, offset, length) ? errno : 0;
  errno = saved;
  return error;
}

static inline int posix_fallocate(int fd, off_t offset, off_t length) {
  return posix_fallocate64(fd, offset, length);
}
#endif
