#ifndef ZIRAN_RESOLV_H
#define ZIRAN_RESOLV_H
#include <stdint.h>

/* Unaligned fields in resolver messages are stored in network byte order. */
static inline uint16_t _getshort(const unsigned char *p) {
  return ((uint16_t)p[0] << 8) | p[1];
}

static inline uint32_t _getlong(const unsigned char *p) {
  return ((uint32_t)_getshort(p) << 16) | _getshort(p + 2);
}

static inline void __putshort(uint16_t value, unsigned char *p) {
  p[0] = value >> 8;
  p[1] = value;
}

static inline void __putlong(uint32_t value, unsigned char *p) {
  __putshort(value >> 16, p);
  __putshort(value, p + 2);
}
#endif
