#ifndef ZIRAN_C99_PAGE_CONTROL_H
#define ZIRAN_C99_PAGE_CONTROL_H
#define MLOCK_ONFAULT 1
#define MCL_CURRENT 1
#define MCL_FUTURE 2
#define MCL_ONFAULT 4

/* Protection and residency queries require an aligned base. Lock operations
 * cover every page intersecting the byte range. Reject holes before changing
 * state or writing the result vector. */
static inline int __c_page_control(const void *address, size_t length, int align,
                                   unsigned clear, unsigned set, unsigned char *vec) {
  size_t page = getpagesize();
  uintptr_t start = (uintptr_t)address;
  size_t skip = start % page;
  if (align && skip) {
    return __c_path_error(EINVAL);
  }
  if (!length) {
    return 0;
  }
  if (length > SIZE_MAX - skip) {
    return __c_path_error(ENOMEM);
  }
  start -= skip;
  length = __c_page_round(length + skip, page);
  if (!length || __c_map_range((void *)start, length, 0)) {
    return __c_path_error(ENOMEM);
  }
  /* Reject an attempted permission increase before changing any view. */
  if (clear == (PROT_READ | PROT_WRITE)) {
    for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
      uintptr_t base = (uintptr_t)m->base;
      if (base < start + length && base + m->length > start && (set & ~m->allowed)) {
        return __c_path_error(EACCES);
      }
    }
  }
  for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
    uintptr_t base = (uintptr_t)m->base;
    if (base >= start + length || base + m->length <= start) {
      continue;
    }
    size_t first = base < start ? (start - base) / page : 0;
    size_t end = base + m->length < start + length ? m->length / page
                                                   : (start + length - base) / page;
    for (size_t i = first; i < end; i++) {
      if (vec) {
        vec[(base + i * page - start) / page] = !!(m->state[i] & __C_PAGE_RESIDENT);
      } else {
        m->state[i] = (m->state[i] & ~clear) | set;
      }
    }
  }
  return 0;
}

static inline int mincore(void *address, size_t length, unsigned char *vec) {
  if (!vec && length) {
    return __c_path_error(EFAULT);
  }
  return __c_page_control(address, length, 1, 0, 0, vec);
}

static inline int mprotect(void *address, size_t length, int prot) {
  if (prot & ~(PROT_READ | PROT_WRITE)) {
    return __c_path_error(prot & ~7 ? EINVAL : ENOTSUP);
  }
  return __c_page_control(address, length, 1, PROT_READ | PROT_WRITE, prot, NULL);
}

#define __C_LOCK_BITS (__C_PAGE_LOCKED | __C_PAGE_ONFAULT)

static inline unsigned __c_lock_flags(int lazy) {
  return __C_PAGE_LOCKED | (lazy ? __C_PAGE_ONFAULT : __C_PAGE_RESIDENT);
}

static inline int mlock2(const void *address, size_t length, int flags) {
  if (flags & ~MLOCK_ONFAULT) {
    return __c_path_error(EINVAL);
  }
  return __c_page_control(address, length, 0, __C_LOCK_BITS, __c_lock_flags(flags),
                          NULL);
}

static inline int mlock(const void *address, size_t length) {
  return mlock2(address, length, 0);
}

static inline int munlock(const void *address, size_t length) {
  return __c_page_control(address, length, 0, __C_LOCK_BITS, 0, NULL);
}

static inline void __c_lock_current(unsigned flags) {
  for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
    for (size_t i = 0; i < m->length / m->page_size; i++) {
      if (m->state[i]) {
        m->state[i] = (m->state[i] & ~__C_LOCK_BITS) | flags;
      }
    }
  }
}

static inline int mlockall(int flags) {
  if (!(flags & (MCL_CURRENT | MCL_FUTURE)) ||
      (flags & ~(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT))) {
    return __c_path_error(EINVAL);
  }
  unsigned lock = __c_lock_flags(flags & MCL_ONFAULT);
  __c_future_lock = flags & MCL_FUTURE ? lock : 0;
  if (flags & MCL_CURRENT) {
    __c_lock_current(lock);
  }
  return 0;
}

static inline int munlockall(void) {
  __c_future_lock = 0;
  __c_lock_current(0);
  return 0;
}
#endif
