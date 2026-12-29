#ifndef ZIRAN_C99_FIFO_H
#define ZIRAN_C99_FIFO_H

/* The first open retains the inode for the queue. A duplicate descriptor
 * shares its description and never adds another reader or writer. */
static inline int __c_fifo_open(__c_file *file, int flags) {
  struct __c_endpoint *e = file->fifo;
  int access = flags & O_ACCMODE;
  if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR) {
    return __c_path_error(EINVAL);
  }
  if (access == O_WRONLY && (!e || !e->reader)) {
    return __c_path_error((flags & O_NONBLOCK) ? ENXIO : ENOTSUP);
  }
  if (access == O_RDONLY && !(flags & O_NONBLOCK) && (!e || !e->writer)) {
    return __c_path_error(ENOTSUP);
  }
  if (!e) {
    e = calloc(1, sizeof *e);
    if (!e) {
      return __c_path_error(ENOMEM);
    }
    e->capacity = __C_PIPE_SIZE;
    e->bytes = malloc(e->capacity);
    if (!e->bytes) {
      free(e);
      return __c_path_error(ENOMEM);
    }
    e->kind = __C_PIPE;
    e->readable = e->writable = 1;
  }
  int fd = __c_endpoint_fd(e, flags & ~(O_CREAT | O_EXCL | O_TRUNC | O_NOCTTY));
  if (fd < 0) {
    if (!file->fifo) {
      free(e->bytes);
      free(e);
    }
    return -1;
  }
  if (!file->fifo) {
    file->fifo = e;
    e->fifo = file;
    file->handles++;
  }
  if (access != O_WRONLY) {
    if (!e->reader) {
      e->writable++;
    }
    e->reader++;
    /* A reader opened after the previous writer closed must not inherit
     * that hangup. Wait for a subsequent writer to arrive and depart. */
    if (!e->writer) {
      __c_slots[fd].description->fifo_epoch = e->fifo_epoch;
    }
  }
  if (access != O_RDONLY) {
    if (!e->writer) {
      e->fifo_epoch++;
    }
    e->writer++;
  }
  return fd;
}
#endif
