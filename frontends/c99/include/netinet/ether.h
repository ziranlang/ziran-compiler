#ifndef ZIRAN_NETINET_ETHER_H
#define ZIRAN_NETINET_ETHER_H
#include <__net_hex.h>
#include <string.h>

struct ether_addr {
  unsigned char ether_addr_octet[6];
};

static inline struct ether_addr *ether_aton_r(const char *text,
                                              struct ether_addr *addr) {
  unsigned char bytes[6];
  for (int i = 0; i < 6; i++) {
    int v = __net_hex(*text);
    if (v < 0) {
      return NULL;
    }
    text++;
    int lo = __net_hex(*text);
    if (lo >= 0) {
      v = v * 16 + lo;
      text++;
    }
    bytes[i] = v;
    if (i < 5 && *text++ != ':') {
      return NULL;
    }
  }
  if (*text) {
    return NULL;
  }
  memcpy(addr->ether_addr_octet, bytes, 6);
  return addr;
}

static inline struct ether_addr *ether_aton(const char *text) {
  static struct ether_addr addr;
  return ether_aton_r(text, &addr);
}

static inline char *ether_ntoa_r(const struct ether_addr *addr, char *buf) {
  const char *hex = "0123456789abcdef";
  for (int i = 0; i < 6; i++) {
    unsigned v = addr->ether_addr_octet[i];
    buf[3 * i] = hex[v >> 4];
    buf[3 * i + 1] = hex[v & 15];
    buf[3 * i + 2] = i == 5 ? 0 : ':';
  }
  return buf;
}

static inline char *ether_ntoa(const struct ether_addr *addr) {
  static char buf[18];
  return ether_ntoa_r(addr, buf);
}
#endif
