/* Encode pictures and write a status line, the pixels and the file of each,
 * every one after its length. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <webp/encode.h>
#include <webp/mux.h>

static uint32_t state = 7;

static uint32_t next(void) {
  state ^= state << 13;
  state ^= state >> 17;
  return state ^= state << 5;
}

/* 0: smooth, 1: a photo, 2: noise, 3 to 6: 1, 2, 7 and 40 colors, 7: rows
 * that repeat, 8: 256 colors in noise */
static void paint(uint8_t *p, int width, int height, int kind, int alpha) {
  static const uint8_t colors[] = {1, 2, 7, 40};
  uint32_t base = next();
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++, p += 4) {
      uint32_t n = next(), v = x * 5 + y * 3;
      int smooth = 90 + ((x * x / 9 + y * 7) & 127) - ((x * y / 40) & 63);
      switch (kind) {
      case 0:
        p[0] = v, p[1] = v / 2, p[2] = 255 - y;
        break;
      case 1:
        p[0] = smooth + n % 9, p[1] = smooth / 2 + n % 5, p[2] = smooth / 4 + 90;
        break;
      case 2:
        p[0] = n, p[1] = n >> 8, p[2] = n >> 16;
        break;
      case 7:
        v = (x * 73 ^ x >> 2) + y / 9, p[0] = v, p[1] = v * 3, p[2] = 77;
        break;
      case 8:
        p[0] = n >> 9, p[1] = p[0] * 7, p[2] = 1;
        break;
      default:
        v = ((x / 3 ^ y / 2) + n / 9 % 5 / 4) % colors[kind - 3];
        p[0] = v * 31 + base, p[1] = v * 90, p[2] = 200 - v;
      }
      p[3] = n >> 24;
      if (alpha < 3) {
        p[3] = !alpha ? 255 : alpha == 1 ? x * 255 / width : (x / 9 & 1) * 255;
      }
    }
  }
}

static void field(const void *bytes, size_t size) {
  uint8_t head[4] = {size >> 24, size >> 16, size >> 8, size};
  fwrite(head, 1, 4, stdout);
  if (size) {
    fwrite(bytes, 1, size, stdout);
  }
}

typedef struct {
  int left;
} Limit;

static int limited(const uint8_t *data, size_t size, const WebPPicture *picture) {
  Limit *limit = picture->custom_ptr;
  (void)data;
  (void)size;
  return limit->left-- > 0;
}

static int stop(int percent, const WebPPicture *picture) {
  (void)picture;
  return percent < 1;
}

static void job(int k, int width, int height, int kind, int alpha, int metadata) {
  WebPConfig config;
  WebPPicture picture;
  WebPMemoryWriter writer;
  size_t stride = (size_t)width * 4 + k % 3 * 4, size = stride * height;
  uint8_t *pixels = malloc(size), *packed = malloc((size_t)width * height * 4);
  char line[200];
  paint(packed, width, height, kind, alpha);
  memset(pixels, 0x33, size);
  for (int y = 0; y < height; y++) {
    memcpy(pixels + y * stride, packed + (size_t)y * width * 4, (size_t)width * 4);
  }
  WebPConfigInit(&config);
  WebPPictureInit(&picture);
  WebPMemoryWriterInit(&writer);
  config.lossless = config.exact = 1;
  config.method = k % 7;
  picture.use_argb = 1;
  picture.width = width;
  picture.height = height;
  picture.writer = WebPMemoryWrite;
  picture.custom_ptr = &writer;
  int import = WebPPictureImportRGBA(&picture, pixels, stride);
  int ok = import && WebPEncode(&config, &picture);
  WebPPictureFree(&picture);
  WebPData file = {writer.mem, writer.size}, out = {0};
  int error = 0;
  if (metadata) {
    WebPMux *mux = WebPMuxCreate(&file, 0);
    WebPData icc = {pixels, 1 + size / 3}, exif = {pixels + 1, size / 2};
    if (metadata & 1) {
      error += WebPMuxSetChunk(mux, "ICCP", &icc, 0);
    }
    if (metadata & 2) {
      error += WebPMuxSetChunk(mux, "EXIF", &exif, 0);
    }
    error += WebPMuxAssemble(mux, &out);
    WebPMuxDelete(mux);
    file = out;
  }
  sprintf(line, "job %d %dx%d kind %d alpha %d import %d ok %d error %d mux %d", k,
          width, height, kind, alpha, import, ok, picture.error_code, error);
  field(line, strlen(line));
  field(packed, (size_t)width * height * 4);
  field(file.bytes, file.size);
  WebPDataClear(&out);
  WebPMemoryWriterClear(&writer);
  free(pixels);
  free(packed);
}

