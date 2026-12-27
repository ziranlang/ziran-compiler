#ifndef ZIRAN_C99_SYS_SENDFILE_H
#define ZIRAN_C99_SYS_SENDFILE_H
#include <fcntl.h>

static inline ssize_t sendfile64(int out, int in, off64_t *offset, size_t count) {
  if (count > 0x7ffff000U) {
    count = 0x7ffff000U;
  }
  ssize_t total = 0;
  do {
    ssize_t n = __c_transfer(in, offset, out, NULL, count, 0);
    if (n <= 0) {
      return total ? total : n;
    }
    total += n;
    count -= n;
    /* A write through another handle of this inode can extend the input
     * past its previous EOF. Only that case can supply more bytes. */
    if (__c_slots[in].description->file != __c_slots[out].description->file) {
      break;
    }
  } while (count);
  return total;
}

static inline ssize_t sendfile(int out, int in, off_t *offset, size_t count) {
  return sendfile64(out, in, offset, count);
}
#endif
