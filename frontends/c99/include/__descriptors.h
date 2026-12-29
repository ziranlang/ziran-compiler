#ifndef ZIRAN_C99_LIBC_DESCRIPTORS_H
#define ZIRAN_C99_LIBC_DESCRIPTORS_H
#include <__paths.h>
#include <__fd_limits.h>
#include <__page_state.h>
#include <limits.h>
#include <stdint.h>

/* An open file description owns one inode reference and offset. Descriptor
 * flags belong to each slot and status flags are shared by duplicates. */
struct __c_description {
  __c_file *file;
  off64_t offset;
  int flags, channel, file_lock;
  unsigned references;
  uint64_t fifo_epoch;
  struct __c_endpoint *endpoint;
  struct __c_terminal *terminal;
  struct __c_watch *watchers;
};

struct __c_slot {
  struct __c_description *description;
  int flags;
  uint64_t owner;
};

#define __C_FD_LIMIT 1024
struct __c_slot __c_slots[__C_FD_LIMIT];
struct __c_description __c_channels[3];
int __c_have_slots;

static inline void __c_fd_init(void) {
  if (__c_have_slots) {
    return;
  }
  for (int i = 0; i < 3; ++i) {
    __c_channels[i].channel = i + 1;
    __c_channels[i].flags = i ? O_WRONLY : O_RDONLY;
    __c_channels[i].references = 1;
    __c_slots[i].description = &__c_channels[i];
  }
  __c_have_slots = 1;
}

static inline struct __c_description *__c_get_fd(int fd) {
  __c_fd_init();
  if (fd < 0 || fd >= __C_FD_LIMIT || !__c_slots[fd].description) {
    errno = EBADF;
    return NULL;
  }
  return __c_slots[fd].description;
}

/* Path handles retain an inode but never grant access to its contents. */
static inline struct __c_description *__c_get_io_fd(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (d && (d->flags & O_PATH)) {
    errno = EBADF;
    return NULL;
  }
  return d;
}

static inline int __c_free_fd(int minimum) {
  __c_fd_init();
  if (minimum < 0 || minimum >= __C_FD_LIMIT) {
    return __c_path_error(EINVAL);
  }
  int ceiling = __c_fd_ceiling(__C_FD_LIMIT);
  for (int i = minimum; i < ceiling; i++) {
    if (!__c_slots[i].description) {
      return i;
    }
  }
  return __c_path_error(EMFILE);
}

#include <__fd_channels.h>
#include <__fifo.h>
#include <__terminal.h>

/* Ownership belongs to a descriptor number, never to the shared open file.
 * Zero-initialized images start with Bionic's fatal diagnostic level. */
enum android_fdsan_error_level {
  ANDROID_FDSAN_ERROR_LEVEL_DISABLED,
  ANDROID_FDSAN_ERROR_LEVEL_WARN_ONCE,
  ANDROID_FDSAN_ERROR_LEVEL_WARN_ALWAYS,
  ANDROID_FDSAN_ERROR_LEVEL_FATAL
};

int __c_fdsan_level;

static inline enum android_fdsan_error_level android_fdsan_get_error_level(void) {
  return __c_fdsan_level ? __c_fdsan_level - 1 : ANDROID_FDSAN_ERROR_LEVEL_FATAL;
}

static inline enum android_fdsan_error_level
android_fdsan_set_error_level(enum android_fdsan_error_level level) {
  enum android_fdsan_error_level previous = android_fdsan_get_error_level();
  __c_fdsan_level = level + 1;
  return previous;
}

static inline uint64_t android_fdsan_get_owner_tag(int fd) {
  return fd >= 0 && fd < __C_FD_LIMIT ? __c_slots[fd].owner : 0;
}

