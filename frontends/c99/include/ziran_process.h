#ifndef ZIRAN_C99_PROCESS_H
#define ZIRAN_C99_PROCESS_H
#include <errno.h>
#include <stddef.h>
#include <ziran_value.h>

/* Resolve a host path for process file actions. The ordinary realpath()
 * stays in the image filesystem. The caller owns the returned UTF-8 string. */
static inline char *ziran_process_realpath(const char *path) {
  if (!path) {
    errno = EINVAL;
    return NULL;
  }
  zx_value request =
      zxv_record("file", zxv_string("realpath"), "path", zxv_string(path));
  zx_value reply = zxv_call1(zxv_value_service("process"), request);
  zx_value value = zxv_get(reply, zxv_string("value"));
  if (!zxv_is_string(value)) {
    zx_value error = zxv_get(reply, zxv_string("error"));
    zx_value number = zxv_get(error, zxv_string("errno"));
    errno = zxv_is_number(number) ? -(int)zxv_as_number(number) : EIO;
    return NULL;
  }
  char *result = zxv_utf8(value);
  if (!result) {
    errno = ENOMEM;
  }
  return result;
}
#endif
