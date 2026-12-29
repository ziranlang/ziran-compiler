#ifndef ZIRAN_C99_STATX_H
#define ZIRAN_C99_STATX_H
#include <__file_owner.h>
#include <linux/stat.h>

static inline int statx(int fd, const char *path, int flags, unsigned mask,
                        struct statx *out) {
  if ((flags &
       ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH | AT_NO_AUTOMOUNT | AT_STATX_SYNC_TYPE)) ||
      (flags & AT_STATX_SYNC_TYPE) == AT_STATX_SYNC_TYPE || (mask & STATX__RESERVED)) {
    return __c_path_error(EINVAL);
  }
  __c_file *file = __c_metadata_at(fd, path, flags);
  if (!file) {
    return -1;
  }
  if (!out) {
    return __c_path_error(EFAULT);
  }
  uid_t uid;
  gid_t gid;
  if (__c_file_identity(&uid, &gid) < 0) {
    return -1;
  }
  struct stat basic;
  if (__c_stat_file(file, &basic) < 0) {
    return -1;
  }
  memset(out, 0, sizeof *out);
  out->stx_mask = STATX_BASIC_STATS;
  out->stx_blksize = 4096;
  out->stx_nlink = basic.st_nlink;
  out->stx_uid = uid;
  out->stx_gid = gid;
  out->stx_mode = basic.st_mode;
  out->stx_ino = basic.st_ino;
  out->stx_size = basic.st_size;
  out->stx_blocks = (file->capacity + 511) / 512;
  out->stx_dev_minor = basic.st_dev;
  out->stx_atime.tv_sec = basic.st_atim.tv_sec;
  out->stx_atime.tv_nsec = basic.st_atim.tv_nsec;
  out->stx_ctime.tv_sec = basic.st_ctim.tv_sec;
  out->stx_ctime.tv_nsec = basic.st_ctim.tv_nsec;
  out->stx_mtime.tv_sec = basic.st_mtim.tv_sec;
  out->stx_mtime.tv_nsec = basic.st_mtim.tv_nsec;
  return 0;
}
#endif