static void refuse(void) {
  static const char *const names[] = {"fine",   "stopped", "write 1",  "write 2",
                                      "zero",   "wide",    "quality",  "method",
                                      "config", "empty",   "not exact"};
  uint8_t pixels[4 * 4 * 4], *out = 0;
  for (int k = 0; k < 11; k++) {
    WebPConfig config;
    WebPPicture picture;
    Limit limit = {k == 2 ? 0 : k == 3 ? 1 : 100};
    char line[300];
    paint(pixels, 4, 4, 2, 2);
    pixels[3] = 0;
    WebPConfigInit(&config);
    WebPPictureInit(&picture);
    config.lossless = 1;
    config.quality = k == 6 ? 101 : 75;
    config.method = k == 7 ? 7 : 4;
    picture.use_argb = 1;
    picture.width = k == 4 ? 0 : 4;
    picture.height = 4;
    picture.writer = limited;
    picture.custom_ptr = &limit;
    picture.progress_hook = k == 1 ? stop : 0;
    int import = k == 9 ? -1 : WebPPictureImportRGBA(&picture, pixels, 16);
    if (k == 5) {
      picture.width = WEBP_MAX_DIMENSION + 1;
    }
    int ok = WebPEncode(k == 8 ? 0 : &config, &picture);
    unsigned first = picture.argb ? picture.argb[0] : 1;
    WebPPictureFree(&picture);
    sprintf(line, "%s import %d ok %d error %d first %d", names[k], import, ok,
            picture.error_code, k == 10 ? (int)first : 0);
    field(line, strlen(line));
    field(0, 0);
    field(0, 0);
  }
  static const int strides[] = {15, 16, -16, 40};
  for (int k = 0; k < 4; k++) {
    WebPPicture picture;
    char line[100];
    WebPPictureInit(&picture);
    picture.use_argb = 1;
    picture.width = 4;
    picture.height = 1;
    int import = WebPPictureImportBGRA(&picture, pixels, strides[k]);
    sprintf(line, "stride %d %d %08x", strides[k], import,
            import ? (unsigned)picture.argb[0] : 0);
    WebPPictureFree(&picture);
    field(line, strlen(line));
    field(0, 0);
    field(0, 0);
  }
  for (int y = 0; y < 16; y++) {
    pixels[y * 4 + 3] = 200;
  }
  size_t size = WebPEncodeLosslessRGBA(pixels, 4, 4, 16, &out);
  field("simple", 6);
  field(pixels, sizeof pixels);
  field(out, size);
  WebPFree(out);
}

static void configurations(void) {
  for (int k = 0; k < 18; k++) {
    WebPConfig c;
    char line[400];
    int ok = k < 6   ? WebPConfigPreset(&c, (WebPPreset)k, 10 * k)
             : k < 7 ? WebPConfigInit(&c)
                     : WebPConfigInit(&c) + 2 * WebPConfigLosslessPreset(&c, k - 7);
    sprintf(line,
            "config %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d "
            "%d %d",
            ok, c.lossless, (int)c.quality, c.method, c.image_hint, c.target_size,
            c.segments, c.sns_strength, c.filter_strength, c.filter_sharpness,
            c.filter_type, c.autofilter, c.alpha_compression, c.alpha_filtering,
            c.alpha_quality, c.pass, c.preprocessing, c.partitions, c.partition_limit,
            c.near_lossless, c.exact, c.use_sharp_yuv, c.qmin, c.qmax);
    field(line, strlen(line));
    field(0, 0);
    field(0, 0);
  }
}

int main(void) {
  static const int sizes[][2] = {{1, 1},   {2, 3},   {5, 1},    {1, 9},
                                 {16, 16}, {17, 15}, {33, 47},  {64, 20},
                                 {9, 90},  {8, 8},   {129, 65}, {100, 75}};
  int k = 0;
  configurations();
  refuse();
  for (int kind = 0; kind < 9; kind++) {
    for (int alpha = 0; alpha < 4; alpha++) {
      for (int size = kind & 1; size < 12; size += 2, k++) {
        job(k, sizes[size][0], sizes[size][1], kind, alpha, k % 5 == 0 ? 0 : k % 4);
      }
    }
  }
  for (int kind = 0; kind < 9; kind++) {
    job(kind == 1 ? 4 : k++, 400, 300, kind, kind == 7, 3);
  }
  job(k++, 16383, 2, 1, 0, 0);
  job(k++, 1, 16383, 5, 0, 0);
  return 0;
}
