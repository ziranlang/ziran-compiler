#ifndef ZIRAN_C99_LIBC_AT_OPS_H
#define ZIRAN_C99_LIBC_AT_OPS_H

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
  return flags ? rmdir(path) : unlink(path);
}

static inline int symlinkat(const char *target, int fd, const char *path) {
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? symlink(target, path) : -1;
}

static inline ssize_t readlinkat(int fd, const char *path, char *buffer, size_t size) {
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
  if (flags & ~AT_SYMLINK_FOLLOW) {
    return __c_path_error(EINVAL);
  }
  char a[FILENAME_MAX], b[FILENAME_MAX], resolved[FILENAME_MAX];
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
  if (flags & ~(AT_EACCESS | AT_SYMLINK_NOFOLLOW)) {
    return __c_path_error(EINVAL);
  }
  if (mode & ~7) {
    return __c_path_error(EINVAL);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  if (!path) {
    return -1;
  }
  __c_file *file = __c_find_path(path, !(flags & AT_SYMLINK_NOFOLLOW));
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
