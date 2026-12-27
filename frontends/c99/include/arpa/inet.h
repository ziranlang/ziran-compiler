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

#include <netinet/in.h>
#include <__net_hex.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>

/* inet_aton accepts legacy one-, two- and three-part addresses, with
 * base prefixes. inet_pton requires four decimal components. */
static inline int __net_ipv4(const char *text, unsigned char *out, int strict) {
  unsigned value = 0;
  for (int i = 0; i < 4; i++) {
    unsigned base = 10, x = 0;
    if (!strict && text[0] == '0') {
      if (text[1] == 'x' || text[1] == 'X') {
        base = 16;
        text += 2;
      } else {
        base = 8;
      }
    }
    const char *start = text;
    for (;;) {
      int digit = __net_hex(*text);
      if (digit < 0 || (unsigned)digit >= base) {
        break;
      }
      if (x > (0xffffffffU - (unsigned)digit) / base) {
        return 0;
      }
      x = x * base + digit;
      text++;
    }
    if (text == start) {
      return 0;
    }
    if (!*text) {
      if ((strict && i != 3) || x > (0xffffffffU >> (8 * i))) {
        return 0;
      }
      value |= x;
      for (int b = 0; b < 4; b++) {
        out[b] = (unsigned char)(value >> (24 - b * 8));
      }
      return 1;
    }
    if (*text++ != '.' || x > 255) {
      return 0;
    }
    value |= x << (24 - i * 8);
  }
  return 0;
}

static inline int inet_aton(const char *text, struct in_addr *out) {
  unsigned char bytes[4];
  if (!__net_ipv4(text, bytes, 0)) {
    return 0;
  }
  if (out) {
    memcpy(out, bytes, 4);
  }
  return 1;
}

static inline in_addr_t inet_addr(const char *text) {
  struct in_addr out;
  return inet_aton(text, &out) ? out.s_addr : INADDR_NONE;
}

static inline in_addr_t inet_network(const char *text) {
  return ntohl(inet_addr(text));
}

static inline int __net_host_bits(unsigned addr) {
  return addr < 0x80000000U ? 24 : addr < 0xc0000000U ? 16 : 8;
}

static inline in_addr_t inet_netof(struct in_addr addr) {
  unsigned n = ntohl(addr.s_addr);
  return n >> __net_host_bits(n);
}

static inline in_addr_t inet_lnaof(struct in_addr addr) {
  unsigned n = ntohl(addr.s_addr);
  return n & ((1U << __net_host_bits(n)) - 1);
}

static inline struct in_addr inet_makeaddr(in_addr_t net, in_addr_t host) {
  struct in_addr out;
  unsigned n = net < 128         ? (net << 24) | (host & 0xffffffU)
               : net < 65536     ? (net << 16) | (host & 65535U)
               : net < 0x1000000 ? (net << 8) | (host & 255U)
                                 : net | host;
  out.s_addr = htonl(n);
  return out;
}

static inline int __net_ipv6(const char *text, unsigned char *bytes) {
  int count = 0, gap = -1;
  if (*text == ':') {
    if (text[1] != ':') {
      return 0;
    }
    text += 2;
    gap = 0;
  }
  while (*text) {
    if (count >= 16) {
      return 0;
    }
    const char *start = text;
    unsigned v = 0;
    while (__net_hex(*text) >= 0) {
      if (text - start >= 4) {
        return 0;
      }
      v = (v << 4) + __net_hex(*text++);
    }
    if (text == start) {
      return 0;
    }
    if (*text == '.') {
      if (count > 12 || !__net_ipv4(start, bytes + count, 1)) {
        return 0;
      }
      count += 4;
      break;
    }
    bytes[count++] = v >> 8;
    bytes[count++] = v & 255;
    if (!*text) {
      break;
    }
    if (*text++ != ':' || !*text) {
      return 0;
    }
    if (*text == ':') {
      if (gap >= 0) {
        return 0;
      }
      gap = count;
      text++;
    }
  }
  if (gap < 0) {
    return count == 16;
  }
  if (count == 16) {
    return 0;
  }
  memmove(bytes + gap + 16 - count, bytes + gap, count - gap);
  memset(bytes + gap, 0, 16 - count);
  return 1;
}

