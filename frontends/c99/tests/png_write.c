/* Encode every color type and depth, metadata chunks and a failing output. */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct {
  uint8_t *bytes;
  size_t size, room, limit;
} Output;

static void put32(size_t n) {
  uint8_t b[4] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8),
                  (uint8_t)n};
  fwrite(b, 1, 4, stdout);
}

static void write_bytes(png_structp png, png_bytep bytes, png_size_t n) {
  Output *out = png_get_io_ptr(png);
  if (out->size + n > out->limit) {
    png_error(png, "output is full");
  }
  if (out->size + n > out->room) {
    out->room = (out->size + n) * 2;
    out->bytes = realloc(out->bytes, out->room);
  }
  memcpy(out->bytes + out->size, bytes, n);
  out->size += n;
}

static char said[256];

static void fail(png_structp png, const char *message) {
  strncat(said, message, sizeof said - strlen(said) - 1);
  strncat(said, ";", sizeof said - strlen(said) - 1);
  png_longjmp(png, 1);
}

static void warn(png_structp png, const char *message) {
  (void)png;
  strncat(said, message, sizeof said - strlen(said) - 1);
  strncat(said, ",", sizeof said - strlen(said) - 1);
}

typedef struct {
  unsigned width, height;
  int depth, color, interlace, level, noise, metadata, lines;
  size_t limit;
} Job;

static uint8_t *picture(const Job *job, size_t stride) {
  uint8_t *pixels = malloc(stride * job->height + 1);
  unsigned seed = 1;
  for (size_t y = 0; y < job->height; y++) {
    for (size_t x = 0; x < stride; x++) {
      seed = seed * 1103515245u + 12345u;
      pixels[y * stride + x] =
          (uint8_t)(job->noise ? seed >> 16 : (x * 3 + y * 5 + (x * y >> 6)));
    }
  }
  return pixels;
}

static void encode(const Job *job) {
  static const int channels[] = {1, 0, 3, 1, 2, 0, 4};
  Output out = {.limit = job->limit};
  size_t stride = ((size_t)job->width * job->depth * channels[job->color] + 7) / 8;
  uint8_t *pixels = picture(job, stride);
  said[0] = 0;
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, fail, warn);
  png_infop info = png_create_info_struct(png);
  volatile int status = 0;
  if (setjmp(png_jmpbuf(png))) {
    status = 1;
  } else {
    png_set_write_fn(png, &out, write_bytes, NULL);
    png_set_IHDR(png, info, job->width, job->height, job->depth, job->color,
                 job->interlace, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    if (job->level >= 0) {
      png_set_compression_level(png, job->level);
    }
    png_write_info(png, info);
    if (job->metadata) {
      static const uint8_t exif[] = "II*\0\x08\0\0\0\0\0";
      png_write_chunk(png, (png_const_bytep) "iCCP", exif, 5);
      png_write_chunk(png, (png_const_bytep) "eXIf", exif, sizeof exif);
      png_write_chunk(png, (png_const_bytep) "emPt", NULL, 0);
    }
    int passes = png_set_interlace_handling(png);
    for (int pass = 0; pass < passes; pass++) {
      for (int y = 0; y < job->lines; y++) {
        png_write_row(png, pixels + y * stride);
      }
    }
    png_write_end(png, info);
  }
  png_destroy_write_struct(&png, &info);
  put32(status);
  put32(strlen(said));
  fwrite(said, 1, strlen(said), stdout);
  put32(stride * job->height);
  fwrite(pixels, 1, stride * job->height, stdout);
  put32(out.size);
  if (out.size) {
    fwrite(out.bytes, 1, out.size, stdout);
  }
  free(out.bytes);
  free(pixels);
}

int main(void) {
  static const uint8_t formats[][2] = {{0, 1},  {0, 2}, {0, 4},  {0, 8},
                                       {0, 16}, {2, 8}, {2, 16}, {4, 8},
                                       {4, 16}, {6, 8}, {6, 16}};
  static const uint8_t sizes[][2] = {{1, 1}, {7, 1}, {1, 9}, {33, 21}};
  static const uint8_t levels[] = {1, 0, 9};
  int turn = 0;
  for (size_t f = 0; f < sizeof formats / 2; f++) {
    for (size_t s = 0; s < sizeof sizes / 2; s++) {
      for (int interlace = 0; interlace < 2; interlace++) {
        turn++;
        encode(&(Job){sizes[s][0], sizes[s][1], formats[f][1], formats[f][0], interlace,
                      turn % 4 ? levels[turn % 3] : -1, turn & 1, turn % 5 == 0,
                      sizes[s][1], 1u << 20});
      }
    }
  }
  /* Several IDAT chunks, then outputs that fill up, then wrong headers. */
  encode(&(Job){160, 120, 8, 6, 0, 1, 1, 1, 120, 1u << 20});
  encode(&(Job){400, 300, 8, 6, 0, 1, 0, 0, 300, 1u << 20});
  for (size_t limit = 0; limit < 60000; limit = limit * 3 + 7) {
    encode(&(Job){160, 120, 8, 6, 0, 1, 1, 0, 120, limit});
  }
  encode(&(Job){4, 4, 8, 6, 0, 1, 0, 0, 0, 1000});
  encode(&(Job){4, 4, 8, 3, 0, 1, 0, 0, 4, 1000});
  encode(&(Job){0, 4, 8, 6, 0, 1, 0, 0, 4, 1000});
  encode(&(Job){4, 1000001, 4, 6, 2, 1, 0, 0, 0, 1000});
  return 0;
}
