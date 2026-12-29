#ifndef ZIRAN_C99_MAPPING_H
#define ZIRAN_C99_MAPPING_H
#include <__sysconf.h>
#include <__page_state.h>
#include <__signal_core.h>
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 16
#define MAP_ANONYMOUS 32
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((void *)(intptr_t)-1)
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2

unsigned __c_future_lock;

static inline void *__c_page_address(void *address, size_t length, unsigned writing) {
  if (!length) {
    return address;
  }
  void *resolved = (void *)__c_page_span(address, length, writing, 1);
  if (!resolved) {
    for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
      uintptr_t offset = (uintptr_t)address - (uintptr_t)m->base;
      if (offset < m->length && length <= m->length - offset &&
          __C_PAST_MEMFD(m, (offset + length - 1) / m->page_size)) {
        raise(SIGBUS);
        abort();
      }
    }
    raise(SIGSEGV);
    abort();
  }
  return resolved;
}

static inline void *__c_map_error(int error) {
  errno = error;
  return MAP_FAILED;
}

static inline size_t __c_page_round(size_t length, size_t page) {
  if (length > SIZE_MAX - (page - 1)) {
    return 0;
  }
  return (length + page - 1) & ~(page - 1);
}

static inline void __c_map_restore(struct __c_mapping *m, size_t start, size_t size) {
  if (m->shared) {
    return;
  }
  size_t n = 0;
  /* Private ashmem views start zeroed even when shared views contain data. */
  if (m->file && !m->file->shared_region && (uint64_t)m->offset < m->file->length &&
      start < m->file->length - (size_t)m->offset) {
    size_t pos = (size_t)m->offset + start;
    n = m->file->length - pos;
    if (n > size) {
      n = size;
    }
    memcpy(m->base + start, m->file->data + pos, n);
  }
  if (n < size) {
    memset(m->base + start + n, 0, size - n);
  }
}

static inline void *__c_map_create(size_t length, size_t page, __c_file *file,
                                   off64_t offset, int prot, int shared) {
  if (file && file->shared_region &&
      ((uint64_t)offset > file->capacity || length > file->capacity - (size_t)offset)) {
    return __c_map_error(EINVAL);
  }
  if (!length || length > INT_MAX) {
    return __c_map_error(ENOMEM);
  }
  if (shared && file->memfd) {
    /* Reserve a whole last page, including on an initially empty file.
     * Further growth doubles capacity. Each access resolves the current
     * backing allocation so growing a mapped file cannot stale its views. */
    size_t storage = __c_page_round(file->length ? file->length : 1, page);
    if (!storage || storage > INT_MAX) {
      return __c_map_error(ENOMEM);
    }
    if (file->capacity < storage) {
      unsigned char *data = realloc(file->data, storage);
      if (!data) {
        return __c_map_error(ENOMEM);
      }
      memset(data + file->capacity, 0, storage - file->capacity);
      file->data = data;
      file->capacity = storage;
    }
  }
  struct __c_mapping *m = calloc(1, sizeof *m);
  if (!m) {
    return __c_map_error(ENOMEM);
  }
  m->pages = length / page;
  m->state = malloc(m->pages);
  m->base = aligned_alloc(page, length);
  if (!m->state || !m->base) {
    free(m->base);
    free(m->state);
    free(m);
    return __c_map_error(ENOMEM);
  }
  m->page_size = page;
  memset(m->state, __C_PAGE_LIVE | prot | __c_future_lock, m->pages);
  m->length = length;
  m->file = file;
  m->offset = offset;
  m->shared = shared;
  /* Reductions apply to future mappings. Keep each view's original ceiling. */
  m->allowed = file && file->shared_region ? file->region_prot : PROT_READ | PROT_WRITE;
  if (shared && file->memfd && (file->seals & (F_SEAL_WRITE | F_SEAL_FUTURE_WRITE))) {
    m->allowed = PROT_READ;
  }
  if (file) {
    file->handles++;
  }
  __c_map_restore(m, 0, length);
  m->next = __c_mappings;
  __c_mappings = m;
  return m->base;
}

static inline void *mmap64(void *hint, size_t length, int prot, int flags, int fd,
                           off64_t offset) {
  (void)hint;
  size_t page = getpagesize();
  if (!length || offset < 0 || offset % page || !(flags & (MAP_PRIVATE | MAP_SHARED))) {
    return __c_map_error(EINVAL);
  }
  if ((prot & ~(PROT_READ | PROT_WRITE)) ||
      (flags & ~(MAP_PRIVATE | MAP_SHARED | MAP_ANONYMOUS)) ||
      ((flags & MAP_SHARED) && (flags & (MAP_PRIVATE | MAP_ANONYMOUS)))) {
    return __c_map_error(ENOTSUP);
  }
  __c_file *file = NULL;
  if (!(flags & MAP_ANONYMOUS)) {
    struct __c_description *d = __c_get_io_fd(fd);
    if (!d) {
      return MAP_FAILED;
    }
    if ((d->flags & O_ACCMODE) == O_WRONLY) {
      return __c_map_error(EACCES);
    }
    if (!d->file || d->file->directory || (d->file->mode & 0170000) == 0010000) {
      return __c_map_error(ENODEV);
    }
    file = d->file;
    if ((flags & MAP_SHARED) && !file->shared_region) {
      if (!file->memfd) {
        return __c_map_error(ENOTSUP);
      }
      if ((prot & PROT_WRITE) && (file->seals & (F_SEAL_WRITE | F_SEAL_FUTURE_WRITE))) {
        return __c_map_error(EPERM);
      }
    }
    if (file->shared_region && (prot & ~file->region_prot)) {
      return __c_map_error(EPERM);
    }
  }
  return __c_map_create(__c_page_round(length, page), page, file, offset, prot,
                        flags & MAP_SHARED);
}

