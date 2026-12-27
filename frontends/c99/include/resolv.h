#ifndef ZIRAN_RESOLV_H
#define ZIRAN_RESOLV_H
#include <arpa/nameser.h>

static inline uint16_t _getshort(const unsigned char *p) {
  return ns_get16(p);
}

static inline uint32_t _getlong(const unsigned char *p) {
  return ns_get32(p);
}

static inline void __putshort(uint16_t value, unsigned char *p) {
  ns_put16(value, p);
}

static inline void __putlong(uint32_t value, unsigned char *p) {
  ns_put32(value, p);
}

#define dn_comp __dn_comp

static inline int __dn_comp(const char *src, u_char *dst, int size, u_char **ptrs,
                            u_char **last) {
  if (size < 0) {
    return __ns_size_error();
  }
  return ns_name_compress(src, dst, size, (const u_char **)ptrs, (const u_char **)last);
}

static inline int __dn_count_labels(const char *s) {
  int count = 0, wildcard = *s == '*';
  if (!*s) {
    return 0;
  }
  while (*s) {
    if (*s++ == '.') {
      count++;
    }
  }
  if (wildcard && count) {
    count--;
  }
  return count + (s[-1] != '.');
}

static inline int __dn_skipname(const u_char *p, const u_char *end) {
  const u_char *start = p;
  return ns_name_skip(&p, end) ? -1 : (int)(p - start);
}

static inline int dn_expand(const u_char *msg, const u_char *end, const u_char *src,
                            char *dst, int size) {
  if (size < 0) {
    return __ns_size_error();
  }
  int n = ns_name_uncompress(msg, end, src, dst, size);
  if (n > 0 && *dst == '.') {
    *dst = 0;
  }
  return n;
}
#endif