static inline void android_fdsan_exchange_owner_tag(int fd, uint64_t expected,
                                                    uint64_t next) {
  if (fd < 0 || fd >= __C_FD_LIMIT) {
    return;
  }
  if (__c_slots[fd].owner == expected) {
    __c_slots[fd].owner = next;
    return;
  }
  enum android_fdsan_error_level level = android_fdsan_get_error_level();
  if (level == ANDROID_FDSAN_ERROR_LEVEL_DISABLED) {
    return;
  }
  fprintf(stderr, "fdsan: descriptor %d owner mismatch\n", fd);
  if (level == ANDROID_FDSAN_ERROR_LEVEL_FATAL) {
    abort();
  }
  if (level == ANDROID_FDSAN_ERROR_LEVEL_WARN_ONCE) {
    android_fdsan_set_error_level(ANDROID_FDSAN_ERROR_LEVEL_DISABLED);
  }
}

#include <__file_locks.h>

/* The last reference may be in a Unix socket receive queue. */
static inline int __c_description_put(struct __c_description *d) {
  if (!--d->references) {
    __c_unwatch_all(d);
    if (d->file) {
      if (!(d->flags & O_PATH)) {
        __c_file_event(d->file, d->file->name,
                       (d->flags & O_ACCMODE) == O_RDONLY ? __C_IN_CLOSE_NOWRITE
                                                          : __C_IN_CLOSE_WRITE,
                       0);
      }
      d->file->handles--;
      __c_dispose(d->file);
      free(d);
    } else if (d->terminal) {
      int status = __c_port_op(d->terminal, 2, 0);
      free(d->terminal);
      free(d);
      return status;
    } else if (d->endpoint) {
      __c_endpoint_close(d);
    }
  }
  return 0;
}

/* dup2, dup3 and close_range replace or drop the kernel handle without
 * performing Bionic's owner exchange. Preserve the tag on its number. */
static inline int __c_close_fd(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (d->file && !(d->flags & O_PATH)) {
    __c_drop_ranges(d->file);
  }
  __c_slots[fd].description = NULL;
  __c_slots[fd].flags = 0;
  return __c_description_put(d);
}

static inline int android_fdsan_close_with_tag(int fd, uint64_t tag) {
  android_fdsan_exchange_owner_tag(fd, tag, 0);
  return __c_close_fd(fd);
}

static inline int close(int fd) {
  return android_fdsan_close_with_tag(fd, 0);
}

static inline int __c_dup_to(int fd, int dest, int flags) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d || dest < 0 || dest >= __C_FD_LIMIT) {
    return __c_path_error(EBADF);
  }
  if (fd == dest) {
    return dest;
  }
  if (dest >= __c_fd_ceiling(__C_FD_LIMIT)) {
    return __c_path_error(EBADF);
  }
  if (__c_slots[dest].description) {
    __c_close_fd(dest);
  }
  d->references++;
  __c_slots[dest].description = d;
  __c_slots[dest].flags = flags;
  return dest;
}

static inline int dup2(int fd, int dest) {
  return __c_dup_to(fd, dest, 0);
}

static inline int dup3(int fd, int dest, int flags) {
  if (fd == dest || (flags & ~O_CLOEXEC)) {
    return __c_path_error(EINVAL);
  }
  return __c_dup_to(fd, dest, flags ? FD_CLOEXEC : 0);
}

static inline int __c_duplicate(int fd, int minimum, int flags) {
  if (!__c_get_fd(fd)) {
    return -1;
  }
  int dest = __c_free_fd(minimum);
  return dest < 0 ? -1 : __c_dup_to(fd, dest, flags);
}

static inline int dup(int fd) {
  return __c_duplicate(fd, 0, 0);
}

/* A pipe and all of its aliases share one ring. Spliced file spans use offsets
 * from the head, so linearizing the bytes preserves the span list. */
static inline int __c_pipe_resize(struct __c_endpoint *e, unsigned requested) {
  if (requested > (1u << 31)) return __c_path_error(EINVAL);
  if (requested > (1u << 20)) return __c_path_error(EPERM);
  size_t size = 4096;
  while (size < requested) size *= 2;
  if (size < e->length) return __c_path_error(EBUSY);
  if (size == e->capacity) return (int)size;
  unsigned char *bytes = malloc(size);
  if (!bytes) return __c_path_error(ENOMEM);
  size_t first = e->capacity - e->start;
  if (first > e->length) first = e->length;
  if (first) memcpy(bytes, e->bytes + e->start, first);
  if (first < e->length) memcpy(bytes + first, e->bytes, e->length - first);
  free(e->bytes);
  e->bytes = bytes;
  e->start = 0;
  e->capacity = size;
  e->writable++;
  return (int)size;
}

