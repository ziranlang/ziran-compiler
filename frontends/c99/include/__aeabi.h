#ifndef ZIRAN_C99_AEABI_H
#define ZIRAN_C99_AEABI_H

#include <string.h>

/* ARM EABI suffixes describe pointer alignment, not a length multiple.
 * The fill helpers receive the byte count before the fill value. */

static inline void __aeabi_memcpy(void *dst, const void *src, size_t n) {
  memcpy(dst, src, n);
}

static inline void __aeabi_memcpy4(void *dst, const void *src, size_t n) {
  memcpy(dst, src, n);
}

static inline void __aeabi_memcpy8(void *dst, const void *src, size_t n) {
  memcpy(dst, src, n);
}

static inline void __aeabi_memmove(void *dst, const void *src, size_t n) {
  memmove(dst, src, n);
}

static inline void __aeabi_memmove4(void *dst, const void *src, size_t n) {
  memmove(dst, src, n);
}

static inline void __aeabi_memmove8(void *dst, const void *src, size_t n) {
  memmove(dst, src, n);
}

static inline void __aeabi_memclr(void *dst, size_t n) {
  memset(dst, 0, n);
}

static inline void __aeabi_memclr4(void *dst, size_t n) {
  memset(dst, 0, n);
}

static inline void __aeabi_memclr8(void *dst, size_t n) {
  memset(dst, 0, n);
}

static inline void __aeabi_memset(void *dst, size_t n, int value) {
  memset(dst, value, n);
}

static inline void __aeabi_memset4(void *dst, size_t n, int value) {
  memset(dst, value, n);
}

static inline void __aeabi_memset8(void *dst, size_t n, int value) {
  memset(dst, value, n);
}

#endif
