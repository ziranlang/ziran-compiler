/* Decode length-prefixed PNG files from standard input and report everything the
 * API shows: messages, properties, pixels and kept chunks. */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  EXPAND = 1,
  SWAP = 2,
  PASSES = 4,
  KEEP = 8,
  KEEP_ALL = 16,
  SKIP = 32,
  SMALL = 64
};

typedef struct {
  const uint8_t *p;
  size_t left;
} Source;

static struct {
  uint8_t *pixels, *row;
  size_t size, lines;
} image;

static void read_bytes(png_structp png, png_bytep out, size_t n) {
  Source *s = png_get_io_ptr(png);
  if (n > s->left) {
    png_error(png, "truncated PNG");
  }
  memcpy(out, s->p, n);
  s->p += n;
  s->left -= n;
}

static void fail(png_structp png, const char *message) {
  printf("error %s\n", message);
  png_longjmp(png, 1);
}

static void warn(png_structp png, const char *message) {
  (void)png;
  printf("warning %s\n", message);
}

static void rows(png_structp png, png_infop info, int flags) {
  static const uint8_t left[] = {0, 4, 0, 2, 0, 1, 0}, dx[] = {8, 8, 4, 4, 2, 2, 1};
  static const uint8_t top[] = {0, 0, 4, 0, 2, 0, 1}, dy[] = {8, 8, 8, 4, 4, 2, 2};
  size_t stride = png_get_rowbytes(png, info), width = png_get_image_width(png, info);
  size_t height = png_get_image_height(png, info);
  size_t bits = png_get_channels(png, info) * png_get_bit_depth(png, info);
  int interlaced = png_get_interlace_type(png, info);
  image.size = stride * height;
  image.pixels = calloc(1, image.size);
  uint8_t *row = image.row = calloc(1, stride);
  if (interlaced && !(flags & PASSES)) {
    for (int pass = 0; pass < 7; pass++) {
      size_t w = (width + dx[pass] - 1 - left[pass]) / dx[pass];
      size_t h = (height + dy[pass] - 1 - top[pass]) / dy[pass];
      for (size_t y = 0; w && y < h; y++, image.lines++) {
        memset(row, 0, stride);
        png_read_row(png, row, NULL);
        size_t last = w * bits;
        for (size_t i = 0; i < last / 8; i++) {
          printf("%02x", row[i]);
        }
        printf(" %02x\n", last & 7 ? row[last / 8] >> (8 - (last & 7)) : 0);
      }
    }
  } else {
    int passes = png_set_interlace_handling(png);
    for (int pass = 0; pass < passes; pass++) {
      for (size_t y = 0; y < height; y++, image.lines++) {
        png_read_row(png, image.pixels + y * stride, NULL);
      }
    }
  }
}

static void decode(const uint8_t *bytes, size_t size, int flags) {
  Source s = {bytes, size};
  memset(&image, 0, sizeof image);
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, fail, warn);
  png_infop info = png_create_info_struct(png);
  if (!setjmp(png_jmpbuf(png))) {
    png_set_read_fn(png, &s, read_bytes);
    png_set_chunk_malloc_max(png, flags & SMALL ? 64 : 16u << 20);
    if (flags & KEEP) {
      png_set_keep_unknown_chunks(png, PNG_HANDLE_CHUNK_ALWAYS,
                                  (png_const_bytep) "iCCP\0eXIf", 2);
    }
    if (flags & KEEP_ALL) {
      png_set_keep_unknown_chunks(png, PNG_HANDLE_CHUNK_ALWAYS, NULL, 0);
    }
    png_read_info(png, info);
    printf("stored %u %u %d %d %d\n", png_get_image_width(png, info),
           png_get_image_height(png, info), png_get_bit_depth(png, info),
           png_get_color_type(png, info), png_get_interlace_type(png, info));
    if (flags & EXPAND) {
      png_set_expand(png);
    }
    if (flags & SWAP) {
      png_set_swap(png);
    }
    if (flags & PASSES) {
      printf("passes %d\n", png_set_interlace_handling(png));
    }
    png_read_update_info(png, info);
    printf("output %d %d %d %u\n", png_get_bit_depth(png, info),
           png_get_color_type(png, info), png_get_channels(png, info),
           (unsigned)png_get_rowbytes(png, info));
    if (!(flags & SKIP)) {
      rows(png, info, flags);
    }
    png_read_end(png, info);
    printf("complete\n");
  }
  printf("lines %u left %u pixels ", (unsigned)image.lines, (unsigned)s.left);
  for (size_t i = 0; i < image.size; i++) {
    printf("%02x", image.pixels[i]);
  }
  png_unknown_chunkp chunks;
  int count = png_get_unknown_chunks(png, info, &chunks);
  printf("\nchunks %d\n", count);
  for (int i = 0; i < count; i++) {
    printf("%s %d %u ", (char *)chunks[i].name, chunks[i].location,
           (unsigned)chunks[i].size);
    for (size_t k = 0; k < chunks[i].size; k++) {
      printf("%02x", chunks[i].data[k]);
    }
    printf("\n");
  }
  png_destroy_read_struct(&png, &info, NULL);
  free(image.pixels);
  free(image.row);
}

int main(void) {
  uint8_t head[5];
  for (int i = 0; i < 9; i++) {
    printf("%d ", png_sig_cmp((png_const_bytep) "\x89PNG\r\n\x1a\n", i, 8) == 0);
  }
  printf("%d\n", png_sig_cmp((png_const_bytep) "\x89PNG\r\n\x1a!", 0, 8) != 0);
  while (fread(head, 1, 5, stdin) == 5) {
    size_t size = (size_t)head[1] << 24 | head[2] << 16 | head[3] << 8 | head[4];
    uint8_t *bytes = malloc(size + 1);
    if (!bytes || fread(bytes, 1, size, stdin) != size) {
      return 1;
    }
    decode(bytes, size, head[0]);
    printf("--\n");
    free(bytes);
  }
  return 0;
}
