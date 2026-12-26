/* Reuse the portable ZIP codec. Java signed bytes cross the boundary as octets. */
#define ZIRAN_ZIP_API static
#include "../../../../modules/zip/codecs.c"
#include "../../../../modules/zip/deflate.c"
#include <ziran_value.h>

static zx_value archive_codec(zx_value operation, zx_value args) {
  zx_value source = zxv_get(args, zxv_number(0));
  size_t size = (size_t)zxv_length(source);
  int mode = (int)zxv_as_number(zxv_get(args, zxv_number(1)));
  int level = (int)zxv_as_number(zxv_get(args, zxv_number(2)));
  uint8_t *bytes = malloc(size ? size : 1);
  if (!bytes) {
    zxv_throw(zxv_error(zxv_string("OutOfMemoryError")));
  }
  for (size_t i = 0; i < size; i++) {
    bytes[i] = (uint8_t)(int)zxv_as_number(zxv_get(source, zxv_number(i)));
  }
  uint8_t *data = NULL;
  size_t count = 0, consumed = size;
  if (zxv_truth(operation)) {
    data = zc_compress((ZcFormat)mode, bytes, size, level, &count);
  } else if (mode == ZC_DEFLATE) {
    Output out = {.data = malloc(1), .limit = ZIRAN_ZIP_BYTE_LIMIT};
    if (out.data &&
        ziran_zip_inflate_member(bytes, size, SIZE_MAX, append, &out, &consumed) == 1) {
      data = out.data;
      count = out.size;
    } else {
      free(out.data);
    }
  } else {
    data = zc_decompress((ZcFormat)mode, bytes, size, ZIRAN_ZIP_BYTE_LIMIT, &count);
  }
  free(bytes);
  if (!data) {
    zxv_throw(zxv_error(zxv_string("ZipException")));
  }
  zx_value result = zxv_array();
  for (size_t i = 0; i < count; i++) {
    zxv_set(result, zxv_number(i), zxv_number((int8_t)data[i]));
  }
  free(data);
  zxv_set(result, zxv_string("consumed"), zxv_number(consumed));
  return result;
}

static void zx_module_init(void) {
  zxv_export("java_pack", zxv_bind(archive_codec, zxv_number(1)));
  zxv_export("java_unpack", zxv_bind(archive_codec, zxv_number(0)));
}
