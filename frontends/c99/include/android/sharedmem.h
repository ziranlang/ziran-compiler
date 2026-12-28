#ifndef ZIRAN_C99_ANDROID_SHAREDMEM_H
#define ZIRAN_C99_ANDROID_SHAREDMEM_H
#include <sys/mman.h>

/* Each region owns one anonymous inode. The name is diagnostic only and
 * never selects an existing region. The last descriptor or mapping frees it. */
static inline int ASharedMemory_create(const char *name, size_t size) {
  (void)name;
  if (!size) {
    return -EINVAL;
  }
  size_t capacity = __c_page_round(size, getpagesize());
  if (!capacity || capacity > INT_MAX) {
    return __c_path_error(ENOMEM);
  }
  int fd = memfd_create("ashmem", MFD_CLOEXEC);
  if (fd < 0) {
    return -1;
  }
  __c_file *file = __c_slots[fd].description->file;
  file->data = calloc(1, capacity);
  if (!file->data) {
    close(fd);
    return __c_path_error(ENOMEM);
  }
  file->length = size;
  file->capacity = capacity;
  file->memfd = 0;
  file->seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE;
  file->shared_region = 1;
  file->region_prot = PROT_READ | PROT_WRITE | PROT_EXEC;
  return fd;
}

static inline __c_file *__c_shared_region(int fd) {
  struct __c_description *d = __c_get_fd(fd);
  if (!d) {
    return NULL;
  }
  if (!d->file || !d->file->shared_region) {
    errno = ENOTTY;
    return NULL;
  }
  return d->file;
}

static inline size_t ASharedMemory_getSize(int fd) {
  __c_file *file = __c_shared_region(fd);
  return file ? file->length : 0;
}

static inline int ASharedMemory_setProt(int fd, int prot) {
  __c_file *file = __c_shared_region(fd);
  if (!file) {
    return -1;
  }
  if (prot & ~file->region_prot) {
    return __c_path_error(EINVAL);
  }
  file->region_prot = prot;
  return 0;
}
#endif
