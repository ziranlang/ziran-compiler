#ifndef ZIRAN_C99_FILE_LOCKS_H
#define ZIRAN_C99_FILE_LOCKS_H
#define F_ULOCK 0
#define F_LOCK 1
#define F_TLOCK 2
#define F_TEST 3

/* POSIX record locks belong to the process. Closing any descriptor for an
 * inode releases all of its ranges. Endpoints are inclusive and a zero
 * length extends to the largest representable file offset. */
struct __c_range_lock {
  __c_file *file;
  off64_t start, last;
  struct __c_range_lock *next;
};
struct __c_range_lock *__c_ranges;

static inline void __c_drop_ranges(__c_file *file) {
  struct __c_range_lock **p = &__c_ranges;
  while (*p) {
    struct __c_range_lock *r = *p;
    if (r->file == file) {
      *p = r->next;
      free(r);
    } else {
      p = &r->next;
    }
  }
}

static inline int lockf64(int fd, int cmd, off64_t length) {
  if (cmd < F_ULOCK || cmd > F_TEST) {
    return __c_path_error(EINVAL);
  }
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file) {
    return __c_path_error(ENOTSUP);
  }
  off64_t start = d->offset, last = LONG_MAX;
  if (length < 0) {
    if (length < -start) {
      return __c_path_error(EINVAL);
    }
    last = start - 1;
    start += length;
  } else if (length) {
    if (length - 1 > LONG_MAX - start) {
      return __c_path_error(EOVERFLOW);
    }
    last = start + (length - 1);
  }
  /* All descriptors in this image share a process owner. */
  if (cmd == F_TEST) {
    return 0;
  }
  int acquire = cmd != F_ULOCK;
  if (acquire && (d->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EBADF);
  }
  struct __c_range_lock *entry = NULL;
  if (acquire) {
    entry = malloc(sizeof *entry);
    if (!entry) {
      return __c_path_error(ENOLCK);
    }
  }
  struct __c_range_lock **link = &__c_ranges;
  while (*link) {
    struct __c_range_lock *r = *link;
    if (r->file != d->file || r->last < start || r->start > last) {
      link = &r->next;
      continue;
    }
    if (acquire) {
      if (r->start < start) {
        start = r->start;
      }
      if (r->last > last) {
        last = r->last;
      }
    } else if (r->start < start) {
      if (r->last > last) {
        struct __c_range_lock *tail = malloc(sizeof *tail);
        if (!tail) {
          return __c_path_error(ENOLCK);
        }
        *tail = *r;
        tail->start = last + 1;
        r->next = tail;
      }
      r->last = start - 1;
      link = &r->next;
      continue;
    } else if (r->last > last) {
      r->start = last + 1;
      link = &r->next;
      continue;
    }
    *link = r->next;
    free(r);
  }
  if (entry) {
    entry->file = d->file;
    entry->start = start;
    entry->last = last;
    entry->next = __c_ranges;
    __c_ranges = entry;
  }
  return 0;
}

static inline int lockf(int fd, int cmd, off_t length) {
  return lockf64(fd, cmd, length);
}
#endif
