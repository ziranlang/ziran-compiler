/* Lossless WebP encoding of ARGB pictures. Lossy encoding, near-lossless
 * encoding and YUV pictures fail with VP8_ENC_ERROR_INVALID_CONFIGURATION. */
#ifndef WEBP_WEBP_ENCODE_H_
#define WEBP_WEBP_ENCODE_H_
#include "../../../../../../modules/raster/webp_write.h"
#include "types.h"

#define WEBP_ENCODER_ABI_VERSION 0x0210
#define WEBP_MAX_DIMENSION 16383

typedef enum WebPImageHint {
  WEBP_HINT_DEFAULT = 0,
  WEBP_HINT_PICTURE,
  WEBP_HINT_PHOTO,
  WEBP_HINT_GRAPH,
  WEBP_HINT_LAST
} WebPImageHint;

typedef struct WebPConfig {
  int lossless;
  float quality;
  int method;
  WebPImageHint image_hint;
  int target_size;
  float target_PSNR;
  int segments, sns_strength, filter_strength, filter_sharpness, filter_type;
  int autofilter, alpha_compression, alpha_filtering, alpha_quality, pass;
  int show_compressed, preprocessing, partitions, partition_limit;
  int emulate_jpeg_size, thread_level, low_memory, near_lossless, exact;
  int use_delta_palette, use_sharp_yuv, qmin, qmax;
} WebPConfig;

typedef enum WebPPreset {
  WEBP_PRESET_DEFAULT = 0,
  WEBP_PRESET_PICTURE,
  WEBP_PRESET_PHOTO,
  WEBP_PRESET_DRAWING,
  WEBP_PRESET_ICON,
  WEBP_PRESET_TEXT
} WebPPreset;

/* Of these only the sizes of the file and the image data are filled in. */
typedef struct WebPAuxStats {
  int coded_size;
  float PSNR[5];
  int block_count[3], header_bytes[2], residual_bytes[3][4];
  int segment_size[4], segment_quant[4], segment_level[4];
  int alpha_data_size, layer_data_size;
  uint32_t lossless_features;
  int histogram_bits, transform_bits, cache_bits, palette_size, lossless_size;
  int lossless_hdr_size, lossless_data_size, cross_color_transform_bits;
  uint32_t pad[1];
} WebPAuxStats;

typedef struct WebPPicture WebPPicture;
typedef int (*WebPWriterFunction)(const uint8_t *data, size_t data_size,
                                  const WebPPicture *picture);
typedef int (*WebPProgressHook)(int percent, const WebPPicture *picture);

typedef enum WebPEncCSP {
  WEBP_YUV420 = 0,
  WEBP_YUV420A = 4,
  WEBP_CSP_UV_MASK = 3,
  WEBP_CSP_ALPHA_BIT = 4
} WebPEncCSP;

typedef enum WebPEncodingError {
  VP8_ENC_OK = 0,
  VP8_ENC_ERROR_OUT_OF_MEMORY,
  VP8_ENC_ERROR_BITSTREAM_OUT_OF_MEMORY,
  VP8_ENC_ERROR_NULL_PARAMETER,
  VP8_ENC_ERROR_INVALID_CONFIGURATION,
  VP8_ENC_ERROR_BAD_DIMENSION,
  VP8_ENC_ERROR_PARTITION0_OVERFLOW,
  VP8_ENC_ERROR_PARTITION_OVERFLOW,
  VP8_ENC_ERROR_BAD_WRITE,
  VP8_ENC_ERROR_FILE_TOO_BIG,
  VP8_ENC_ERROR_USER_ABORT,
  VP8_ENC_ERROR_LAST
} WebPEncodingError;

struct WebPPicture {
  int use_argb;
  WebPEncCSP colorspace;
  int width, height;
  uint8_t *y, *u, *v;
  int y_stride, uv_stride;
  uint8_t *a;
  int a_stride;
  uint32_t pad1[2];
  uint32_t *argb;
  int argb_stride;
  uint32_t pad2[3];
  WebPWriterFunction writer;
  void *custom_ptr;
  int extra_info_type;
  uint8_t *extra_info;
  WebPAuxStats *stats;
  WebPEncodingError error_code;
  WebPProgressHook progress_hook;
  void *user_data;
  uint32_t pad3[3];
  uint8_t *pad4, *pad5;
  uint32_t pad6[8];
  void *memory_, *memory_argb_, *pad7[2];
};

typedef struct WebPMemoryWriter {
  uint8_t *mem;
  size_t size, max_size;
  uint32_t pad[1];
} WebPMemoryWriter;