static inline int fcntl(int fd, int cmd, ...) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (cmd == F_GETFL) {
    return d->flags;
  }
  if (cmd == F_GETFD) {
    return __c_slots[fd].flags;
  }
  if ((d->flags & O_PATH) && cmd != F_DUPFD && cmd != F_DUPFD_CLOEXEC &&
      cmd != F_SETFD) {
    return __c_path_error(EBADF);
  }
  if (cmd == F_GETPIPE_SZ || cmd == F_SETPIPE_SZ) {
    if (!d->endpoint || d->endpoint->kind != __C_PIPE) return __c_path_error(EBADF);
    if (cmd == F_GETPIPE_SZ) return (int)d->endpoint->capacity;
  } else if (cmd == F_GET_SEALS || cmd == F_ADD_SEALS) {
    if (!d->file || !d->file->memfd) {
      return __c_path_error(EINVAL);
    }
    if (cmd == F_GET_SEALS) {
      return d->file->seals;
    }
  } else if (cmd != F_DUPFD && cmd != F_DUPFD_CLOEXEC && cmd != F_SETFD &&
             cmd != F_SETFL) {
    return __c_path_error(EINVAL);
  }
  va_list args;
  va_start(args, cmd);
  int arg = va_arg(args, int);
  va_end(args);
  if (cmd == F_SETPIPE_SZ) return __c_pipe_resize(d->endpoint, (unsigned)arg);
  if (cmd == F_ADD_SEALS) {
    __c_file *file = d->file;
    int content = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_FUTURE_WRITE;
    if (arg & ~(content | F_SEAL_EXEC | F_SEAL_SEAL)) {
      return __c_path_error(EINVAL);
    }
    if (file->seals & F_SEAL_SEAL) {
      return __c_path_error(EPERM);
    }
    /* Freezing execution permission on an executable inode also prevents
     * subsequent changes to the program bytes. */
    if ((arg & F_SEAL_EXEC) && (file->mode & 0111)) {
      arg |= content;
    }
    if (arg & F_SEAL_WRITE) {
      for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
        if (m->file == file && m->shared && (m->allowed & __C_PAGE_WRITE)) {
          return __c_path_error(EBUSY);
        }
      }
    }
    file->seals |= arg;
    return 0;
  }
  if (cmd == F_DUPFD || cmd == F_DUPFD_CLOEXEC) {
    if (arg >= __c_fd_ceiling(__C_FD_LIMIT)) {
      return __c_path_error(EINVAL);
    }
    return __c_duplicate(fd, arg, cmd == F_DUPFD ? 0 : FD_CLOEXEC);
  }
  if (cmd == F_SETFD) {
    __c_slots[fd].flags = arg & FD_CLOEXEC;
  } else {
    int change = O_APPEND | O_NONBLOCK;
    if (d->terminal && __c_port_op(d->terminal, 16, arg) < 0) {
      return -1;
    }
    d->flags = (d->flags & ~change) | (arg & change);
  }
  return 0;
}

/* The LP32 syscall carries one argument word even for a query. The
 * descriptor operations implemented here take integer arguments. */
static inline int __fcntl64(int fd, int cmd, unsigned long arg) {
  return fcntl(fd, cmd, (int)arg);
}

/* Resolve the directory descriptor at the time of the call. A rename may
 * have changed its path since open. Absolute paths never consult dirfd. */
