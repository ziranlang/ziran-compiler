#ifndef ZIRAN_C99_PROCESS_H
#define ZIRAN_C99_PROCESS_H
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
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

/* Read a command-line host path through EOF. On success, free(*out) even
 * when *length is zero. On failure, leave both outputs unchanged. */
static inline int ziran_process_read_file(const char *path, unsigned char **out,
                                          size_t *length) {
  if (!path || !out || !length) {
    errno = EINVAL;
    return -1;
  }
  zx_value request = zxv_record("file", zxv_string("read"), "path", zxv_string(path),
                                "byteString", zxv_boolean(1));
  zx_value reply = zxv_call1(zxv_value_service("process"), request);
  zx_value value = zxv_get(reply, zxv_string("value"));
  if (!zxv_is_bytes(value)) {
    zx_value error = zxv_get(reply, zxv_string("error"));
    zx_value number = zxv_get(error, zxv_string("errno"));
    errno = zxv_is_number(number) ? -(int)zxv_as_number(number) : EIO;
    return -1;
  }
  double size = zxv_length(value);
  if (size > SIZE_MAX) {
    errno = EOVERFLOW;
    return -1;
  }
  /* zxv_utf8 copies byte strings verbatim, including bytes after NUL. */
  unsigned char *bytes = (unsigned char *)zxv_utf8(value);
  if (!bytes) {
    errno = ENOMEM;
    return -1;
  }
  *out = bytes;
  *length = (size_t)size;
  return 0;
}
#endif
