/* WebP decoding of still images to 8-bit RGB. YUV output, scaling, cropping
 * and incremental decoding are not declared. */
#ifndef WEBP_WEBP_DECODE_H_
#define WEBP_WEBP_DECODE_H_
#include "../../../../../../modules/raster/webp_read.h"
#include "types.h"

#define WEBP_DECODER_ABI_VERSION 0x0209

typedef enum VP8StatusCode {
  VP8_STATUS_OK = 0,
  VP8_STATUS_OUT_OF_MEMORY,
  VP8_STATUS_INVALID_PARAM,
  VP8_STATUS_BITSTREAM_ERROR,
  VP8_STATUS_UNSUPPORTED_FEATURE,
  VP8_STATUS_SUSPENDED,
  VP8_STATUS_USER_ABORT,
  VP8_STATUS_NOT_ENOUGH_DATA
} VP8StatusCode;

typedef struct WebPBitstreamFeatures {
  int width, height, has_alpha, has_animation;
  int format; /* 0: undefined or mixed, 1: lossy, 2: lossless */
  uint32_t pad[5];
} WebPBitstreamFeatures;

/* The version whose behavior the codec follows. */
WEBP_EXTERN int WebPGetDecoderVersion(void) {
  return 1 << 16 | 5 << 8;
}

WEBP_EXTERN VP8StatusCode WebPGetFeatures(const uint8_t *data, size_t size,
                                          WebPBitstreamFeatures *features) {
  ZrwFeatures f;
  if (!data || !features) {
    return VP8_STATUS_INVALID_PARAM;
  }
  ZrwStatus status = zrw_parse((ZrwData){data, size}, &f, 0);
  *features = (WebPBitstreamFeatures){.width = f.width,
                                      .height = f.height,
                                      .has_alpha = f.has_alpha,
                                      .has_animation = f.has_animation,
                                      .format = f.format};
  return (VP8StatusCode)status;
}

WEBP_EXTERN int WebPGetInfo(const uint8_t *data, size_t size, int *width, int *height) {
  WebPBitstreamFeatures f;
  if (WebPGetFeatures(data, size, &f) != VP8_STATUS_OK) {
    return 0;
  }
  if (width) {
    *width = f.width;
  }
  if (height) {
    *height = f.height;
  }
  return 1;
}

static uint8_t *ziran_webp_into(const uint8_t *data, size_t size, uint8_t *out,
                                size_t room, int stride, ZrwLayout layout) {
  return zrw_decode((ZrwData){data, size}, out, room, stride, layout) ? 0 : out;
}

static uint8_t *ziran_webp_new(const uint8_t *data, size_t size, int *width,
                               int *height, ZrwLayout layout) {
  int w, h;
  if (!WebPGetInfo(data, size, &w, &h)) {
    return 0;
  }
  if (width) {
    *width = w;
  }
  if (height) {
    *height = h;
  }
  uint64_t room = (uint64_t)w * h * layout.step;
  uint8_t *out = room == (size_t)room ? malloc((size_t)room) : 0;
  if (out && !ziran_webp_into(data, size, out, (size_t)room, w * layout.step, layout)) {
    free(out);
    return 0;
  }
  return out;
}

#define ZIRAN_WEBP_DECODE(name, ...)                                                   \
  WEBP_EXTERN uint8_t *WebPDecode##name(const uint8_t *data, size_t size, int *width,  \
                                        int *height) {                                 \
    return ziran_webp_new(data, size, width, height, (ZrwLayout){__VA_ARGS__});        \
  }                                                                                    \
  WEBP_EXTERN uint8_t *WebPDecode##name##Into(const uint8_t *data, size_t size,        \
                                              uint8_t *out, size_t room, int stride) { \
    return ziran_webp_into(data, size, out, room, stride, (ZrwLayout){__VA_ARGS__});   \
  }
ZIRAN_WEBP_DECODE(RGBA, 4, 0, 1, 2, 3)
ZIRAN_WEBP_DECODE(ARGB, 4, 1, 2, 3, 0)
ZIRAN_WEBP_DECODE(BGRA, 4, 2, 1, 0, 3)
ZIRAN_WEBP_DECODE(RGB, 3, 0, 1, 2, 3)
ZIRAN_WEBP_DECODE(BGR, 3, 2, 1, 0, 3)
#undef ZIRAN_WEBP_DECODE
#endif
