#ifndef ZIRAN_RESOLVER_ENCODING_H
#define ZIRAN_RESOLVER_ENCODING_H
#include <arpa/nameser.h>
#include <limits.h>
#include "../../../../../modules/bytes/ziran_bytes.h"

#define b64_ntop __b64_ntop
#define b64_pton __b64_pton

/* The bytes core packs and unpacks sextets. Bionic uses the standard
 * alphabet, mandatory padding, and a separate capacity for the NUL. */
static inline int __b64_ntop(const u_char *src, size_t size, char *dst,
                             size_t capacity) {
  size_t used = 0;
  while (size) {
    if (capacity - used < 4 || used > INT_MAX - 4) {
      return -1;
    }
    unsigned n = size > 3 ? 3 : (unsigned)size;
    unsigned count = zx_base64url_encode_group(src[0], n > 1 ? src[1] : 0,
                                               n > 2 ? src[2] : 0, n, dst + used);
    for (unsigned i = 0; i < 4; i++) {
      char c = i < count ? dst[used] : '=';
      dst[used++] = c == '-' ? '+' : c == '_' ? '/' : c;
    }
    src += n;
    size -= n;
  }
  if (used == capacity) {
    return -1;
  }
  dst[used] = 0;
  return (int)used;
}

static inline int __b64_pton(const char *src, u_char *dst, size_t capacity) {
  size_t used = 0;
  unsigned accumulator = 0, bits = 0, padding = 0;
  while (*src) {
    unsigned char c = *src++;
    if (isspace(c)) {
      continue;
    }
    if (c == '=') {
      if (++padding > 2) {
        return -1;
      }
      continue;
    }
    if (padding || c == '-' || c == '_' || used == capacity || used == INT_MAX) {
      return -1;
    }
    unsigned byte;
    int ready = zx_base64url_decode_digit(c == '+'   ? '-'
                                          : c == '/' ? '_'
                                                     : c,
                                          &accumulator, &bits, &byte);
    if (ready < 0) {
      return -1;
    }
    if (ready) {
      dst[used++] = (u_char)byte;
    }
    /* A partial octet is visible only when it fits. Reject nonzero unused
     * bits even when the last complete octet filled the buffer. */
    if (bits && used < capacity) {
      dst[used] = (u_char)(accumulator << (8 - bits));
    }
  }
  return accumulator || bits != padding * 2 ? -1 : (int)used;
}

static inline const u_char *__p_cdnname(const u_char *src, const u_char *msg,
                                        int length, FILE *stream) {
  char text[NS_MAXDNAME];
  if (length < 0) {
    return NULL;
  }
  int used = ns_name_uncompress(msg, msg + length, src, text, sizeof text);
  if (used < 0) {
    return NULL;
  }
  fputs(text, stream);
  return src + used;
}

static inline const u_char *__p_cdname(const u_char *src, const u_char *msg,
                                       FILE *stream) {
  return __p_cdnname(src, msg, 512, stream);
}

static inline const u_char *__p_fqnname(const u_char *src, const u_char *msg,
                                        int length, char *dst, int capacity) {
  if (length < 0 || capacity < 0) {
    return NULL;
  }
  int used = ns_name_uncompress(msg, msg + length, src, dst, (size_t)capacity);
  if (used < 0) {
    return NULL;
  }
  size_t n = strlen(dst);
  if (n && dst[n - 1] != '.') {
    if (n + 2 > (size_t)capacity) {
      return NULL;
    }
    dst[n] = '.';
    dst[n + 1] = 0;
  }
  return src + used;
}

static inline const u_char *__p_fqname(const u_char *src, const u_char *msg,
                                       FILE *stream) {
  char text[NS_MAXDNAME];
  const u_char *end =
      __p_fqnname(src, msg, (int)(src - msg) + NS_MAXCDNAME, text, sizeof text);
  if (end) {
    fputs(text, stream);
  }
  return end;
}
#endif