static inline const char *__c_at_path(int dirfd, const char *path, char *joined) {
  if (dirfd == AT_FDCWD || *path == '/') {
    return path;
  }
  struct __c_description *dir = __c_get_fd(dirfd);
  if (!dir) {
    return NULL;
  }
  if (!dir->file || !dir->file->directory) {
    errno = ENOTDIR;
    return NULL;
  }
  const char *parent = dir->file->name;
  if (!parent || !*path) {
    errno = ENOENT;
    return NULL;
  }
  size_t n = strlen(parent);
  if (n + strlen(path) + (n > 1) >= FILENAME_MAX) {
    errno = ENAMETOOLONG;
    return NULL;
  }
  strcpy(joined, parent);
  if (n > 1) {
    joined[n++] = '/';
  }
  strcpy(joined + n, path);
  return joined;
}

static inline int __c_fd_open(int dirfd, const char *path, int flags, mode_t mode) {
  char joined[FILENAME_MAX], name[FILENAME_MAX];
  path = __c_at_path(dirfd, path, joined);
  if (!path) {
    return -1;
  }
  int path_only = flags & O_PATH;
  if (path_only) {
    flags &= O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
  }
  int temporary = (flags & O_TMPFILE) == O_TMPFILE;
  int access_mode = flags & O_ACCMODE;
  if (temporary &&
      ((flags & O_CREAT) || (access_mode != O_RDWR && access_mode != O_WRONLY))) {
    return __c_path_error(EINVAL);
  }
  if (!path_only && !strcmp(path, "/dev/null")) {
    if (flags & O_DIRECTORY) {
      return __c_path_error(ENOTDIR);
    }
    if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) {
      return __c_path_error(EEXIST);
    }
    return __c_endpoint_new(__C_NULL_DEVICE, flags);
  }
  struct __c_terminal *master = path_only ? NULL : __c_find_master(path);
  if (master) {
    return temporary ? __c_path_error(ENOTDIR) : __c_port_open(master, flags);
  }
  int create = flags & O_CREAT;
  int exclusive = create && (flags & O_EXCL);
  if (__c_path_name(path, name, !exclusive && !(flags & O_NOFOLLOW))) {
    return -1;
  }
  __c_file *file = __c_inode(__c_at(name));
  if (file) {
    if (exclusive) {
      return __c_path_error(EEXIST);
    }
    if (file->symlink && !path_only) {
      return __c_path_error(ELOOP);
    }
    if ((flags & O_DIRECTORY) && !file->directory) {
      return __c_path_error(ENOTDIR);
    }
    if (temporary) {
      if (__c_access_file(file, W_OK | X_OK)) {
        return -1;
      }
      file = NULL;
    } else if (!path_only) {
      if (file->directory && (access_mode != O_RDONLY || (flags & O_TRUNC))) {
        return __c_path_error(EISDIR);
      }
      if ((access_mode != O_WRONLY && !(file->mode & 0400)) ||
          ((access_mode != O_RDONLY || (flags & O_TRUNC)) && !(file->mode & 0200))) {
        return __c_path_error(EACCES);
      }
      if (__c_is_fifo(file)) {
        return __c_fifo_open(file, flags);
      }
    }
  } else if (!create) {
    return __c_path_error(ENOENT);
  } else if (flags & O_DIRECTORY) {
    return __c_path_error(EINVAL);
  } else if (__c_writable_parent(name)) {
    return -1;
  }
  int fd = __c_free_fd(0);
  if (fd < 0) {
    return -1;
  }
  struct __c_description *d = calloc(1, sizeof *d);
  if (!d) {
    return __c_path_error(ENOMEM);
  }
  if (!file) {
    file = __c_create(temporary ? NULL : name, 0);
    if (!file) {
      free(d);
      return __c_path_error(ENOMEM);
    }
    file->tmp_linkable = temporary && !(flags & O_EXCL);
    file->mode = 0100000 | (mode & 07777 & ~__c_creation_mask);
  } else if (flags & O_TRUNC) {
    __c_resize_file(file, 0);
  }
  if (!path_only) {
    __c_file_event(file, temporary ? NULL : name, __C_IN_OPEN, 0);
  }
  file->handles++;
  d->file = file;
  d->flags = flags & ~(O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC | O_NOCTTY);
  d->references = 1;
  __c_slots[fd].description = d;
  __c_slots[fd].flags = (flags & O_CLOEXEC) ? FD_CLOEXEC : 0;
  return fd;
}