WEBP_EXTERN int WebPGetEncoderVersion(void) {
  return 1 << 16 | 5 << 8;
}

static inline int ziran_webp_within(int v, int low, int high) {
  return v >= low && v <= high;
}

WEBP_EXTERN int WebPValidateConfig(const WebPConfig *c) {
  return c && c->quality >= 0 && c->quality <= 100 && c->target_size >= 0 &&
         c->target_PSNR >= 0 && ziran_webp_within(c->method, 0, 6) &&
         ziran_webp_within(c->segments, 1, 4) &&
         ziran_webp_within(c->sns_strength, 0, 100) &&
         ziran_webp_within(c->filter_strength, 0, 100) &&
         ziran_webp_within(c->filter_sharpness, 0, 7) &&
         ziran_webp_within(c->filter_type, 0, 1) &&
         ziran_webp_within(c->autofilter, 0, 1) && ziran_webp_within(c->pass, 1, 10) &&
         c->qmin >= 0 && c->qmax <= 100 && c->qmin <= c->qmax &&
         ziran_webp_within(c->show_compressed, 0, 1) &&
         ziran_webp_within(c->preprocessing, 0, 7) &&
         ziran_webp_within(c->partitions, 0, 3) &&
         ziran_webp_within(c->partition_limit, 0, 100) && c->alpha_compression >= 0 &&
         c->alpha_filtering >= 0 && ziran_webp_within(c->alpha_quality, 0, 100) &&
         ziran_webp_within(c->lossless, 0, 1) &&
         ziran_webp_within(c->near_lossless, 0, 100) &&
         c->image_hint < WEBP_HINT_LAST &&
         ziran_webp_within(c->emulate_jpeg_size, 0, 1) &&
         ziran_webp_within(c->thread_level, 0, 1) &&
         ziran_webp_within(c->low_memory, 0, 1) && ziran_webp_within(c->exact, 0, 1) &&
         ziran_webp_within(c->use_sharp_yuv, 0, 1);
}

WEBP_EXTERN int WebPConfigPreset(WebPConfig *config, WebPPreset preset, float quality) {
  /* Noise shaping, filter strength and sharpness of every preset. */
  static const uint8_t tuning[6][3] = {{50, 60, 0}, {80, 35, 4}, {80, 30, 3},
                                       {25, 10, 6}, {0, 0, 0},   {0, 0, 0}};
  if (!config) {
    return 0;
  }
  const uint8_t *t = tuning[ziran_webp_within(preset, 0, 5) ? preset : 0];
  *config = (WebPConfig){.quality = quality,
                         .method = 4,
                         .segments = preset == WEBP_PRESET_TEXT ? 2 : 4,
                         .sns_strength = t[0],
                         .filter_strength = t[1],
                         .filter_sharpness = t[2],
                         .filter_type = 1,
                         .alpha_compression = 1,
                         .alpha_filtering = 1,
                         .alpha_quality = 100,
                         .pass = 1,
                         .preprocessing = preset == WEBP_PRESET_PHOTO ? 2 : 0,
                         .near_lossless = 100,
                         .qmax = 100};
  return WebPValidateConfig(config);
}

WEBP_EXTERN int WebPConfigInit(WebPConfig *config) {
  return WebPConfigPreset(config, WEBP_PRESET_DEFAULT, 75.f);
}

WEBP_EXTERN int WebPConfigLosslessPreset(WebPConfig *config, int level) {
  static const uint8_t presets[10][2] = {{0, 0},  {1, 20}, {2, 25}, {3, 30}, {3, 50},
                                         {4, 50}, {4, 75}, {4, 90}, {5, 90}, {6, 100}};
  if (!config || !ziran_webp_within(level, 0, 9)) {
    return 0;
  }
  config->lossless = 1;
  config->method = presets[level][0];
  config->quality = presets[level][1];
  return 1;
}

static int ziran_webp_discard(const uint8_t *data, size_t data_size,
                              const WebPPicture *picture) {
  (void)data;
  (void)data_size;
  (void)picture;
  return 1;
}

WEBP_EXTERN int WebPPictureInit(WebPPicture *picture) {
  if (picture) {
    *picture = (WebPPicture){.writer = ziran_webp_discard};
  }
  return 1;
}

static int ziran_webp_fail(WebPPicture *picture, WebPEncodingError error) {
  if (picture->error_code == VP8_ENC_OK) {
    picture->error_code = error;
  }
  return 0;
}

WEBP_EXTERN void WebPPictureFree(WebPPicture *picture) {
  if (!picture) {
    return;
  }
  free(picture->memory_argb_);
  picture->memory_argb_ = 0;
  picture->argb = 0;
  picture->argb_stride = 0;
}

