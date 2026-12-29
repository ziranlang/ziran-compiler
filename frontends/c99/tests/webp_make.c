/* Write length-prefixed WebP files made by libwebp: lossy, lossless, with alpha
 * planes, metadata and animation. This program only runs with libwebp. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <webp/encode.h>
#include <webp/mux.h>

static uint32_t state = 1;

static uint32_t next(void) {
  state ^= state << 13;
  state ^= state >> 17;
  return state ^= state << 5;
}

/* 0: smooth, 1: a photo, 2: noise, 3: 16 colors, 4: 2 colors, 5: flat, 6: text,
 * 7: 200 colors */
static void paint(uint8_t *p, int width, int height, int kind, int alpha) {
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++, p += 4) {
      uint32_t n = next(), v = x * 5 + y * 3;
      int smooth = 128 + ((x * x / 9 + y * 7) & 127) - ((x * y / 40) & 63);
      switch (kind) {
      case 0:
        p[0] = v, p[1] = v / 2, p[2] = 255 - y;
        break;
      case 1:
        p[0] = smooth + n % 9, p[1] = smooth / 2 + n % 5, p[2] = 90 + smooth / 4;
        break;
      case 2:
        p[0] = n, p[1] = n >> 8, p[2] = n >> 16;
        break;
      case 3:
        v = (x / 3 ^ y / 5) & 15, p[0] = v * 16, p[1] = v * 40, p[2] = 200 - v;
        break;
      case 4:
        p[0] = p[1] = p[2] = (x / 4 + y / 4) & 1 ? 250 : 10;
        break;
      case 5:
        p[0] = 12, p[1] = 200, p[2] = 90;
        break;
      case 6:
        p[0] = p[1] = p[2] = n % 11 ? 255 : 0;
        break;
      default:
        v = (x * y + x) % 200, p[0] = v, p[1] = v * 7, p[2] = v ^ 85;
      }
      p[3] =
          !alpha       ? 255
          : alpha == 1 ? (x * 255 / width)
          : alpha == 2
              ? ((x - width / 2) * (x - width / 2) + y * y < width * height / 6) * 255
          : alpha == 3 ? n >> 24
                       : (x / 4 & 3) * 80;
    }
  }
}

static void put(WebPData data) {
  uint8_t head[4] = {data.size >> 24, data.size >> 16, data.size >> 8, data.size};
  fwrite(head, 1, 4, stdout);
  fwrite(data.bytes, 1, data.size, stdout);
}

static WebPData encode(const WebPConfig *config, int width, int height, int kind,
                       int alpha) {
  WebPPicture picture;
  WebPMemoryWriter writer;
  uint8_t *pixels = malloc((size_t)width * height * 4);
  paint(pixels, width, height, kind, alpha);
  WebPMemoryWriterInit(&writer);
  WebPPictureInit(&picture);
  picture.use_argb = config->lossless;
  picture.width = width;
  picture.height = height;
  picture.writer = WebPMemoryWrite;
  picture.custom_ptr = &writer;
  if (!WebPPictureImportRGBA(&picture, pixels, width * 4) ||
      !WebPEncode(config, &picture)) {
    exit(1);
  }
  WebPPictureFree(&picture);
  free(pixels);
  return (WebPData){writer.mem, writer.size};
}

static const int sizes[][2] = {{1, 1},    {2, 3},   {5, 1},   {1, 9},
                               {16, 16},  {17, 15}, {33, 47}, {64, 20},
                               {100, 75}, {31, 90}, {8, 8},   {129, 65}};

static void lossy(int count) {
  for (int k = 0; k < count; k++) {
    WebPConfig c;
    const int *size = sizes[k % 12];
    WebPConfigInit(&c);
    c.quality = next() % 6 ? next() % 101 : k % 2 * 100;
    c.method = next() % 7;
    c.segments = 1 + next() % 4;
    c.sns_strength = next() % 101;
    c.filter_strength = next() % 4 ? next() % 101 : 0;
    c.filter_sharpness = next() % 8;
    c.filter_type = next() % 2;
    c.autofilter = next() % 5 == 0;
    c.partitions = next() % 4;
    c.pass = 1 + next() % 3;
    c.alpha_compression = next() % 4 != 0;
    c.alpha_filtering = next() % 3;
    c.alpha_quality = next() % 3 ? 100 : next() % 101;
    c.exact = next() % 2;
    put(encode(&c, size[0], size[1], next() % 8, next() % 2 ? 1 + next() % 4 : 0));
  }
}

static void lossless(int count) {
  for (int k = 0; k < count; k++) {
    WebPConfig c;
    const int *size = sizes[k % 12];
    WebPConfigInit(&c);
    c.lossless = 1;
    c.method = next() % 7;
    c.quality = next() % 5 ? next() % 101 : 100;
    c.near_lossless = next() % 4 ? 100 : next() % 101;
    c.exact = next() % 2;
    put(encode(&c, size[0], size[1], k / 12 % 8, next() % 2 ? 1 + next() % 4 : 0));
  }
}

static void animations(int count) {
  static const char bytes[] = "II*\0 some metadata of odd size, or not";
  for (int k = 0; k < count; k++) {
    WebPMux *mux = WebPMuxNew();
    WebPData out;
    int frames = k % 5;
    for (int f = 0; f < frames; f++) {
      WebPConfig c;
      WebPConfigInit(&c);
      c.lossless = next() % 2;
      WebPData image =
          encode(&c, 20 + next() % 30, 20 + next() % 20, next() % 8, next() % 3);
      WebPMuxFrameInfo info = {.bitstream = image,
                               .id = WEBP_CHUNK_ANMF,
                               .x_offset = next() % 20 & ~1,
                               .y_offset = next() % 20 & ~1,
                               .duration = next() % 1000,
                               .dispose_method = next() % 2,
                               .blend_method = next() % 2};
      WebPMuxPushFrame(mux, &info, 1);
      WebPDataClear(&image);
    }
    if (frames) {
      WebPMuxAnimParams params = {next(), next() % 9};
      WebPMuxSetAnimationParams(mux, &params);
      if (k % 3 == 0) {
        WebPMuxSetCanvasSize(mux, 200, 100);
      }
    } else {
      WebPConfig c;
      WebPConfigInit(&c);
      c.lossless = k / 5 % 2;
      WebPData image = encode(&c, 30, 20, k / 5 % 8, k / 10 % 2);
      WebPMuxSetImage(mux, &image, 1);
      WebPDataClear(&image);
    }
    static const char tags[4][5] = {"ICCP", "EXIF", "XMP ", "teST"};
    for (int t = 0; t < 4; t++) {
      if (next() % 2) {
        WebPData chunk = {(const uint8_t *)bytes, 1 + next() % 39};
        WebPMuxSetChunk(mux, tags[t], &chunk, 1);
      }
    }
    if (WebPMuxAssemble(mux, &out) == WEBP_MUX_OK) {
      put(out);
    }
    WebPDataClear(&out);
    WebPMuxDelete(mux);
  }
}

int main(int argc, char **argv) {
  int count = argc > 2 ? atoi(argv[2]) : 1;
  if (argc < 2) {
    return 1;
  }
  state += argv[1][0];
  if (!strcmp(argv[1], "lossy")) {
    lossy(count);
  } else if (!strcmp(argv[1], "lossless")) {
    lossless(count);
  } else {
    animations(count);
  }
  return 0;
}
