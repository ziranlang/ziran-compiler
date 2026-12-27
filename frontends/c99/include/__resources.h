#ifndef ZIRAN_C99_RESOURCES_H
#define ZIRAN_C99_RESOURCES_H
#include <__host_info.h>

static inline int __c_resources(int kind, int key, unsigned id, zx_value *data) {
  *data = zxv_call3(zxv_native("host.resources"), zxv_number(kind), zxv_number(key),
                    zxv_number(id));
  return __c_info_status(*data);
}
#endif
