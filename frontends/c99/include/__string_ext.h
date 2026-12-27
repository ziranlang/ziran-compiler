/* Instantiate the byte and wide variants in string.h and wchar.h. */
static inline size_t __str(nlen)(const __unit *s, size_t limit) {
  size_t n = 0;
  while (n < limit && s[n]) {
    n++;
  }
  return n;
}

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

static inline size_t __str(lcpy)(__unit *dst, const __unit *src, size_t size) {
  size_t length = __str(len)(src);
  if (size) {
    size_t used = length < size ? length : size - 1;
    memcpy(dst, src, used * sizeof(__unit));
    dst[used] = 0;
  }
  return length;
}

static inline size_t __str(lcat)(__unit *dst, const __unit *src, size_t size) {
  size_t used = __str(nlen)(dst, size);
  if (used == size) {
    return used + __str(len)(src);
  }
  return used + __str(lcpy)(dst + used, src, size - used);
}

static inline __unit *__str(_duplicate)(const __unit *src, size_t n) {
  if (n >= (size_t)-1 / sizeof(__unit)) {
    return NULL;
  }
  __unit *copy = __c_malloc((n + 1) * sizeof(__unit));
  if (copy) {
    memcpy(copy, src, n * sizeof(__unit));
    copy[n] = 0;
  }
  return copy;
}

static inline __unit *__str(dup)(const __unit *src) {
  return __str(_duplicate)(src, __str(len)(src));
}

/* The portable C locale folds ASCII and leaves other code units alone. */
static inline int __str(ncasecmp)(const __unit *a, const __unit *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    int left = tolower((__ordinal)a[i]);
    int right = tolower((__ordinal)b[i]);
    if (left != right) {
      return left < right ? -1 : 1;
    }
    if (!left) {
      break;
    }
  }
  return 0;
}

static inline int __str(casecmp)(const __unit *a, const __unit *b) {
  return __str(ncasecmp)(a, b, (size_t)-1);
}

#ifdef _GNU_SOURCE
static inline int __str(casecmp_l)(const __unit *a, const __unit *b, locale_t loc) {
  return __str(casecmp)(a, b);
}

static inline int __str(ncasecmp_l)(const __unit *a, const __unit *b, size_t n,
                                    locale_t loc) {
  return __str(ncasecmp)(a, b, n);
}

static inline int __str(coll_l)(const __unit *a, const __unit *b, locale_t loc) {
  return __str(coll)(a, b);
}

static inline size_t __str(xfrm_l)(__unit *dst, const __unit *src, size_t n,
                                   locale_t loc) {
  return __str(xfrm)(dst, src, n);
}
#endif

#undef __ordinal
#undef __end
#undef __str
#undef __unit
