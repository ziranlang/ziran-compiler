#ifndef ZIRAN_C99_SYS_XATTR_H
#define ZIRAN_C99_SYS_XATTR_H
#include <fcntl.h>
#include <linux/xattr.h>

/* Attributes belong to the inode. Image files have a user namespace, with
 * no security labels or other metadata from the embedding filesystem. */
static inline __c_file *__c_xattr_file(int fd) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return NULL;
  }
  if (!d->file) {
    errno = EOPNOTSUPP;
  }
  return d->file;
}

static inline struct __c_xattr **__c_xattr_slot(__c_file *file, const char *name,
                                                int writing) {
  if (!file) {
    return NULL;
  }
  if (!*name || strlen(name) > 255) {
    errno = ERANGE;
    return NULL;
  }
  if (strncmp(name, "user.", 5)) {
    errno = EOPNOTSUPP;
    return NULL;
  }
  if (!name[5]) {
    errno = EINVAL;
    return NULL;
  }
  if (file->symlink) {
    errno = writing ? EPERM : ENODATA;
    return NULL;
  }
  if (!(file->mode & (writing ? 0200 : 0400))) {
    errno = EACCES;
    return NULL;
  }
  struct __c_xattr **slot = &file->attributes;
  while (*slot && strcmp((*slot)->name, name)) {
    slot = &(*slot)->next;
  }
  return slot;
}

static inline int __c_xattr_set(__c_file *file, const char *name, const void *value,
                                size_t size, int flags) {
  if (flags & ~(XATTR_CREATE | XATTR_REPLACE)) {
    return __c_path_error(EINVAL);
  }
  if (size > 65536) {
    return __c_path_error(E2BIG);
  }
  struct __c_xattr **slot = __c_xattr_slot(file, name, 1);
  if (!slot) {
    return -1;
  }
  if (*slot && (flags & XATTR_CREATE)) {
    return __c_path_error(EEXIST);
  }
  if (!*slot && (flags & XATTR_REPLACE)) {
    return __c_path_error(ENODATA);
  }
  if (size && !value) {
    return __c_path_error(EFAULT);
  }
  /* Allocate before replacing anything. A zero-length value still owns a
   * named record and can be distinguished from a missing attribute. */
  unsigned char *bytes = NULL;
  if (size) {
    bytes = malloc(size);
    if (!bytes) {
      return __c_path_error(ENOMEM);
    }
    memcpy(bytes, value, size);
  }
  if (!*slot) {
    struct __c_xattr *item = calloc(1, sizeof(struct __c_xattr));
    if (item) {
      item->name = malloc(strlen(name) + 1);
    }
    if (!item || !item->name) {
      free(item);
      free(bytes);
      return __c_path_error(ENOMEM);
    }
    strcpy(item->name, name);
    *slot = item;
  }
  free((*slot)->value);
  (*slot)->value = bytes;
  (*slot)->size = size;
  file->changed = __c_file_time();
  return 0;
}

static inline ssize_t __c_xattr_get(__c_file *file, const char *name, void *value,
                                    size_t size) {
  struct __c_xattr **slot = __c_xattr_slot(file, name, 0);
  if (!slot) {
    return -1;
  }
  if (!*slot) {
    return __c_path_error(ENODATA);
  }
  size_t length = (*slot)->size;
  if (size && length) {
    if (size < length) {
      return __c_path_error(ERANGE);
    }
    if (!value) {
      return __c_path_error(EFAULT);
    }
    memcpy(value, (*slot)->value, length);
  }
  return (ssize_t)length;
}

static inline ssize_t __c_xattr_list(__c_file *file, char *list, size_t size) {
  if (!file) {
    return -1;
  }
  size_t length = 0;
  for (struct __c_xattr *item = file->attributes; item; item = item->next) {
    length += strlen(item->name) + 1;
    if (length > 65536) {
      return __c_path_error(E2BIG);
    }
  }
  if (size && length) {
    if (size < length) {
      return __c_path_error(ERANGE);
    }
    if (!list) {
      return __c_path_error(EFAULT);
    }
    for (struct __c_xattr *item = file->attributes; item; item = item->next) {
      size_t n = strlen(item->name) + 1;
      memcpy(list, item->name, n);
      list += n;
    }
  }
  return (ssize_t)length;
}

static inline int __c_xattr_remove(__c_file *file, const char *name) {
  struct __c_xattr **slot = __c_xattr_slot(file, name, 1);
  if (!slot) {
    return -1;
  }
  struct __c_xattr *item = *slot;
  if (!item) {
    return __c_path_error(ENODATA);
  }
  *slot = item->next;
  free(item->value);
  free(item->name);
  free(item);
  file->changed = __c_file_time();
  return 0;
}

static inline int setxattr(const char *path, const char *name, const void *value,
                           size_t size, int flags) {
  return __c_xattr_set(__c_find_path(path, 1), name, value, size, flags);
}

static inline int lsetxattr(const char *path, const char *name, const void *value,
                            size_t size, int flags) {
  return __c_xattr_set(__c_find_path(path, 0), name, value, size, flags);
}

static inline int fsetxattr(int fd, const char *name, const void *value, size_t size,
                            int flags) {
  return __c_xattr_set(__c_xattr_file(fd), name, value, size, flags);
}

static inline ssize_t getxattr(const char *path, const char *name, void *value,
                               size_t size) {
  return __c_xattr_get(__c_find_path(path, 1), name, value, size);
}

static inline ssize_t lgetxattr(const char *path, const char *name, void *value,
                                size_t size) {
  return __c_xattr_get(__c_find_path(path, 0), name, value, size);
}

static inline ssize_t fgetxattr(int fd, const char *name, void *value, size_t size) {
  return __c_xattr_get(__c_xattr_file(fd), name, value, size);
}

static inline ssize_t listxattr(const char *path, char *list, size_t size) {
  return __c_xattr_list(__c_find_path(path, 1), list, size);
}

static inline ssize_t llistxattr(const char *path, char *list, size_t size) {
  return __c_xattr_list(__c_find_path(path, 0), list, size);
}

static inline ssize_t flistxattr(int fd, char *list, size_t size) {
  return __c_xattr_list(__c_xattr_file(fd), list, size);
}

static inline int removexattr(const char *path, const char *name) {
  return __c_xattr_remove(__c_find_path(path, 1), name);
}

static inline int lremovexattr(const char *path, const char *name) {
  return __c_xattr_remove(__c_find_path(path, 0), name);
}

static inline int fremovexattr(int fd, const char *name) {
  return __c_xattr_remove(__c_xattr_file(fd), name);
}
#endif
