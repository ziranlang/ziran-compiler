#ifndef ZIRAN_SYS_VFS_H
#define ZIRAN_SYS_VFS_H
#include <sys/stat.h>
#include <__sysconf.h>

#define _STATFS_F_NAMELEN
#define _STATFS_F_FRSIZE
#define _STATFS_F_FLAGS
#define TMPFS_MAGIC 0x01021994

typedef struct {
  int __val[2];
} fsid_t;

#define __C_STATFS_BODY                                                                \
  unsigned long f_type, f_bsize;                                                       \
  uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;                              \
  fsid_t f_fsid;                                                                       \
  unsigned long f_namelen, f_frsize, f_flags, f_spare[4];

struct statfs {
  __C_STATFS_BODY
};

struct statfs64 {
  __C_STATFS_BODY
};

#undef __C_STATFS_BODY

/* The image has one memory-backed volume. Report its backing memory in
 * pages from a single host sample. There is no separate inode quota.
 * The volume has no device nodes and cannot honor set-id execution. */
static inline int __c_volume(const struct stat *file, struct statfs *out) {
  struct sysinfo info;
  int page = getpagesize();
  if (page <= 0 || sysinfo(&info)) {
    return -1;
  }
  memset(out, 0, sizeof *out);
  out->f_type = TMPFS_MAGIC;
  out->f_bsize = page;
  out->f_frsize = page;
  out->f_blocks = (uint64_t)info.totalram * info.mem_unit / page;
  out->f_bfree = ((uint64_t)info.freeram + info.bufferram) * info.mem_unit / page;
  out->f_bavail = out->f_bfree;
  out->f_namelen = 255;
  out->f_fsid.__val[0] = file->st_dev;
  out->f_flags = 0x20 | 0x02 | 0x04; /* ST_VALID | ST_NOSUID | ST_NODEV */
  return 0;
}

static inline int statfs(const char *path, struct statfs *out) {
  struct stat file;
  return stat(path, &file) ? -1 : __c_volume(&file, out);
}

static inline int fstatfs(int fd, struct statfs *out) {
  struct stat file;
  return fstat(fd, &file) ? -1 : __c_volume(&file, out);
}

static inline int statfs64(const char *path, struct statfs64 *out) {
  struct statfs fs;
  if (statfs(path, &fs)) {
    return -1;
  }
  memcpy(out, &fs, sizeof fs);
  return 0;
}

static inline int fstatfs64(int fd, struct statfs64 *out) {
  struct statfs fs;
  if (fstatfs(fd, &fs)) {
    return -1;
  }
  memcpy(out, &fs, sizeof fs);
  return 0;
}
#endif
