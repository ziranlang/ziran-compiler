#ifndef ZIRAN_ARPA_INET_H
#define ZIRAN_ARPA_INET_H
#include <stdint.h>

/* ZX stores little-endian integers. Network byte order is big-endian. */
static inline uint16_t htons(uint16_t x) {
  return (uint16_t)((x << 8) | (x >> 8));
}

static inline uint32_t htonl(uint32_t x) {
  return ((uint32_t)htons((uint16_t)x) << 16) | htons((uint16_t)(x >> 16));
}

static inline uint16_t ntohs(uint16_t x) {
  return htons(x);
}

static inline uint32_t ntohl(uint32_t x) {
  return htonl(x);
}
#endif