static int ziran_webp_check(WebPPicture *picture) {
  if (picture->width <= 0 || picture->height <= 0) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_BAD_DIMENSION);
  }
  if (picture->colorspace != WEBP_YUV420 && picture->colorspace != WEBP_YUV420A) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_INVALID_CONFIGURATION);
  }
  return 1;
}

WEBP_EXTERN int WebPPictureAlloc(WebPPicture *picture) {
  if (!picture) {
    return 1;
  }
  WebPPictureFree(picture);
  if (!picture->use_argb) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_INVALID_CONFIGURATION);
  }
  if (!ziran_webp_check(picture)) {
    return 0;
  }
  uint64_t size = (uint64_t)picture->width * picture->height * sizeof *picture->argb;
  if (size == (size_t)size) {
    picture->memory_argb_ = malloc((size_t)size);
  }
  if (!picture->memory_argb_) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_OUT_OF_MEMORY);
  }
  picture->argb = picture->memory_argb_;
  picture->argb_stride = picture->width;
  return 1;
}

static int ziran_webp_import(WebPPicture *picture, const uint8_t *pixels, int stride,
                             ZrwLayout l) {
  if (!picture || !pixels ||
      abs(stride) < (int64_t)(l.a < l.step ? 4 : 3) * picture->width ||
      !WebPPictureAlloc(picture)) {
    return 0;
  }
  for (int y = 0; y < picture->height; y++) {
    const uint8_t *p = pixels + (ptrdiff_t)y * stride;
    uint32_t *out = picture->argb + (size_t)y * picture->argb_stride;
    for (int x = 0; x < picture->width; x++, p += l.step) {
      out[x] = (uint32_t)(l.a < l.step ? p[l.a] : 255) << 24 | (uint32_t)p[l.r] << 16 |
               (uint32_t)p[l.g] << 8 | p[l.b];
    }
  }
  return 1;
}

#define ZIRAN_WEBP_IMPORT(name, ...)                                                   \
  WEBP_EXTERN int WebPPictureImport##name(WebPPicture *picture, const uint8_t *pixels, \
                                          int stride) {                                \
    return ziran_webp_import(picture, pixels, stride, (ZrwLayout){__VA_ARGS__});       \
  }
ZIRAN_WEBP_IMPORT(RGB, 3, 0, 1, 2, 3)
ZIRAN_WEBP_IMPORT(RGBA, 4, 0, 1, 2, 3)
ZIRAN_WEBP_IMPORT(RGBX, 4, 0, 1, 2, 4)
ZIRAN_WEBP_IMPORT(BGR, 3, 2, 1, 0, 3)
ZIRAN_WEBP_IMPORT(BGRA, 4, 2, 1, 0, 3)
ZIRAN_WEBP_IMPORT(BGRX, 4, 2, 1, 0, 4)
#undef ZIRAN_WEBP_IMPORT

WEBP_EXTERN void WebPMemoryWriterInit(WebPMemoryWriter *writer) {
  *writer = (WebPMemoryWriter){0};
}

WEBP_EXTERN void WebPMemoryWriterClear(WebPMemoryWriter *writer) {
  if (writer) {
    free(writer->mem);
    *writer = (WebPMemoryWriter){0};
  }
}

WEBP_EXTERN int WebPMemoryWrite(const uint8_t *data, size_t data_size,
                                const WebPPicture *picture) {
  WebPMemoryWriter *w = picture->custom_ptr;
  if (!w) {
    return 1;
  }
  if (data_size > w->max_size - w->size) {
    size_t need = w->size + data_size, room = w->max_size * 2;
    if (need < data_size) {
      return 0;
    }
    if (room < need) {
      room = need;
    }
    if (room < 8192) {
      room = 8192;
    }
    uint8_t *mem = realloc(w->mem, room);
    if (!mem) {
      return 0;
    }
    w->mem = mem;
    w->max_size = room;
  }
  if (data_size) {
    memcpy(w->mem + w->size, data, data_size);
  }
  w->size += data_size;
  return 1;
}

static int ziran_webp_send(WebPPicture *picture, const ZrwOut *image) {
  uint8_t header[20], pad = 0;
  uint32_t odd = image->size & 1;
  if (image->size > ZRW_MAX_PAYLOAD - 12) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_FILE_TOO_BIG);
  }
  memcpy(header, "RIFF", 4);
  zrw_put32(header + 4, 12 + image->size + odd);
  memcpy(header + 8, "WEBPVP8L", 8);
  zrw_put32(header + 16, image->size);
  if (picture->stats) {
    picture->stats->lossless_size = image->size;
    picture->stats->coded_size = 20 + image->size + odd;
  }
  if (!picture->writer(header, sizeof header, picture) ||
      !picture->writer(image->bytes, image->size, picture) ||
      (odd && !picture->writer(&pad, 1, picture))) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_BAD_WRITE);
  }
  return 1;
}

