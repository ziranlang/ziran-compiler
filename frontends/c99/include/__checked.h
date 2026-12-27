/* Explicit Bionic checked entry points. Validate lengths before calling the
 * underlying byte operations, including the NUL for unbounded strings. */
#include <stdlib.h>

static inline void __c_require_space(size_t count, size_t available) {
  if (count > available) {
    abort();
  }
}

static inline size_t __strlen_chk(const char *s, size_t available) {
  size_t length = strnlen(s, available);
  if (length == available) {
    abort();
  }
  return length;
}

static inline char *__strchr_chk(const char *s, int c, size_t available) {
  for (size_t i = 0; i < available; i++) {
    if (s[i] == (char)c) {
      return (char *)(s + i);
    }
    if (!s[i]) {
      return NULL;
    }
  }
  abort();
  return NULL;
}

static inline char *__strrchr_chk(const char *s, int c, size_t available) {
  __strlen_chk(s, available);
  return strrchr(s, c);
}

static inline void *__memcpy_chk(void *buffer, const void *value, size_t count,
                                 size_t available) {
  __c_require_space(count, available);
  return memcpy(buffer, value, count);
}

static inline void *__memmove_chk(void *buffer, const void *value, size_t count,
                                  size_t available) {
  __c_require_space(count, available);
  return memmove(buffer, value, count);
}

static inline void *__mempcpy_chk(void *buffer, const void *value, size_t count,
                                  size_t available) {
  __c_require_space(count, available);
  return mempcpy(buffer, value, count);
}

static inline void *__memset_chk(void *buffer, int value, size_t count,
                                 size_t available) {
  __c_require_space(count, available);
  return memset(buffer, value, count);
}

static inline void *__memchr_chk(const void *buffer, int value, size_t count,
                                 size_t available) {
  __c_require_space(count, available);
  return memchr(buffer, value, count);
}

static inline void *__memrchr_chk(const void *buffer, int value, size_t count,
                                  size_t available) {
  __c_require_space(count, available);
  return memrchr(buffer, value, count);
}

static inline char *__strcpy_chk(char *dst, const char *src, size_t available) {
  __strlen_chk(src, available);
  return strcpy(dst, src);
}

static inline char *__stpcpy_chk(char *dst, const char *src, size_t available) {
  __strlen_chk(src, available);
  return stpcpy(dst, src);
}

static inline char *__strncpy_chk(char *dst, const char *src, size_t count,
                                  size_t available) {
  __c_require_space(count, available);
  return strncpy(dst, src, count);
}

static inline char *__strncpy_chk2(char *dst, const char *src, size_t count,
                                   size_t available, size_t readable) {
  __c_require_space(count, available);
  if (readable < count) {
    __strlen_chk(src, readable);
  }
  /* Both Bionic chk2 variants return dst after copying and padding. */
  return strncpy(dst, src, count);
}

static inline char *__stpncpy_chk(char *dst, const char *src, size_t count,
                                  size_t available) {
  __c_require_space(count, available);
  return stpncpy(dst, src, count);
}

static inline char *__stpncpy_chk2(char *dst, const char *src, size_t count,
                                   size_t available, size_t readable) {
  return __strncpy_chk2(dst, src, count, available, readable);
}

static inline size_t __strlcpy_chk(char *dst, const char *src, size_t count,
                                   size_t available) {
  __c_require_space(count, available);
  return strlcpy(dst, src, count);
}

static inline size_t __strlcat_chk(char *dst, const char *src, size_t count,
                                   size_t available) {
  __c_require_space(count, available);
  return strlcat(dst, src, count);
}

static inline char *__strcat_chk(char *dst, const char *src, size_t available) {
  size_t used = __strlen_chk(dst, available);
  __strlen_chk(src, available - used);
  return strcat(dst, src);
}

static inline char *__strncat_chk(char *dst, const char *src, size_t count,
                                  size_t available) {
  size_t used = __strlen_chk(dst, available);
  __c_require_space(strnlen(src, count), available - used - 1);
  return strncat(dst, src, count);
}