static inline int inet_pton(int family, const char *text, void *out) {
  unsigned char bytes[16];
  if (family == AF_INET) {
    return __net_ipv4(text, out, 1);
  }
  if (family != AF_INET6) {
    errno = EAFNOSUPPORT;
    return -1;
  }
  if (!__net_ipv6(text, bytes)) {
    return 0;
  }
  memcpy(out, bytes, 16);
  return 1;
}

static inline void __net_format4(char *text, const unsigned char *bytes) {
  snprintf(text, INET_ADDRSTRLEN, "%u.%u.%u.%u", (unsigned)bytes[0], (unsigned)bytes[1],
           (unsigned)bytes[2], (unsigned)bytes[3]);
}

static inline char *inet_ntoa(struct in_addr addr) {
  static char text[INET_ADDRSTRLEN];
  __net_format4(text, (const unsigned char *)&addr);
  return text;
}

static inline void __net_format6(char *text, const unsigned char *bytes) {
  unsigned words[8];
  int start = -1, best = 1, run = 0;
  for (int i = 0; i < 8; i++) {
    words[i] = bytes[i * 2] * 256 + bytes[i * 2 + 1];
    run = words[i] ? 0 : run + 1;
    if (run > best) {
      start = i - run + 1;
      best = run;
    }
  }
  int n = 0;
  for (int i = 0; i < 8; i++) {
    if (i == start) {
      text[n++] = ':';
      text[n++] = ':';
      i += best - 1;
      continue;
    }
    if (n && text[n - 1] != ':') {
      text[n++] = ':';
    }
    if (i == 6 && start == 0 && (best == 6 || (best == 5 && words[5] == 65535))) {
      __net_format4(text + n, bytes + 12);
      return;
    }
    n += snprintf(text + n, INET6_ADDRSTRLEN - n, "%x", words[i]);
  }
  text[n] = 0;
}

static inline const char *inet_ntop(int family, const void *src, char *out,
                                    socklen_t size) {
  char text[INET6_ADDRSTRLEN];
  if (family == AF_INET) {
    __net_format4(text, src);
  } else if (family == AF_INET6) {
    __net_format6(text, src);
  } else {
    errno = EAFNOSUPPORT;
    return NULL;
  }
  size_t n = strlen(text) + 1;
  if (n > size) {
    errno = ENOSPC;
    return NULL;
  }
  memcpy(out, text, n);
  return out;
}

static inline unsigned inet_nsap_addr(const char *text, unsigned char *bytes,
                                      int capacity) {
  if (text[0] != '0' || (text[1] != 'x' && text[1] != 'X')) {
    return 0;
  }
  text += 2;
  int count = 0;
  while (*text && count < capacity) {
    if (*text == '.' || *text == '+' || *text == '/') {
      text++;
      continue;
    }
    int hi = __net_hex(*text++), lo = __net_hex(*text++);
    if (hi < 0 || lo < 0) {
      return 0;
    }
    bytes[count++] = hi * 16 + lo;
  }
  return count;
}

static inline char *inet_nsap_ntoa(int count, const unsigned char *bytes, char *dst) {
  static char storage[640];
  const char *hex = "0123456789ABCDEF";
  if (!dst) {
    dst = storage;
  }
  if (count > 255) {
    count = 255;
  }
  int n = 0;
  dst[n++] = '0';
  dst[n++] = 'x';
  for (int i = 0; i < count; i++) {
    if (i % 2) {
      dst[n++] = '.';
    }
    dst[n++] = hex[bytes[i] >> 4];
    dst[n++] = hex[bytes[i] & 15];
  }
  dst[n] = 0;
  return dst;
}
#endif
