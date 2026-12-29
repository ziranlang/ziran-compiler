#ifndef ZIRAN_C99_SYS_MMAN_H
#define ZIRAN_C99_SYS_MMAN_H
#include <fcntl.h>
#include <linux/memfd.h>

/* Each invocation creates an unlinked inode. The diagnostic name is never
 * resolved as a path. Descriptor aliases and pipe spans own its lifetime. */
static inline int memfd_create(const char *name, unsigned flags) {
  if (flags & ~(MFD_CLOEXEC | MFD_ALLOW_SEALING | MFD_HUGETLB | MFD_NOEXEC_SEAL |
                MFD_EXEC) ||
      ((flags & MFD_NOEXEC_SEAL) && (flags & MFD_EXEC))) {
    return __c_path_error(EINVAL);
  }
  if (!name) {
    return __c_path_error(EFAULT);
  }
  if (strlen(name) > 249) {
    return __c_path_error(EINVAL);
  }
  if (flags & MFD_HUGETLB) {
    return __c_path_error(ENOTSUP);
  }
  int fd = __c_free_fd(0);
  if (fd < 0) {
    return -1;
  }
  struct __c_description *d = calloc(1, sizeof *d);
  __c_file *file = calloc(1, sizeof *file);
  if (!d || !file) {
    free(d);
    free(file);
    return __c_path_error(ENOMEM);
  }
  __c_record_owner(file);
  file->memfd = 1;
  file->handles = 1;
  file->ino = __c_next_ino++;
  file->mode = 0100777;
  file->modified = file->accessed = file->changed = __c_file_time();
  if (flags & MFD_NOEXEC_SEAL) {
    file->mode &= ~0111;
    file->seals = F_SEAL_EXEC;
  } else if (!(flags & MFD_ALLOW_SEALING)) {
    file->seals = F_SEAL_SEAL;
  }
  d->file = file;
  d->references = 1;
  d->flags = O_RDWR;
  __c_slots[fd].description = d;
  __c_slots[fd].flags = (flags & MFD_CLOEXEC) ? FD_CLOEXEC : 0;
  return fd;
}

#include <__mapping.h>
#include <__map_advice.h>
#include <__page_control.h>
#endif
