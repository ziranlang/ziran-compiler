#ifndef ZIRAN_C99_STREAM_DESCRIPTORS_H
#define ZIRAN_C99_STREAM_DESCRIPTORS_H

static inline int __c_stream_read(void *cookie, char *data, int length) {
  FILE *f = cookie;
  return (int)read(f->descriptor - 1, data, length);
}

static inline int __c_stream_write(void *cookie, const char *data, int length) {
  FILE *f = cookie;
  return (int)write(f->descriptor - 1, data, length);
}

static inline long __c_stream_seek(void *cookie, long offset, int origin) {
  FILE *f = cookie;
  return lseek64(f->descriptor - 1, offset, origin);
}

static inline int __c_stream_close(void *cookie) {
  FILE *f = cookie;
  return close(f->descriptor - 1);
}

static inline void __c_stream_bind(FILE *f, int fd) {
  f->descriptor = fd + 1;
  f->cookie = f;
  if (f->readable) {
    f->read_bytes = __c_stream_read;
  }
  if (f->writable) {
    f->write_bytes = __c_stream_write;
  }
  f->seek_bytes = __c_stream_seek;
  f->close_stream = __c_stream_close;
}

static inline int fileno_unlocked(FILE *f) {
  if (f->descriptor) {
    return f->descriptor - 1;
  }
  if (f->channel > 0) {
    return f->channel - 1;
  }
  if (f->fixed || f->publish_length || !f->file) {
    return __c_path_error(EBADF);
  }
  /* An ordinary stream starts with a private cursor. On first exposure,
   * move the cursor to a shared open description so dup and lseek see it. */
  int fd = __c_free_fd(0);
  if (fd < 0) {
    return -1;
  }
  struct __c_description *d = calloc(1, sizeof *d);
  if (!d) {
    return __c_path_error(ENOMEM);
  }
  d->file = f->file;
  d->file->handles++;
  d->offset = f->position;
  d->references = 1;
  d->flags = f->writable ? (f->readable ? O_RDWR : O_WRONLY) : O_RDONLY;
  if (f->append) {
    d->flags |= O_APPEND;
  }
  __c_slots[fd].description = d;
  __c_slots[fd].flags = 0;
  __c_stream_bind(f, fd);
  f->read_index = f->read_count = 0;
  return fd;
}

static inline int fileno(FILE *f) {
  return fileno_unlocked(f);
}

static inline FILE *fdopen(int fd, const char *mode) {
  int op = *mode++;
  if (op != 'r' && op != 'a' && op != 'w') {
    errno = EINVAL;
    return NULL;
  }
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return NULL;
  }
  int update = strchr(mode, '+') != NULL;
  int readable = op == 'r' || update, writable = op != 'r' || update;
  if ((readable && (d->flags & O_ACCMODE) == O_WRONLY) ||
      (writable && (d->flags & O_ACCMODE) == O_RDONLY)) {
    errno = EINVAL;
    return NULL;
  }
  FILE *f = calloc(1, sizeof *f);
  if (!f) {
    errno = ENOMEM;
    return NULL;
  }
  if (setvbuf(f, NULL, _IOFBF, BUFSIZ)) {
    free(f);
    errno = ENOMEM;
    return NULL;
  }
  f->readable = readable;
  f->writable = writable;
  f->append = op == 'a';
  if (f->append) {
    d->flags |= O_APPEND;
  }
  if (strchr(mode, 'e')) {
    __c_slots[fd].flags |= FD_CLOEXEC;
  }
  __c_stream_bind(f, fd);
  return f;
}

static inline int vdprintf(int fd, const char *format, va_list args) {
  if (!__c_get_io_fd(fd)) {
    return -1;
  }
  FILE output = {0};
  char buffer[BUFSIZ];
  output.writable = 1;
  output.descriptor = fd + 1;
  output.cookie = &output;
  output.write_bytes = __c_stream_write;
  output.buffer = (unsigned char *)buffer;
  output.capacity = sizeof buffer;
  int written = vfprintf(&output, format, args);
  return fflush(&output) == EOF ? -1 : written;
}

static inline int dprintf(int fd, const char *format, ...) {
  va_list args;
  va_start(args, format);
  int written = vdprintf(fd, format, args);
  va_end(args);
  return written;
}
#endif
