#ifndef ZIRAN_C99_SPLICE_H
#define ZIRAN_C99_SPLICE_H
#include <__iovec.h>

#define SPLICE_F_MOVE 1
#define SPLICE_F_NONBLOCK 2
#define SPLICE_F_MORE 4
#define SPLICE_F_GIFT 8

static inline struct __c_endpoint *__c_pipe_end(struct __c_description *d) {
  return d->endpoint && d->endpoint->kind == __C_PIPE ? d->endpoint : NULL;
}

static inline int __c_pipe_wait(struct __c_description *d, unsigned flags) {
  return (flags & SPLICE_F_NONBLOCK) ? __c_path_error(EAGAIN) : __c_would_wait(d);
}

/* Commit the input cursor only for bytes accepted by the output. A tee
 * leaves the source untouched, including its write-readiness generation. */
static inline ssize_t __c_splice(int in, off64_t *from, int out, off64_t *to,
                                 size_t length, unsigned flags, int duplicate) {
  if (flags & ~15U) {
    return __c_path_error(EINVAL);
  }
  if (!length) {
    return 0;
  }
  struct __c_description *src = __c_get_io_fd(in), *dst = __c_get_io_fd(out);
  if (!src || !dst || (src->flags & O_ACCMODE) == O_WRONLY ||
      (dst->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EBADF);
  }
  struct __c_endpoint *a = __c_pipe_end(src), *b = __c_pipe_end(dst);
  if ((a && from) || (b && to)) {
    return __c_path_error(ESPIPE);
  }
  if (a == b || (duplicate && (!a || !b)) || (!a && !src->file) || (!b && !dst->file) ||
      (!b && (dst->flags & O_APPEND))) {
    return __c_path_error(EINVAL);
  }
  if (a && !a->length) {
    return a->writer ? __c_pipe_wait(src, flags) : 0;
  }
  if (b) {
    if (!b->reader) {
      raise(SIGPIPE);
      return __c_path_error(EPIPE);
    }
    size_t space = __C_PIPE_SIZE - b->length;
    if (!space) {
      return __c_pipe_wait(dst, flags);
    }
    if (length > space) {
      length = space;
    }
  }
  if (!a) {
    off64_t offset = from ? *from : src->offset;
    struct __c_pipe_span *span = malloc(sizeof *span);
    if (!span) {
      return __c_path_error(ENOMEM);
    }
    ssize_t n = __c_transfer(in, from, out, NULL, length, 0);
    if (n > 0) {
      __c_pipe_attach(b, span, src->file, offset, n);
    } else {
      free(span);
    }
    return n;
  }
  if (length > a->length) {
    length = a->length;
  }
  if (!b && to && *to < 0) {
    return __c_path_error(EINVAL);
  }
  size_t total = 0;
  while (total < length) {
    size_t chunk = length - total;
    struct __c_pipe_span *span = __c_pipe_chunk(a, total, &chunk);
    if (!chunk) {
      break;
    }
    unsigned char *data = __c_pipe_data(a, span, total);
    struct __c_pipe_span *copy = NULL;
    size_t offset = span ? span->offset + (total - span->start) : 0;
    if (span && b) {
      copy = malloc(sizeof *copy);
      if (!copy) {
        if (total) {
          break;
        }
        return __c_path_error(ENOMEM);
      }
    }
    if (span && span->file == dst->file) {
      /* A forward overlapping write changes bytes not yet read from the
       * inode. Stage only the nonoverlapping prefix, then read it again at
       * the new cursor. Staging also protects against a growing file. */
      size_t dest = to ? *to : dst->offset;
      if (dest > offset && dest - offset < chunk) {
        chunk = dest - offset;
      }
      unsigned char *saved = a->bytes + (a->start + total) % __C_PIPE_SIZE;
      memcpy(saved, data, chunk);
      data = saved;
    }
    ssize_t n = __c_fd_write(out, data, chunk, to ? *to : 0, to != NULL);
    if (copy) {
      if (n > 0) {
        __c_pipe_attach(b, copy, span->file, offset, n);
      } else {
        free(copy);
      }
    }
    if (n < 0 && !total) {
      return -1;
    }
    if (n <= 0) {
      break;
    }
    if (to) {
      *to += n;
    }
    total += n;
    if ((size_t)n < chunk) {
      break;
    }
  }
  if (!duplicate && total) {
    __c_pipe_consume(a, total);
  }
  return (ssize_t)total;
}

static inline ssize_t splice(int in, off64_t *from, int out, off64_t *to, size_t length,
                             unsigned flags) {
  return __c_splice(in, from, out, to, length, flags, 0);
}

static inline ssize_t tee(int in, int out, size_t length, unsigned flags) {
  return __c_splice(in, NULL, out, NULL, length, flags, 1);
}

/* The image has no kernel pages to pin. Transfer the visible bytes of the
 * vectors in order and leave the unconsumed portion of the last one alone. */
static inline ssize_t vmsplice(int fd, const struct iovec *v, size_t count,
                               unsigned flags) {
  if (count > IOV_MAX || (flags & ~15U)) {
    return __c_path_error(EINVAL);
  }
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  struct __c_endpoint *e = __c_pipe_end(d);
  if (!e) {
    return __c_path_error(EBADF);
  }
  int writing = (d->flags & O_ACCMODE) == O_WRONLY;
  size_t total = 0;
  for (size_t i = 0; i < count; i++) {
    size_t size = v[i].iov_len;
    if (!size) {
      continue;
    }
    size_t space = writing ? __C_PIPE_SIZE - e->length : e->length;
    if (!space) {
      if (total || (!writing && !e->writer)) {
        break;
      }
      return __c_pipe_wait(d, flags);
    }
    if (!v[i].iov_base) {
      return total ? (ssize_t)total : __c_path_error(EFAULT);
    }
    if (size > space) {
      size = space;
    }
    ssize_t n = writing ? __c_endpoint_write(d, v[i].iov_base, size)
                        : __c_endpoint_read(d, v[i].iov_base, size);
    if (n < 0) {
      return total ? (ssize_t)total : -1;
    }
    total += n;
    if ((size_t)n < v[i].iov_len) {
      break;
    }
  }
  return (ssize_t)total;
}
#endif
