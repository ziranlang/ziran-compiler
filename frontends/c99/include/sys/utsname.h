#ifndef ZIRAN_SYS_UTSNAME_H
#define ZIRAN_SYS_UTSNAME_H
#include <__host_info.h>

struct utsname {
  char sysname[65], nodename[65], release[65], version[65], machine[65], domainname[65];
};

static inline int uname(struct utsname *name) {
  if (!name) {
    errno = EFAULT;
    return -1;
  }
  zx_value data;
  if (__c_machine(0, 0, &data) < 0) {
    return -1;
  }
  zx_value names = zxv_get(data, zxv_number(1));
  for (int i = 0; i < 65; i++) {
    name->sysname[i] = (char)zxv_char_code(names, i);
    name->nodename[i] = (char)zxv_char_code(names, 65 + i);
    name->release[i] = (char)zxv_char_code(names, 130 + i);
    name->version[i] = (char)zxv_char_code(names, 195 + i);
    name->machine[i] = (char)zxv_char_code(names, 260 + i);
    name->domainname[i] = (char)zxv_char_code(names, 325 + i);
  }
  return 0;
}
#endif
