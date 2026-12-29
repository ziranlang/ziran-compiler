#ifndef ZIRAN_C99_SYS_FILE_H
#define ZIRAN_C99_SYS_FILE_H
#include <fcntl.h>
#define LOCK_SH 1
#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

/* Locks follow an open description through dup. A conversion releases its
 * previous lock even if the new request conflicts with another open. */
static inline int flock(int fd, int op) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  int mode = op & ~LOCK_NB;
  if (mode != LOCK_SH && mode != LOCK_EX && mode != LOCK_UN) {
    return __c_path_error(EINVAL);
  }
  if (!d->file) {
    return __c_path_error(ENOTSUP);
  }
  d->file_lock = 0;
  if (mode == LOCK_UN) {
    return 0;
  }
  for (int i = 0; i < __C_FD_LIMIT; i++) {
    struct __c_description *other = __c_slots[i].description;
    if (other && other != d && other->file == d->file && other->file_lock &&
        (mode == LOCK_EX || other->file_lock == LOCK_EX)) {
      return __c_path_error((op & LOCK_NB) ? EWOULDBLOCK : ENOTSUP);
    }
  }
  d->file_lock = mode;
  return 0;
}
#endif