static inline int __c_open_needs_mode(int flags) {
  return !(flags & O_PATH) && ((flags & O_CREAT) || (flags & O_TMPFILE) == O_TMPFILE);
}

#define __C_OPEN_MODE(flags)                                                           \
  mode_t mode = 0;                                                                     \
  if (__c_open_needs_mode(flags)) {                                                    \
    va_list args;                                                                      \
    va_start(args, flags);                                                             \
    mode = va_arg(args, mode_t);                                                       \
    va_end(args);                                                                      \
  }

static inline int open(const char *path, int flags, ...) {
  __C_OPEN_MODE(flags)
  return __c_fd_open(AT_FDCWD, path, flags, mode);
}

static inline int open64(const char *path, int flags, ...) {
  __C_OPEN_MODE(flags)
  return __c_fd_open(AT_FDCWD, path, flags, mode);
}

static inline int openat(int dirfd, const char *path, int flags, ...) {
  __C_OPEN_MODE(flags)
  return __c_fd_open(dirfd, path, flags, mode);
}

static inline int __openat(int dirfd, const char *path, int flags, mode_t mode) {
  if (!path) {
    return __c_path_error(EFAULT);
  }
  return __c_fd_open(dirfd, path, flags, mode);
}

static inline int openat64(int dirfd, const char *path, int flags, ...) {
  __C_OPEN_MODE(flags)
  return __c_fd_open(dirfd, path, flags, mode);
}

#undef __C_OPEN_MODE

static inline int creat(const char *path, mode_t mode) {
  return __c_fd_open(AT_FDCWD, path, O_CREAT | O_WRONLY | O_TRUNC, mode);
}

static inline int creat64(const char *path, mode_t mode) {
  return creat(path, mode);
}

static inline int __openat_2(int fd, const char *path, int flags) {
  if (__c_open_needs_mode(flags)) {
    abort();
  }
  return __c_fd_open(fd, path, flags, 0);
}

static inline int __open_2(const char *path, int flags) {
  return __openat_2(AT_FDCWD, path, flags);
}

static inline int fchdir(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file || !d->file->directory) {
    return __c_path_error(ENOTDIR);
  }
  if (!d->file->name) {
    return __c_path_error(ENOENT);
  }
  return chdir(d->file->name);
}

static inline int ftruncate64(int fd, off64_t length) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file || (d->flags & O_ACCMODE) == O_RDONLY) {
    return __c_path_error(EINVAL);
  }
  return __c_resize_file(d->file, length);
}

static inline int ftruncate(int fd, off_t length) {
  return ftruncate64(fd, length);
}

static inline off64_t lseek64(int fd, off64_t offset, int origin) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file) {
    return __c_path_error(ESPIPE);
  }
  off64_t base;
  if (origin == SEEK_SET) {
    base = 0;
  } else if (origin == SEEK_CUR) {
    base = d->offset;
  } else if (origin == SEEK_END) {
    base = d->file->length;
  } else {
    return __c_path_error(EINVAL);
  }
  if (offset < -base) {
    return __c_path_error(EINVAL);
  }
  if (offset > LONG_MAX - base) {
    return __c_path_error(EOVERFLOW);
  }
  d->offset = base + offset;
  return d->offset;
}

/* Each LP32 argument supplies one word. Sign-extend the high word and
 * keep the low word unsigned, including on a 64-bit ZX host. */
static inline int __llseek(int fd, unsigned long high, unsigned long low,
                           off64_t *result, int origin) {
  off64_t offset = (off64_t)(int32_t)high * 4294967296L + (uint32_t)low;
  off64_t position = lseek64(fd, offset, origin);
  if (position < 0) {
    return -1;
  }
  /* Linux updates the open description before copying the result out. */
  if (!result) {
    return __c_path_error(EFAULT);
  }
  *result = position;
  return 0;
}

static inline off_t lseek(int fd, off_t offset, int origin) {
  return lseek64(fd, offset, origin);
}

#include <__fd_io.h>
#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE) || defined(_XOPEN_SOURCE)
#include <__stream_descriptors.h>
#endif
#endif
