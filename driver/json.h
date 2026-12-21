#ifndef ZIRAN_COMPILER_JSON_H
#define ZIRAN_COMPILER_JSON_H
#include "../../../modules/json/host.h"

/* These are compiler I/O failure decisions, outside the raw codec and engine. */
static inline ZxValue compiler_json_read(ZxRuntime *r, ZxValue input,
                                         const char *context) {
  ZiranJsonHostResult result = ziran_json_host_read(r, input);
  if (result.error) {
    zx_error("%s: invalid JSON at %zu: %s", context, result.offset, result.error);
  }
  return result.value;
}

static inline ZxValue compiler_json_write(ZxRuntime *r, ZxValue input,
                                          const char *context) {
  ZiranJsonHostResult result = ziran_json_host_write(r, input);
  if (result.error) {
    zx_error("%s: cannot encode JSON data: %s", context, result.error);
  }
  return result.value;
}
#endif
