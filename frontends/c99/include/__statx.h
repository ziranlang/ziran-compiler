#ifndef ZIRAN_C99_STATX_H
#define ZIRAN_C99_STATX_H
#include <__file_owner.h>

#define STATX_TYPE 0x0001U
#define STATX_MODE 0x0002U
#define STATX_NLINK 0x0004U
#define STATX_UID 0x0008U
#define STATX_GID 0x0010U
#define STATX_ATIME 0x0020U
#define STATX_MTIME 0x0040U
#define STATX_CTIME 0x0080U
#define STATX_INO 0x0100U
#define STATX_SIZE 0x0200U
#define STATX_BLOCKS 0x0400U
#define STATX_BASIC_STATS 0x07ffU
#define STATX_BTIME 0x0800U
#define STATX_ALL 0x0fffU
#define STATX_MNT_ID 0x1000U
#define STATX_DIOALIGN 0x2000U
#define STATX_MNT_ID_UNIQUE 0x4000U
#define STATX_SUBVOL 0x8000U
#define STATX_WRITE_ATOMIC 0x10000U
#define STATX__RESERVED 0x80000000U

struct statx_timestamp {
  int64_t tv_sec;
  uint32_t tv_nsec;
  int32_t __reserved;
};

/* Fixed Linux UAPI layout, including space for fields the image filesystem
 * does not report. Only fields in stx_mask carry a result. */
struct statx {
  uint32_t stx_mask, stx_blksize;
  uint64_t stx_attributes;
  uint32_t stx_nlink, stx_uid, stx_gid;
  uint16_t stx_mode, __spare0;
  uint64_t stx_ino, stx_size, stx_blocks, stx_attributes_mask;
  struct statx_timestamp stx_atime, stx_btime, stx_ctime, stx_mtime;
  uint32_t stx_rdev_major, stx_rdev_minor, stx_dev_major, stx_dev_minor;
  uint64_t stx_mnt_id;
  uint32_t stx_dio_mem_align, stx_dio_offset_align;
  uint64_t stx_subvol;
  uint32_t stx_atomic_write_unit_min, stx_atomic_write_unit_max,
      stx_atomic_write_segments_max, __spare1;
  uint64_t __spare3[9];
};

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