static int ziran_webp_progress(WebPPicture *picture, int percent) {
  return !picture->progress_hook || picture->progress_hook(percent, picture) ||
         ziran_webp_fail(picture, VP8_ENC_ERROR_USER_ABORT);
}

WEBP_EXTERN int WebPEncode(const WebPConfig *config, WebPPicture *picture) {
  if (!picture) {
    return 0;
  }
  picture->error_code = VP8_ENC_OK;
  if (!config) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_NULL_PARAMETER);
  }
  if (!WebPValidateConfig(config)) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_INVALID_CONFIGURATION);
  }
  if (!ziran_webp_check(picture)) {
    return 0;
  }
  if (picture->width > WEBP_MAX_DIMENSION || picture->height > WEBP_MAX_DIMENSION) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_BAD_DIMENSION);
  }
  if (config->lossless && !picture->argb && !picture->y) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_NULL_PARAMETER);
  }
  if (!config->lossless || config->near_lossless < 100 || !picture->argb) {
    return ziran_webp_fail(picture, VP8_ENC_ERROR_INVALID_CONFIGURATION);
  }
  if (picture->stats) {
    *picture->stats = (WebPAuxStats){.PSNR = {99, 99, 99, 99, 99}};
  }
  size_t width = picture->width, height = picture->height;
  if (!config->exact) {
    for (size_t y = 0; y < height; y++) {
      for (size_t x = 0; x < width; x++) {
        uint32_t *p = picture->argb + y * picture->argb_stride + x;
        if (!(*p >> 24)) {
          *p = 0;
        }
      }
    }
  }
  /* The codec takes packed rows. */
  uint32_t *packed = 0;
  if ((size_t)picture->argb_stride != width) {
    if (!(packed = malloc(width * height * sizeof *packed))) {
      return ziran_webp_fail(picture, VP8_ENC_ERROR_OUT_OF_MEMORY);
    }
    for (size_t y = 0; y < height; y++) {
      memcpy(packed + y * width, picture->argb + y * picture->argb_stride,
             width * sizeof *packed);
    }
  }
  ZrwOut image = {0};
  int ok = ziran_webp_progress(picture, 1);
  if (ok && !zrw_encode(packed ? packed : picture->argb, width, height, config->method,
                        &image)) {
    ok = ziran_webp_fail(picture, VP8_ENC_ERROR_OUT_OF_MEMORY);
  }
  ok = ok && ziran_webp_send(picture, &image) && ziran_webp_progress(picture, 100);
  free(image.bytes);
  free(packed);
  return ok;
}

static size_t ziran_webp_simple(const uint8_t *pixels, int width, int height,
                                int stride, ZrwLayout layout, uint8_t **output) {
  WebPPicture picture;
  WebPConfig config;
  WebPMemoryWriter writer;
  if (!output || !WebPConfigInit(&config) || !WebPPictureInit(&picture)) {
    return 0;
  }
  config.lossless = 1;
  picture.use_argb = 1;
  picture.width = width;
  picture.height = height;
  picture.writer = WebPMemoryWrite;
  picture.custom_ptr = &writer;
  WebPMemoryWriterInit(&writer);
  int ok = ziran_webp_import(&picture, pixels, stride, layout) &&
           WebPEncode(&config, &picture);
  WebPPictureFree(&picture);
  if (!ok) {
    WebPMemoryWriterClear(&writer);
  }
  *output = writer.mem;
  return writer.size;
}

#define ZIRAN_WEBP_ENCODE(name, ...)                                                   \
  WEBP_EXTERN size_t WebPEncodeLossless##name(                                         \
      const uint8_t *pixels, int width, int height, int stride, uint8_t **output) {    \
    return ziran_webp_simple(pixels, width, height, stride, (ZrwLayout){__VA_ARGS__},  \
                             output);                                                  \
  }
ZIRAN_WEBP_ENCODE(RGB, 3, 0, 1, 2, 3)
ZIRAN_WEBP_ENCODE(RGBA, 4, 0, 1, 2, 3)
ZIRAN_WEBP_ENCODE(BGR, 3, 2, 1, 0, 3)
ZIRAN_WEBP_ENCODE(BGRA, 4, 2, 1, 0, 3)
#undef ZIRAN_WEBP_ENCODE
#endif