/* The LP32 kernel offset counts 4096-byte units. Widen before scaling. */
static inline void *__mmap2(void *hint, size_t length, int prot, int flags, int fd,
                            size_t pages) {
  return mmap64(hint, length, prot, flags, fd, (off64_t)(uint32_t)pages * 4096);
}

static inline void *mmap(void *hint, size_t length, int prot, int flags, int fd,
                         off_t offset) {
  return mmap64(hint, length, prot, flags, fd, offset);
}

/* Traverse only existing pages. A hole is valid for munmap, but syncing
 * or advising the same range reports ENOMEM. */
#define __C_UNMAP 1
#define __C_DISCARD 2

static inline int __c_map_range(void *address, size_t length, int operation) {
  size_t page = getpagesize();
  uintptr_t start = (uintptr_t)address;
  if (start % page || (!length && operation == __C_UNMAP)) {
    return __c_path_error(EINVAL);
  }
  if (!length) {
    return 0;
  }
  size_t size = __c_page_round(length, page);
  if (!size || start + size < start) {
    return __c_path_error(ENOMEM);
  }
  size_t found = 0;
  struct __c_mapping **slot = &__c_mappings;
  while (*slot) {
    struct __c_mapping *m = *slot;
    uintptr_t base = (uintptr_t)m->base;
    if (base < start + size && start < base + m->length) {
      size_t first = start > base ? (start - base) / page : 0;
      size_t end = start + size < base + m->length ? (start + size - base) / page
                                                   : m->length / page;
      for (size_t i = first; i < end; i++) {
        if (!m->state[i]) {
          continue;
        }
        found++;
        if (operation == __C_DISCARD) {
          unsigned state = m->state[i];
          if (state & __C_PAGE_LOCKED) {
            return __c_path_error(EINVAL);
          }
          m->state[i] |= PROT_WRITE;
          __c_map_restore(m, i * page, page);
          m->state[i] = state & ~__C_PAGE_RESIDENT;
        }
        if (operation == __C_UNMAP) {
          m->state[i] = 0;
          m->pages--;
        }
      }
    }
    if (!m->pages) {
      *slot = m->next;
      if (m->file) {
        m->file->handles--;
        __c_dispose(m->file);
      }
      free(m->state);
      free(m->base);
      free(m);
    } else {
      slot = &m->next;
    }
  }
  if (operation != __C_UNMAP && found != size / page) {
    return __c_path_error(ENOMEM);
  }
  return 0;
}

static inline int munmap(void *address, size_t length) {
  return __c_map_range(address, length, __C_UNMAP);
}

static inline void *mremap(void *address, size_t old_size, size_t new_size, int flags,
                           ...) {
  size_t page = getpagesize();
  if ((uintptr_t)address % page || !new_size || !old_size ||
      (flags & ~(MREMAP_MAYMOVE | MREMAP_FIXED))) {
    return __c_map_error(EINVAL);
  }
  if (flags & MREMAP_FIXED) {
    return __c_map_error(flags & MREMAP_MAYMOVE ? ENOTSUP : EINVAL);
  }
  size_t old = __c_page_round(old_size, page), length = __c_page_round(new_size, page);
  if (!old || !length) {
    return __c_map_error(ENOMEM);
  }
  struct __c_mapping *m = __c_mappings;
  while (m) {
    uintptr_t delta = (uintptr_t)address - (uintptr_t)m->base;
    if (delta < m->length && old <= m->length - delta) {
      break;
    }
    m = m->next;
  }
  if (!m || __c_map_range(address, old, 0)) {
    return __c_map_error(EFAULT);
  }
  unsigned char *p = address;
  if (length <= old) {
    if (length < old) {
      munmap(p + length, old - length);
    }
    return address;
  }
  if (!(flags & MREMAP_MAYMOVE)) {
    return __c_map_error(ENOMEM);
  }
  size_t start = (uintptr_t)address - (uintptr_t)m->base;
  if ((uint64_t)m->offset > INT64_MAX - start) {
    return __c_map_error(EOVERFLOW);
  }
  void *result = __c_map_create(length, page, m->file, m->offset + start,
                                PROT_READ | PROT_WRITE, m->shared);
  if (result == MAP_FAILED) {
    return result;
  }
  /* Relocation copies backing storage without changing residency or
   * requiring the caller to be able to read protected pages. */
  struct __c_mapping *moved = __c_mappings;
  moved->allowed = m->allowed;
  size_t first = start / page, count = old / page;
  for (size_t i = 0; i < count; i++) {
    unsigned state = m->state[first + i];
    if (!m->shared) {
      m->state[first + i] |= PROT_READ;
      memcpy(moved->base + i * page, p + i * page, page);
    }
    moved->state[i] = state;
  }
  unsigned tail = moved->state[count - 1] & ~__C_PAGE_RESIDENT;
  if ((tail & __C_PAGE_LOCKED) && !(tail & __C_PAGE_ONFAULT)) {
    tail |= __C_PAGE_RESIDENT;
  }
  memset(moved->state + count, tail, moved->pages - count);
  munmap(address, old);
  return result;
}
#endif
