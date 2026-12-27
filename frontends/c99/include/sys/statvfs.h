#ifndef ZIRAN_SYS_STATVFS_H
#define ZIRAN_SYS_STATVFS_H
#include <sys/vfs.h>

#define ST_RDONLY 1
#define ST_NOSUID 2
#define ST_NODEV 4
#define ST_NOEXEC 8
#define ST_SYNCHRONOUS 16
#define ST_MANDLOCK 64
#define ST_NOATIME 1024
#define ST_NODIRATIME 2048
#define ST_RELATIME 4096
#define ST_NOSYMFOLLOW 8192

typedef uint64_t fsblkcnt_t;
typedef uint64_t fsfilcnt_t;
#define __C_STATVFS_BODY                                                               \
  unsigned long f_bsize, f_frsize;                                                     \
  fsblkcnt_t f_blocks, f_bfree, f_bavail;                                              \
  fsfilcnt_t f_files, f_ffree, f_favail;                                               \
  unsigned long f_fsid, f_flag, f_namemax;

struct statvfs {
  __C_STATVFS_BODY
};

struct statvfs64 {
  __C_STATVFS_BODY
};

#undef __C_STATVFS_BODY

static inline int __c_statvfs(const struct statfs *fs, struct statvfs *out) {
  memset(out, 0, sizeof *out);
  out->f_bsize = fs->f_bsize;
  out->f_frsize = fs->f_frsize;
  out->f_blocks = fs->f_blocks;
  out->f_bfree = fs->f_bfree;
  out->f_bavail = fs->f_bavail;
  out->f_files = fs->f_files;
  out->f_ffree = fs->f_ffree;
  out->f_favail = fs->f_ffree;
  out->f_fsid = fs->f_fsid.__val[0];
  out->f_flag = fs->f_flags & ~0x20UL;
  out->f_namemax = fs->f_namelen;
  return 0;
}

static inline int statvfs(const char *path, struct statvfs *out) {
  struct statfs fs;
  return statfs(path, &fs) ? -1 : __c_statvfs(&fs, out);
}

static inline int fstatvfs(int fd, struct statvfs *out) {
  struct statfs fs;
  return fstatfs(fd, &fs) ? -1 : __c_statvfs(&fs, out);
}

static inline int statvfs64(const char *path, struct statvfs64 *out) {
  struct statvfs fs;
  if (statvfs(path, &fs)) {
    return -1;
  }
  memcpy(out, &fs, sizeof fs);
  return 0;
}

static inline int fstatvfs64(int fd, struct statvfs64 *out) {
  struct statvfs fs;
  if (fstatvfs(fd, &fs)) {
    return -1;
  }
  memcpy(out, &fs, sizeof fs);
  return 0;
}
#endif
