#ifndef ZIRAN_C99_PATHCONF_H
#define ZIRAN_C99_PATHCONF_H
#define _PC_FILESIZEBITS 0
#define _PC_LINK_MAX 1
#define _PC_MAX_CANON 2
#define _PC_MAX_INPUT 3
#define _PC_NAME_MAX 4
#define _PC_PATH_MAX 5
#define _PC_PIPE_BUF 6
#define _PC_2_SYMLINKS 7
#define _PC_ALLOC_SIZE_MIN 8
#define _PC_REC_INCR_XFER_SIZE 9
#define _PC_REC_MAX_XFER_SIZE 10
#define _PC_REC_MIN_XFER_SIZE 11
#define _PC_REC_XFER_ALIGN 12
#define _PC_SYMLINK_MAX 13
#define _PC_CHOWN_RESTRICTED 14
#define _PC_NO_TRUNC 15
#define _PC_VDISABLE 16
#define _PC_ASYNC_IO 17
#define _PC_PRIO_IO 18
#define _PC_SYNC_IO 19

/* Path lookup comes first, even for an unknown selector. An indeterminate
 * limit returns -1 without changing errno, unlike an invalid selector. */
static inline long __c_path_limit(int key, int filesystem) {
  switch (key) {
  case _PC_FILESIZEBITS:
    return 64;
  case _PC_LINK_MAX:
    return filesystem ? __C_LINK_MAX : 127;
  case _PC_MAX_CANON:
  case _PC_MAX_INPUT:
    return 255;
  case _PC_NAME_MAX:
    return NAME_MAX;
  case _PC_PATH_MAX:
    return PATH_MAX;
  case _PC_PIPE_BUF:
    return __C_PIPE_ATOMIC;
  case _PC_ALLOC_SIZE_MIN:
  case _PC_REC_MIN_XFER_SIZE:
  case _PC_REC_XFER_ALIGN:
    return 4096;
  case _PC_CHOWN_RESTRICTED:
  case _PC_NO_TRUNC:
  case _PC_2_SYMLINKS:
    return 1;
  case _PC_VDISABLE:
    return 0;
  case _PC_REC_INCR_XFER_SIZE:
  case _PC_REC_MAX_XFER_SIZE:
  case _PC_SYMLINK_MAX:
  case _PC_ASYNC_IO:
  case _PC_PRIO_IO:
  case _PC_SYNC_IO:
    return -1;
  default:
    return __c_path_error(EINVAL);
  }
}

static inline long pathconf(const char *path, int key) {
  if (!__c_find_path(path, 1)) {
    return -1;
  }
  return __c_path_limit(key, 1);
}

static inline long fpathconf(int fd, int key) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return -1;
  }
  return __c_path_limit(key, d->file && !d->file->memfd);
}

/* Image files, pipes and standard channels are not terminals. Check the
 * descriptor before considering the size or touching the caller's buffer. */
static inline int ttyname_r(int fd, char *buf, size_t size) {
  if (!isatty(fd)) {
    return errno;
  }
  struct __c_description *d = __c_get_fd(fd);
  if (!d->file || !d->file->name) {
    return errno = ENODEV;
  }
  if (strlen(d->file->name) >= size) {
    return errno = ERANGE;
  }
  strcpy(buf, d->file->name);
  return 0;
}

static inline char *ttyname(int fd) {
  static char name[PATH_MAX];
  return ttyname_r(fd, name, sizeof name) ? NULL : name;
}
#endif
