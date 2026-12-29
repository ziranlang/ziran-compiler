#ifndef ZIRAN_C99_LIBC_FD_IO_H
#define ZIRAN_C99_LIBC_FD_IO_H
#include <__page_state.h>

/* Positioned operations select a byte range without moving the shared offset.
 * Only sequential operations on the original channels reach the stream
 * provider. */
static inline ssize_t __c_fd_read(int fd, void *buffer, size_t size, off64_t offset,
                                  int positioned) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d || (d->flags & O_ACCMODE) == O_WRONLY) {
    return __c_path_error(EBADF);
  }
  if (size > INT_MAX || (positioned && offset < 0)) {
    return __c_path_error(EINVAL);
  }
  if (__c_mappings && !__c_page_span(buffer, size, 1, 0)) {
    return __c_path_error(EFAULT);
  }
  if (!d->file) {
    if (positioned) {
      return __c_path_error(ESPIPE);
    }
    if (d->terminal) {
      return __c_port_read(d->terminal, 14, buffer, size);
    }
    if (d->endpoint) {
      return __c_endpoint_read(d, buffer, size);
    }
    unsigned char *out = buffer;
    size_t n = 0;
    while (n < size) {
      int byte = __zxv_c_stream(0, 0);
      if (byte == EOF) {
        break;
      }
      out[n++] = (unsigned char)byte;
    }
    return (ssize_t)n;
  }
  if (d->file->directory) {
    return __c_path_error(EISDIR);
  }
  if (!positioned) {
    offset = d->offset;
  }
  if (!size || offset >= d->file->length) {
    return 0;
  }
  size_t start = (size_t)offset;
  if (size > d->file->length - start) {
    size = d->file->length - start;
  }
  memcpy(buffer, d->file->data + start, size);
  if (!positioned) {
    d->offset += size;
  }
  d->file->accessed = __c_file_time();
  d->file->accessed_ns = 0;
  __c_file_event(d->file, d->file->name, __C_IN_ACCESS, 0);
  return (ssize_t)size;
}

static inline ssize_t __c_fd_write(int fd, const void *buffer, size_t size,
                                   off64_t offset, int positioned) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d || (d->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EBADF);
  }
  if (size > INT_MAX || (positioned && offset < 0)) {
    return __c_path_error(EINVAL);
  }
  if (__c_mappings && !__c_page_span(buffer, size, 0, 0)) {
    return __c_path_error(EFAULT);
  }
  if (!d->file) {
    if (positioned) {
      return __c_path_error(ESPIPE);
    }
    if (d->terminal) {
      return __c_port_send(d->terminal, 15, 0, buffer, size);
    }
    if (d->endpoint) {
      return __c_endpoint_write(d, buffer, size);
    }
    const unsigned char *bytes = buffer;
    for (size_t i = 0; i < size; i++) {
      if (__zxv_c_stream(d->channel - 1, bytes[i]) == EOF) {
        return i ? (ssize_t)i : __c_path_error(EIO);
      }
    }
    /* Descriptor writes bypass the guest FILE buffer. Finish the host
     * channel write now, even when the program will terminate via _exit. */
    if (size && __zxv_c_stream(d->channel - 1, EOF)) {
      return __c_path_error(EIO);
    }
    return (ssize_t)size;
  }
  if (!size) {
    return 0;
  }
  if (!positioned) {
    offset = d->offset;
  }
  if (d->file->seals & (F_SEAL_WRITE | F_SEAL_FUTURE_WRITE)) {
    return __c_path_error(EPERM);
  }
  if (d->flags & O_APPEND) {
    offset = d->file->length;
  }
  if (offset > INT_MAX - (off64_t)size) {
    return __c_path_error(EFBIG);
  }
  off64_t end = offset + size;
  if (end > d->file->length && __c_resize_file(d->file, end)) {
    return -1;
  }
  memmove(d->file->data + (size_t)offset, buffer, size);
  if (!positioned) {
    d->offset = end;
  }
  d->file->modified = d->file->changed = __c_file_time();
  d->file->modified_ns = 0;
  __c_file_event(d->file, d->file->name, __C_IN_MODIFY, 0);
  return (ssize_t)size;
}

static inline ssize_t read(int fd, void *buffer, size_t size) {
  return __c_fd_read(fd, buffer, size, 0, 0);
}

static inline ssize_t write(int fd, const void *buffer, size_t size) {
  return __c_fd_write(fd, buffer, size, 0, 0);
}

static inline ssize_t pread64(int fd, void *buffer, size_t size, off64_t offset) {
  return __c_fd_read(fd, buffer, size, offset, 1);
}

static inline ssize_t pread(int fd, void *buffer, size_t size, off_t offset) {
  return pread64(fd, buffer, size, offset);
}

static inline ssize_t pwrite64(int fd, const void *buffer, size_t size,
                               off64_t offset) {
  return __c_fd_write(fd, buffer, size, offset, 1);
}

static inline ssize_t pwrite(int fd, const void *buffer, size_t size, off_t offset) {
  return pwrite64(fd, buffer, size, offset);
}

static inline void __c_check_io_size(size_t size, size_t capacity) {
  if (size > INT_MAX || size > capacity) {
    abort();
  }
}

static inline ssize_t __read_chk(int fd, void *buffer, size_t size, size_t capacity) {
  __c_check_io_size(size, capacity);
  return read(fd, buffer, size);
}

static inline ssize_t __write_chk(int fd, const void *buffer, size_t size,
                                  size_t capacity) {
  __c_check_io_size(size, capacity);
  return write(fd, buffer, size);
}

static inline ssize_t __pread64_chk(int fd, void *buffer, size_t size, off64_t offset,
                                    size_t capacity) {
  __c_check_io_size(size, capacity);
  return pread64(fd, buffer, size, offset);
}

static inline ssize_t __pread_chk(int fd, void *buffer, size_t size, off_t offset,
                                  size_t capacity) {
  return __pread64_chk(fd, buffer, size, offset, capacity);
}

static inline ssize_t __pwrite64_chk(int fd, const void *buffer, size_t size,
                                     off64_t offset, size_t capacity) {
  __c_check_io_size(size, capacity);
  return pwrite64(fd, buffer, size, offset);
}

static inline ssize_t __pwrite_chk(int fd, const void *buffer, size_t size,
                                   off_t offset, size_t capacity) {
  return __pwrite64_chk(fd, buffer, size, offset, capacity);
}
#endif
