#ifndef ZIRAN_NET_IF_H
#define ZIRAN_NET_IF_H
#include <__host_info.h>
#include <stdlib.h>
#define IF_NAMESIZE 16
#define IFNAMSIZ IF_NAMESIZE
#define IFF_UP 1
#define IFF_BROADCAST 2
#define IFF_DEBUG 4
#define IFF_LOOPBACK 8
#define IFF_POINTOPOINT 16
#define IFF_NOTRAILERS 32
#define IFF_RUNNING 64
#define IFF_NOARP 128
#define IFF_PROMISC 256
#define IFF_ALLMULTI 512
#define IFF_MASTER 1024
#define IFF_SLAVE 2048
#define IFF_MULTICAST 4096
#define IFF_PORTSEL 8192
#define IFF_AUTOMEDIA 16384
#define IFF_DYNAMIC 32768

/* Linux ifreq reserves a union after the name. The image has 32-bit pointers. */
struct ifreq {
  char ifr_name[IFNAMSIZ];

  union {
    int mtu;
    unsigned char storage[16];
  } ifr_ifru;
};

#define ifr_mtu ifr_ifru.mtu

struct if_nameindex {
  unsigned int if_index;
  char *if_name;
};

static inline unsigned if_nametoindex(const char *name) {
  unsigned n = 0;
  while (n < IF_NAMESIZE && name[n]) {
    n++;
  }
  if (n == IF_NAMESIZE) {
    errno = ENODEV;
    return 0;
  }
  zx_value data =
      zxv_call2(zxv_native("host.interfaces"), zxv_number(0), zxv_bytes_from(name, n));
  if (__c_info_status(data) < 0) {
    return 0;
  }
  return (unsigned)__c_info_field(data, 1);
}

static inline void __c_if_name(char *out, zx_value name) {
  int n = (int)zxv_length(name);
  for (int i = 0; i < IF_NAMESIZE; i++) {
    out[i] = i < n ? (char)zxv_char_code(name, i) : 0;
  }
}

static inline char *if_indextoname(unsigned index, char *name) {
  zx_value data =
      zxv_call2(zxv_native("host.interfaces"), zxv_number(1), zxv_number(index));
  if (__c_info_status(data) < 0) {
    return NULL;
  }
  __c_if_name(name, zxv_get(data, zxv_number(1)));
  return name;
}

static inline struct if_nameindex *if_nameindex(void) {
  zx_value data = zxv_call1(zxv_native("host.interfaces"), zxv_number(2));
  if (__c_info_status(data) < 0) {
    return NULL;
  }
  size_t count = (size_t)zxv_length(data) - 1;
  struct if_nameindex *list = calloc(count + 1, sizeof *list + IF_NAMESIZE);
  if (!list) {
    errno = ENOMEM;
    return NULL;
  }
  char *names = (char *)(list + count + 1);
  for (size_t i = 0; i < count; i++) {
    zx_value item = zxv_get(data, zxv_number(i + 1));
    list[i].if_index = (unsigned)__c_info_field(item, 0);
    list[i].if_name = names + i * IF_NAMESIZE;
    __c_if_name(list[i].if_name, zxv_get(item, zxv_number(1)));
  }
  return list;
}

static inline void if_freenameindex(struct if_nameindex *list) {
  free(list);
}
#endif
