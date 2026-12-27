#ifndef ZIRAN_C99_LIBC_SYS_STAT_H
#define ZIRAN_C99_LIBC_SYS_STAT_H
#include <fcntl.h>
#include <__timespec.h>

#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_IFLNK 0120000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#define S_IRWXU 0700
#define S_IRUSR 0400
#define S_IWUSR 0200
#define S_IXUSR 0100
#define S_IRWXG 0070
#define S_IRGRP 0040
#define S_IWGRP 0020
#define S_IXGRP 0010
#define S_IRWXO 0007
#define S_IROTH 0004
#define S_IWOTH 0002
#define S_IXOTH 0001

static inline mode_t umask(mode_t mask) {
  mode_t previous = __c_creation_mask;
  __c_creation_mask = mask & 0777;
  return previous;
}

static inline mode_t __umask_chk(mode_t mask) {
  if (mask & ~0777U) {
    abort();
  }
  return umask(mask);
}

static inline int mkdir(const char *path, mode_t mode) {
  char name[FILENAME_MAX];
  if (__c_path_name(path, name, 0)) {
    return -1;
  }
  if (__c_at(name)) {
    return __c_path_error(EEXIST);
  }
  __c_file *dir = __c_create(name, 1);
  if (!dir) {
    return __c_path_error(ENOMEM);
  }
  dir->mode = S_IFDIR | (mode & 01777 & ~__c_creation_mask);
  return 0;
}

static inline int __c_chmod_file(__c_file *file, mode_t mode) {
  if (!file) {
    return -1;
  }
  file->mode = (file->mode & S_IFMT) | (mode & 07777);
  file->changed = __c_file_time();
  return 0;
}

static inline int chmod(const char *path, mode_t mode) {
  return __c_chmod_file(__c_find_path(path, 1), mode);
}

/* Both entry points use portable types regardless of the host layout. */
#define __C_STAT_FIELDS                                                                \
  unsigned long st_ino, st_nlink;                                                      \
  mode_t st_mode;                                                                      \
  off64_t st_size;                                                                     \
  struct timespec st_atim, st_mtim, st_ctim

struct stat {
  __C_STAT_FIELDS;
};

struct stat64 {
  __C_STAT_FIELDS;
};

#undef __C_STAT_FIELDS
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec

static inline int __c_stat_file(__c_file *file, struct stat *out) {
  if (!file) {
    return -1;
  }
  out->st_mode = file->mode;
  out->st_ino = file->ino;
  out->st_nlink = file->aliases + (file->name != NULL);
  if (file->directory && file->name) {
    out->st_nlink = 2;
    for (__c_file *child = __c_files; child; child = child->next) {
      if (child->directory && __c_child(child->name, file->name)) {
        out->st_nlink++;
      }
    }
  }
  out->st_size = file->length;
  out->st_atime = file->accessed;
  out->st_mtime = file->modified;
  out->st_ctime = file->changed;
  out->st_atim.tv_nsec = file->accessed_ns;
  out->st_mtim.tv_nsec = file->modified_ns;
  out->st_ctim.tv_nsec = 0;
  return 0;
}

static inline int __c_path_stat(const char *path, struct stat *out, int follow) {
  return __c_stat_file(__c_find_path(path, follow), out);
}

static inline int stat(const char *path, struct stat *out) {
  return __c_path_stat(path, out, 1);
}

static inline int lstat(const char *path, struct stat *out) {
  return __c_path_stat(path, out, 0);
}

static inline int __c_path_stat64(const char *path, struct stat64 *out, int follow) {
  struct stat info;
  if (__c_path_stat(path, &info, follow)) {
    return -1;
  }
  memcpy(out, &info, sizeof info);
  return 0;
}

static inline int stat64(const char *path, struct stat64 *out) {
  return __c_path_stat64(path, out, 1);
}

static inline int lstat64(const char *path, struct stat64 *out) {
  return __c_path_stat64(path, out, 0);
}

static inline int fstat(int fd, struct stat *out) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file) {
    return __c_path_error(ENOTSUP);
  }
  return __c_stat_file(d->file, out);
}

static inline int fstat64(int fd, struct stat64 *out) {
  struct stat info;
  if (fstat(fd, &info)) {
    return -1;
  }
  memcpy(out, &info, sizeof info);
  return 0;
}

static inline int fchmod(int fd, mode_t mode) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  if (!d->file) {
    return __c_path_error(ENOTSUP);
  }
  return __c_chmod_file(d->file, mode);
}

static inline int mkdirat(int fd, const char *path, mode_t mode) {
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? mkdir(path, mode) : -1;
}

static inline int fchmodat(int fd, const char *path, mode_t mode, int flags) {
  if (flags & ~AT_SYMLINK_NOFOLLOW) {
    return __c_path_error(EINVAL);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  if (!path) {
    return -1;
  }
  __c_file *file = __c_find_path(path, !(flags & AT_SYMLINK_NOFOLLOW));
  if (!file) {
    return -1;
  }
  if (file->symlink) {
    return __c_path_error(ENOTSUP);
  }
  return __c_chmod_file(file, mode);
}

static inline int fstatat(int fd, const char *path, struct stat *out, int flags) {
  if (flags & ~(AT_EMPTY_PATH | AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT)) {
    return __c_path_error(EINVAL);
  }
  if (!*path && (flags & AT_EMPTY_PATH)) {
    return fd == AT_FDCWD ? stat(".", out) : fstat(fd, out);
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? __c_path_stat(path, out, !(flags & AT_SYMLINK_NOFOLLOW)) : -1;
}

static inline int fstatat64(int fd, const char *path, struct stat64 *out, int flags) {
  struct stat info;
  if (fstatat(fd, path, &info, flags)) {
    return -1;
  }
  memcpy(out, &info, sizeof info);
  return 0;
}

#include <__utimens.h>
#endif
