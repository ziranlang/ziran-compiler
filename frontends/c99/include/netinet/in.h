#ifndef ZIRAN_NETINET_IN_H
#define ZIRAN_NETINET_IN_H
#include <stdint.h>
#define AF_INET 2
#define AF_INET6 10
#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#define INADDR_NONE 0xffffffffU
#define INADDR_ANY 0U
#define INADDR_LOOPBACK 0x7f000001U
typedef uint32_t in_addr_t;
typedef unsigned int socklen_t;

struct in_addr {
  in_addr_t s_addr;
};

struct in6_addr {
  unsigned char s6_addr[16];
};

#define IN6ADDR_ANY_INIT {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}
#define IN6ADDR_LOOPBACK_INIT {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}}
static const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
static const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;
#endif
