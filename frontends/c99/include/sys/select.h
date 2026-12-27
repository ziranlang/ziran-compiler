#ifndef ZIRAN_SYS_SELECT_H
#define ZIRAN_SYS_SELECT_H
#include <stdlib.h>
#include <string.h>

#define FD_SETSIZE 1024

typedef struct {
  unsigned long words[FD_SETSIZE / (8 * sizeof(unsigned long))];
} fd_set;

static inline size_t __c_fd_index(int fd, size_t size) {
  if (fd < 0 || fd >= FD_SETSIZE || size < sizeof(fd_set)) {
    abort();
  }
  return (size_t)fd / (8 * sizeof(unsigned long));
}

static inline unsigned long __c_fd_mask(int fd) {
  return 1UL << (fd % (8 * sizeof(unsigned long)));
}

static inline void __FD_SET_chk(int fd, fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  set->words[i] |= __c_fd_mask(fd);
}

static inline void __FD_CLR_chk(int fd, fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  set->words[i] &= ~__c_fd_mask(fd);
}

static inline int __FD_ISSET_chk(int fd, const fd_set *set, size_t size) {
  size_t i = __c_fd_index(fd, size);
  return (set->words[i] & __c_fd_mask(fd)) != 0;
}

#define FD_ZERO(set) ((void)memset((set), 0, sizeof(fd_set)))
#define FD_SET(fd, set) __FD_SET_chk((fd), (set), sizeof(fd_set))
#define FD_CLR(fd, set) __FD_CLR_chk((fd), (set), sizeof(fd_set))
#define FD_ISSET(fd, set) __FD_ISSET_chk((fd), (set), sizeof(fd_set))
#endif
