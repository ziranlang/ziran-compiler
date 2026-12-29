#ifndef ZIRAN_C99_LIBC_PATHS_H
#define ZIRAN_C99_LIBC_PATHS_H
#include <stdio.h>
#include <__ssize.h>
#include <__file_types.h>

#define __C_LINK_MAX 32000

static inline __c_file *__c_find_path(const char *path, int follow) {
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, follow)) {
    return NULL;
  }
  __c_file *file = __c_inode(__c_at(name));
  if (!file) {
    errno = ENOENT;
  }
  return file;
}

static inline char *realpath(const char *path, char *resolved) {
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, 1)) {
    return NULL;
  }
  /* Creation also uses the resolver, which allows a missing leaf. */
  if (!__c_at(name)) {
    errno = ENOENT;
    return NULL;
  }
  if (!resolved) {
    resolved = malloc(strlen(name) + 1);
    if (!resolved) {
      errno = ENOMEM;
      return NULL;
    }
  }
  return strcpy(resolved, name);
}

static inline char *getcwd(char *buffer, size_t size) {
  size_t needed = strlen(__c_cwd) + 1;
  if (buffer && !size) {
    errno = EINVAL;
    return NULL;
  }
  if (size && size < needed) {
    errno = ERANGE;
    return NULL;
  }
  if (!buffer) {
    buffer = malloc(size ? size : needed);
    if (!buffer) {
      errno = ENOMEM;
      return NULL;
    }
  }
  return memcpy(buffer, __c_cwd, needed);
}

/* The Bionic LP32 entry returns a count including the terminator. It never
 * allocates a buffer and checks the supplied size before storing the path. */
static inline int __getcwd(char *buffer, size_t size) {
  size_t needed = strlen(__c_cwd) + 1;
  if (size < needed) {
    return __c_path_error(ERANGE);
  }
  if (!buffer) {
    return __c_path_error(EFAULT);
  }
  memcpy(buffer, __c_cwd, needed);
  return (int)needed;
}

static inline char *__getcwd_chk(char *buffer, size_t size, size_t capacity) {
  if (size > capacity) {
    abort();
  }
  return getcwd(buffer, size);
}

static inline int chdir(const char *path) {
  __c_file *file = __c_find_path(path, 1);
  if (!file) {
    return -1;
  }
  if (!file->directory) {
    return __c_path_error(ENOTDIR);
  }
  if (!(file->mode & 0100)) {
    return __c_path_error(EACCES);
  }
  strcpy(__c_cwd, file->name);
  return 0;
}

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

static inline int __c_access_file(__c_file *file, int mode) {
  unsigned required = (unsigned)mode << 6;
  return (file->mode & required) == required ? 0 : __c_path_error(EACCES);
}

static inline int access(const char *path, int mode) {
  if (mode & ~7) {
    return __c_path_error(EINVAL);
  }
  __c_file *file = __c_find_path(path, 1);
  if (!file) {
    return -1;
  }
  return __c_access_file(file, mode);
}

/* Check the resolved parent, which can differ from the starting dirfd. */
static inline int __c_writable_parent(char *name) {
  char *slash = strrchr(name, '/');
  __c_file *parent = &__c_root;
  if (slash != name) {
    *slash = 0;
    parent = __c_at(name);
    *slash = '/';
  }
  if (!parent) {
    return __c_path_error(ENOENT);
  }
  return __c_access_file(parent, W_OK | X_OK);
}

static inline int __c_link_inode(const char *target, const char *path, int symbolic,
                                 __c_file *file) {
  char name[FILENAME_MAX];
  if (file && file->directory) {
    return __c_path_error(EPERM);
  }
  if (__c_path_name(path, name, 0)) {
    return -1;
  }
  if (__c_at(name)) {
    return __c_path_error(EEXIST);
  }
  if (__c_writable_parent(name)) {
    return -1;
  }
  if (file && file->aliases + (file->name != NULL) >= __C_LINK_MAX) {
    return __c_path_error(EMLINK);
  }
  return __c_make_link(target, name, symbolic, file) ? __c_path_error(ENOMEM) : 0;
}

static inline int __c_add_link(const char *target, const char *path, int symbolic) {
  if (!*target) {
    return __c_path_error(ENOENT);
  }
  if (strlen(target) >= FILENAME_MAX) {
    return __c_path_error(ENAMETOOLONG);
  }
  __c_file *file = NULL;
  if (!symbolic) {
    file = __c_find_path(target, 0);
    if (!file) {
      return -1;
    }
  }
  return __c_link_inode(target, path, symbolic, file);
}

