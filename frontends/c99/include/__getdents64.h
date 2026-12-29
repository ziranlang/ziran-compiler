#ifndef ZIRAN_C99_GETDENTS64_H
#define ZIRAN_C99_GETDENTS64_H
#include <__dir_entries.h>

/* Linux dirent64 has a 19-byte prefix and an eight-byte aligned record size.
 * The caller's buffer need not be aligned. Only commit complete records. */
static inline long __c_getdents64(int fd, unsigned char *buffer, unsigned count) {
  struct __c_description *d = __c_get_io_fd(fd);
  if (!d) {
    return -1;
  }
  __c_file *dir = d->file;
  if (!dir || !dir->directory) {
    return __c_path_error(ENOTDIR);
  }
  if (!dir->name) {
    return __c_path_error(ENOENT);
  }
  unsigned used = 0;
  __c_file *cursor = __c_files;
  const char *leaf;
  for (off64_t index = 0;; ++index) {
    __c_file *file = __c_dir_next(dir, &cursor, index, &leaf);
    if (!file) {
      break;
    }
    if (index < d->offset) {
      continue;
    }
    size_t size = strlen(leaf) + 1;
    uint16_t length = (19 + size + 7) & ~7U;
    if (length > count - used) {
      if (!used) {
        return __c_path_error(EINVAL);
      }
      break;
    }
    if (!buffer || (__c_mappings && !__c_page_span(buffer + used, length, 1, 0))) {
      if (!used) {
        return __c_path_error(EFAULT);
      }
      break;
    }
    unsigned char *record = buffer + used;
    uint64_t ino = file->ino;
    int64_t next = index + 1;
    memcpy(record, &ino, 8);
    memcpy(record + 8, &next, 8);
    memcpy(record + 16, &length, 2);
    record[18] = __C_IFTODT(file->mode);
    memcpy(record + 19, leaf, size);
    used += length;
    d->offset = next;
  }
  dir->accessed = __c_file_time();
  dir->accessed_ns = 0;
  __c_file_event(dir, dir->name, __C_IN_ACCESS, 0);
  return used;
}
#endif
