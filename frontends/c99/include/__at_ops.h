#ifndef ZIRAN_C99_LIBC_AT_OPS_H
#define ZIRAN_C99_LIBC_AT_OPS_H

static inline __c_file *__c_metadata_fd(int fd, int allow_path) {
  struct __c_description *d = allow_path ? __c_get_fd(fd) : __c_get_io_fd(fd);
  if (!d) {
    return NULL;
  }
  __c_file *file = d->endpoint ? d->endpoint->fifo : d->file;
  if (!file) {
    errno = ENOTSUP;
  }
  return file;
}

static inline __c_file *__c_metadata_at(int fd, const char *path, int flags) {
  if (!path || !*path) {
    if (flags & AT_EMPTY_PATH) {
      return fd == AT_FDCWD ? __c_find_path(".", 1) : __c_metadata_fd(fd, 1);
    }
    errno = path ? ENOENT : EFAULT;
    return NULL;
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? __c_find_path(path, !(flags & AT_SYMLINK_NOFOLLOW)) : NULL;
}

/* Resolve directory handles independently. A symlink stores its target
 * verbatim, whereas a hard link adds a name for a particular inode. */
static inline int unlinkat(int fd, const char *path, int flags) {
  if (flags & ~AT_REMOVEDIR) {
    return __c_path_error(EINVAL);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  if (!path) {
    return -1;
  }
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, 0) || __c_writable_parent(name)) {
    return -1;
  }
  return flags ? rmdir(name) : unlink(name);
}

static inline int symlinkat(const char *target, int fd, const char *path) {
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? symlink(target, path) : -1;
}

static inline ssize_t readlinkat(int fd, const char *path, char *buffer, size_t size) {
  if (!*path && fd != AT_FDCWD) {
    struct __c_description *d = __c_get_fd(fd);
    if (!d) {
      return -1;
    }
    if (!size) {
      return __c_path_error(EINVAL);
    }
    if (!d->file || !d->file->symlink) {
      return __c_path_error(ENOENT);
    }
    return __c_link_text(d->file, buffer, size);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? readlink(path, buffer, size) : -1;
}

static inline ssize_t __readlinkat_chk(int fd, const char *path, char *buffer,
                                       size_t size, size_t capacity) {
  __c_check_io_size(size, capacity);
  return readlinkat(fd, path, buffer, size);
}

static inline int linkat(int from, const char *target, int to, const char *path,
                         int flags) {
  if (flags & ~(AT_SYMLINK_FOLLOW | AT_EMPTY_PATH)) {
    return __c_path_error(EINVAL);
  }
  char a[FILENAME_MAX], b[FILENAME_MAX], resolved[FILENAME_MAX];
  if (!*target && (flags & AT_EMPTY_PATH)) {
    __c_file *file = __c_metadata_at(from, target, flags);
    if (!file) {
      return -1;
    }
    /* Only a fresh, nonexclusive O_TMPFILE can gain its first link. */
    if (!file->name && !file->aliases && !file->tmp_linkable) {
      return __c_path_error(ENOENT);
    }
    path = __c_at_path(to, path, b);
    return path ? __c_link_inode(NULL, path, 0, file) : -1;
  }
  target = __c_at_path(from, target, a);
  if (!target) {
    return -1;
  }
  if (flags & AT_SYMLINK_FOLLOW) {
    if (__c_path_name(target, resolved, 1)) {
      return -1;
    }
    target = resolved;
  }
  path = __c_at_path(to, path, b);
  return path ? link(target, path) : -1;
}

static inline int faccessat(int fd, const char *path, int mode, int flags) {
  if (flags & ~(AT_EACCESS | AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) {
    return __c_path_error(EINVAL);
  }
  if (mode & ~7) {
    return __c_path_error(EINVAL);
  }
  __c_file *file = __c_metadata_at(fd, path, flags);
  return file ? __c_access_file(file, mode) : -1;
}

#define RENAME_NOREPLACE 1U
#define RENAME_EXCHANGE 2U
#define RENAME_WHITEOUT 4U

static inline int renameat2(int from, const char *source, int to,
                            const char *destination, unsigned flags) {
  if ((flags & ~(RENAME_NOREPLACE | RENAME_EXCHANGE | RENAME_WHITEOUT)) ||
      ((flags & RENAME_EXCHANGE) && flags != RENAME_EXCHANGE)) {
    return __c_path_error(EINVAL);
  }
  if (flags & RENAME_WHITEOUT) {
    /* The image namespace has no overlay filesystem or whiteout nodes. */
    return __c_path_error(EOPNOTSUPP);
  }
  char a[FILENAME_MAX], b[FILENAME_MAX], src[FILENAME_MAX], dst[FILENAME_MAX];
  source = __c_at_path(from, source, a);
  if (!source || __c_path_name(source, src, 0)) {
    return -1;
  }
  __c_file *file = __c_at(src);
  if (!file) {
    return __c_path_error(ENOENT);
  }
  destination = __c_at_path(to, destination, b);
  if (!destination || __c_path_name(destination, dst, 0)) {
    return -1;
  }
  if (file == &__c_root || !strcmp(dst, "/")) {
    return __c_path_error(EBUSY);
  }
  if (__c_writable_parent(src) || __c_writable_parent(dst)) {
    return -1;
  }
  if (__c_below(dst, src)) {
    return __c_path_error(EINVAL);
  }
  __c_file *existing = __c_at(dst);
  if (flags & RENAME_EXCHANGE) {
    if (!existing) {
      return __c_path_error(ENOENT);
    }
    if (__c_below(src, dst)) {
      return __c_path_error(EINVAL);
    }
    return __c_move_names(src, dst, 1) ? __c_path_error(ENOMEM) : 0;
  }
  if (existing && (flags & RENAME_NOREPLACE)) {
    return __c_path_error(EEXIST);
  }
  if (existing && existing->directory != file->directory) {
    return __c_path_error(existing->directory ? EISDIR : ENOTDIR);
  }
  if (existing && existing->directory && existing != file) {
    for (__c_file *p = __c_files; p; p = p->next) {
      if (__c_below(p->name, dst)) {
        return __c_path_error(ENOTEMPTY);
      }
    }
  }
  return __c_move_names(src, dst, 0) ? __c_path_error(ENOMEM) : 0;
}

static inline int renameat(int from, const char *source, int to,
                           const char *destination) {
  return renameat2(from, source, to, destination, 0);
}
#endif
