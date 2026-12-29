/* Instantiate the byte and wide variants in string.h and wchar.h. */
#include <errno.h>
void *__c_malloc(size_t);

static inline size_t __str(nlen)(const __unit *s, size_t limit) {
  size_t n = 0;
  while (n < limit && s[n]) {
    n++;
  }
  return n;
}

#ifdef __end
static inline __unit *__end(cpy)(__unit *dst, const __unit *src) {
  while ((*dst = *src)) {
    dst++;
    src++;
  }
  return dst;
}

static inline __unit *__end(ncpy)(__unit *dst, const __unit *src, size_t n) {
  size_t used = __str(nlen)(src, n);
  __str(ncpy)(dst, src, n);
  return dst + used;
}
#undef __end
#endif

static inline __unit *__str(_duplicate)(const __unit *src, size_t n) {
  if (n >= (size_t)-1 / sizeof(__unit)) {
    errno = ENOMEM;
    return NULL;
  }
  __unit *copy = __c_malloc((n + 1) * sizeof(__unit));
  if (copy) {
    memcpy(copy, src, n * sizeof(__unit));
    copy[n] = 0;
  } else {
    errno = ENOMEM;
  }
  return copy;
}

static inline __unit *__str(dup)(const __unit *src) {
  return __str(_duplicate)(src, __str(len)(src));
}

#undef __unit
#undef __str