static inline int symlink(const char *target, const char *path) {
  return __c_add_link(target, path, 1);
}

static inline int link(const char *target, const char *path) {
  return __c_add_link(target, path, 0);
}

static inline ssize_t __c_link_text(__c_file *file, char *buffer, size_t size) {
  if (size > file->length) {
    size = file->length;
  }
  memcpy(buffer, file->symlink, size);
  return (ssize_t)size;
}

static inline ssize_t readlink(const char *path, char *buffer, size_t size) {
  if (!size) {
    return __c_path_error(EINVAL);
  }
  __c_file *file = __c_find_path(path, 0);
  if (!file) {
    return -1;
  }
  if (!file->symlink) {
    return __c_path_error(EINVAL);
  }
  return __c_link_text(file, buffer, size);
}

static inline ssize_t __readlink_chk(const char *path, char *buffer, size_t size,
                                     size_t capacity) {
  if (size > capacity) {
    abort();
  }
  return readlink(path, buffer, size);
}

static inline int unlink(const char *path) {
  __c_file *file = __c_find_path(path, 0);
  if (!file) {
    return -1;
  }
  if (file->directory) {
    return __c_path_error(EISDIR);
  }
  return remove(path);
}

static inline int rmdir(const char *path) {
  __c_file *file = __c_find_path(path, 0);
  if (!file) {
    return -1;
  }
  if (!file->directory) {
    return __c_path_error(ENOTDIR);
  }
  if (file == &__c_root || !strcmp(file->name, __c_cwd)) {
    return __c_path_error(EBUSY);
  }
  return remove(path) ? __c_path_error(ENOTEMPTY) : 0;
}

static inline int __c_mkdir_mode(const char *path, mode_t mode) {
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, 0)) {
    return -1;
  }
  if (__c_at(name)) {
    return __c_path_error(EEXIST);
  }
  if (__c_writable_parent(name)) {
    return -1;
  }
  __c_file *dir = __c_create(name, 1);
  if (!dir) {
    return __c_path_error(ENOMEM);
  }
  dir->mode = 0040000 | (mode & 01777 & ~__c_creation_mask);
  return 0;
}

static inline int __c_reserve_file(__c_file *file, off64_t length) {
  if (length < 0) {
    return __c_path_error(EINVAL);
  }
  if (file->directory) {
    return __c_path_error(EISDIR);
  }
  if (length > 2147483647L) {
    return __c_path_error(EFBIG);
  }
  size_t n = (size_t)length;
  if (n > file->length && (file->seals & F_SEAL_GROW)) {
    return __c_path_error(EPERM);
  }
  if (n > file->capacity) {
    size_t capacity = file->capacity ? file->capacity : 64;
    while (capacity < n && capacity <= 1073741823U) {
      capacity *= 2;
    }
    if (capacity < n) {
      capacity = n;
    }
    unsigned char *bytes = realloc(file->data, capacity);
    if (!bytes) {
      return __c_path_error(ENOMEM);
    }
    /* A shared memfd view exposes a zero-filled partial page after EOF. */
    if (file->memfd) {
      memset(bytes + file->capacity, 0, capacity - file->capacity);
    }
    file->data = bytes;
    file->capacity = capacity;
  }
  return 0;
}

static inline int __c_resize_file(__c_file *file, off64_t length) {
  if (__c_is_fifo(file)) {
    return __c_path_error(EINVAL);
  }
  if (__c_reserve_file(file, length)) {
    return -1;
  }
  size_t n = (size_t)length;
  if (n < file->length && (file->seals & F_SEAL_SHRINK)) {
    return __c_path_error(EPERM);
  }
  if (n < file->length && file->truncate_spans) {
    file->truncate_spans(file, n);
  }
  /* New memfd storage is zeroed at reservation. Growing the file exposes
   * writes through its last mapped page. Truncating, even to the same
   * length, clears the unused tail so a later extension cannot revive it. */
  if (file->memfd) {
    if (n <= file->length && n < file->capacity) {
      memset(file->data + n, 0, file->capacity - n);
    }
  } else if (n > file->length) {
    memset(file->data + file->length, 0, n - file->length);
  }
  file->length = n;
  file->modified = file->changed = __c_file_time();
  file->modified_ns = 0;
  return 0;
}

static inline int truncate64(const char *path, off64_t length) {
  __c_file *file = __c_find_path(path, 1);
  if (!file) {
    return -1;
  }
  if (!(file->mode & 0200)) {
    return __c_path_error(EACCES);
  }
  return __c_resize_file(file, length);
}

static inline int truncate(const char *path, off_t length) {
  return truncate64(path, length);
}
#endif
