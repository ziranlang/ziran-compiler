#ifndef ZIRAN_C99_FILE_OWNER_H
#define ZIRAN_C99_FILE_OWNER_H
#include <__identity.h>

static inline __c_file *__c_metadata_fd(int fd) {
  struct __c_description *d = __c_get_fd(fd);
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
      return fd == AT_FDCWD ? __c_find_path(".", 1) : __c_metadata_fd(fd);
    }
    errno = path ? ENOENT : EFAULT;
    return NULL;
  }
  char joined[FILENAME_MAX];
  path = __c_at_path(fd, path, joined);
  return path ? __c_find_path(path, !(flags & AT_SYMLINK_NOFOLLOW)) : NULL;
}

/* The image namespace maps just the caller's effective UID and GID.
 * Reject unmapped IDs. No operation changes host filesystem ownership. */
static inline int __c_file_identity(uid_t *uid, gid_t *gid) {
  zx_value values;
  if (__c_identity(1, 0, &values) < 0) {
    return -1;
  }
  *uid = (uid_t)(long)zxv_as_number(zxv_get(values, zxv_number(2)));
  if (__c_identity(2, 0, &values) < 0) {
    return -1;
  }
  *gid = (gid_t)(long)zxv_as_number(zxv_get(values, zxv_number(2)));
  return 0;
}

static inline int __c_chown_file(__c_file *file, uid_t owner, gid_t group) {
  if (!file) {
    return -1;
  }
  /* A request to retain both IDs still updates mode and ctime. It needs no
   * identity mapping, including on hosts with no process credential API. */
  if (owner != (uid_t)-1 || group != (gid_t)-1) {
    uid_t uid;
    gid_t gid;
    if (__c_file_identity(&uid, &gid) < 0) {
      return -1;
    }
    if ((owner != (uid_t)-1 && owner != uid) || (group != (gid_t)-1 && group != gid)) {
      return __c_path_error(EINVAL);
    }
  }
  /* Linux drops set-user-ID on non-directories and set-group-ID only
   * when group execute is present, including unchanged ownership. */
  if (!file->directory) {
    file->mode &= ~04000U;
    if (file->mode & 0010) {
      file->mode &= ~02000U;
    }
  }
  file->changed = __c_file_time();
  return 0;
}

static inline int fchownat(int fd, const char *path, uid_t owner, gid_t group,
                           int flags) {
  if (flags & ~(AT_EMPTY_PATH | AT_SYMLINK_NOFOLLOW)) {
    return __c_path_error(EINVAL);
  }
  return __c_chown_file(__c_metadata_at(fd, path, flags), owner, group);
}

static inline int chown(const char *path, uid_t owner, gid_t group) {
  return fchownat(AT_FDCWD, path, owner, group, 0);
}

static inline int lchown(const char *path, uid_t owner, gid_t group) {
  return fchownat(AT_FDCWD, path, owner, group, AT_SYMLINK_NOFOLLOW);
}

static inline int fchown(int fd, uid_t owner, gid_t group) {
  return __c_chown_file(__c_metadata_fd(fd), owner, group);
}
#endif
