#ifndef ZIRAN_IFADDRS_H
#define ZIRAN_IFADDRS_H
#include <net/if.h>
#include <sys/socket.h>

struct ifaddrs {
  struct ifaddrs *ifa_next;
  char *ifa_name;
  unsigned int ifa_flags;
  struct sockaddr *ifa_addr, *ifa_netmask;

  union {
    struct sockaddr *ifu_broadaddr, *ifu_dstaddr;
  } ifa_ifu;

  void *ifa_data;
};

#define ifa_broadaddr ifa_ifu.ifu_broadaddr
#define ifa_dstaddr ifa_ifu.ifu_dstaddr

struct __c_interface {
  struct ifaddrs entry;
  char name[IF_NAMESIZE];
  struct sockaddr_storage address, mask, peer;
};

static inline struct sockaddr *__c_if_address(zx_value item, int key,
                                              struct sockaddr_storage *store) {
  zx_value bytes = zxv_get(item, zxv_number(key));
  size_t n = (size_t)zxv_length(bytes);
  if (!n || n > sizeof *store) {
    return NULL;
  }
  unsigned char *p = (unsigned char *)store;
  for (size_t j = 0; j < n; j++) {
    p[j] = (unsigned char)zxv_char_code(bytes, j);
  }
  return (struct sockaddr *)store;
}

static inline int getifaddrs(struct ifaddrs **out) {
  zx_value data = zxv_call1(zxv_native("host.interfaces"), zxv_number(3));
  if (__c_info_status(data) < 0) {
    return -1;
  }
  size_t count = (size_t)zxv_length(data) - 1;
  if (!count) {
    *out = NULL;
    return 0;
  }
  struct __c_interface *list = calloc(count, sizeof *list);
  if (!list) {
    errno = ENOMEM;
    return -1;
  }
  for (size_t i = 0; i < count; i++) {
    zx_value item = zxv_get(data, zxv_number(i + 1));
    struct ifaddrs *p = &list[i].entry;
    if (i + 1 < count) {
      p->ifa_next = &list[i + 1].entry;
    }
    p->ifa_flags = (unsigned)__c_info_field(item, 0);
    p->ifa_name = list[i].name;
    __c_if_name(p->ifa_name, zxv_get(item, zxv_number(1)));
    p->ifa_addr = __c_if_address(item, 2, &list[i].address);
    p->ifa_netmask = __c_if_address(item, 3, &list[i].mask);
    p->ifa_dstaddr = __c_if_address(item, 4, &list[i].peer);
  }
  *out = &list->entry;
  return 0;
}

static inline void freeifaddrs(struct ifaddrs *list) {
  free(list);
}
#endif
