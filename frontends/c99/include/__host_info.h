#ifndef ZIRAN_C99_HOST_INFO_H
#define ZIRAN_C99_HOST_INFO_H
#include <errno.h>
#include <stddef.h>
#include <ziran_value.h>

static inline double __c_info_field(zx_value data, int index) {
  return zxv_as_number(zxv_get(data, zxv_number(index)));
}

static inline int __c_info_status(zx_value data) {
  int error = (int)__c_info_field(data, 0);
  if (error) {
    errno = error;
    return -1;
  }
  return 0;
}

static inline int __c_machine(int kind, int key, zx_value *data) {
  *data = zxv_call2(zxv_native("host.machine"), zxv_number(kind), zxv_number(key));
  return __c_info_status(*data);
}

static inline long __c_conf_value(int key) {
  zx_value data;
  return __c_machine(2, key, &data) < 0 ? -1L : (long)__c_info_field(data, 1);
}
#endif
