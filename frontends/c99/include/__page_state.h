#ifndef ZIRAN_C99_PAGE_STATE_H
#define ZIRAN_C99_PAGE_STATE_H

/* A zero byte marks a hole. The low two bits are the read/write permissions. */
#define __C_PAGE_READ 1
#define __C_PAGE_WRITE 2
#define __C_PAGE_LIVE 4
#define __C_PAGE_RESIDENT 8
#define __C_PAGE_LOCKED 16
#define __C_PAGE_ONFAULT 32

struct __c_mapping {
  unsigned char *base, *state;
  size_t length, pages, page_size;
  __c_file *file;
  int shared, allowed;
  off64_t offset;
  struct __c_mapping *next;
};
struct __c_mapping *__c_mappings;

/* Truncation invalidates complete pages in every shared memfd view. The
 * final partial page is still accessible, without increasing the file size. */
#define __C_PAST_MEMFD(m, last)                                                        \
  ((m)->shared && (m)->file->memfd &&                                                  \
   (uint64_t)(m)->offset + (last) * (m)->page_size >= (m)->file->length)

/* The C frontend calls this through __c_page_address at dereference, never
 * when computing a pointer. Descriptor transfers validate without touching
 * pages so that a failed or short transfer does not populate the buffer.
 * Return a boolean for validation and the resolved pointer for a real access.
 * Keep this path free of address-taken locals. Allocating a stack frame here
 * would itself access page-checked memory when sigaltstack is enabled. */
static inline uintptr_t __c_page_span(const void *address, size_t length,
                                      unsigned writing, int touch) {
  if (!length) {
    return 1;
  }
  for (struct __c_mapping *m = __c_mappings; m; m = m->next) {
    uintptr_t start = (uintptr_t)address - (uintptr_t)m->base;
    if (start >= m->length) {
      continue;
    }
    if (length > m->length - start) {
      return 0;
    }
    size_t last = (start + length - 1) / m->page_size;
    if (__C_PAST_MEMFD(m, last)) {
      return 0;
    }
    for (size_t i = start / m->page_size; i <= last; i++) {
      if (!(m->state[i] & (writing ? __C_PAGE_WRITE : __C_PAGE_READ))) {
        return 0;
      }
      if (touch) {
        m->state[i] |= __C_PAGE_RESIDENT;
      }
    }
    /* Check every page in the view before resolving the backing bytes. */
    if (touch && m->shared) {
      return (uintptr_t)(m->file->data + (size_t)m->offset + start);
    }
    break;
  }
  return touch ? (uintptr_t)address : 1;
}
#endif
