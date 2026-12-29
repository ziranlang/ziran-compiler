#ifndef ZIRAN_C_PNG_H
#define ZIRAN_C_PNG_H
/* The libpng 1.6 calls that read and write images by lines. */
#include <setjmp.h>
#include <stdio.h>
#include "../../../../../modules/raster/png_read.h"
#include "../../../../../modules/raster/png_write.h"
#define PNG_LIBPNG_VER_STRING "1.6.48"
#define PNG_LIBPNG_VER 10648
#define PNG_COLOR_MASK_PALETTE 1
#define PNG_COLOR_MASK_COLOR 2
#define PNG_COLOR_MASK_ALPHA 4
#define PNG_COLOR_TYPE_GRAY 0
#define PNG_COLOR_TYPE_RGB 2
#define PNG_COLOR_TYPE_PALETTE 3
#define PNG_COLOR_TYPE_GRAY_ALPHA 4
#define PNG_COLOR_TYPE_RGB_ALPHA 6
#define PNG_COLOR_TYPE_RGBA PNG_COLOR_TYPE_RGB_ALPHA
#define PNG_COLOR_TYPE_GA PNG_COLOR_TYPE_GRAY_ALPHA
#define PNG_INTERLACE_NONE 0
#define PNG_INTERLACE_ADAM7 1
#define PNG_COMPRESSION_TYPE_BASE 0
#define PNG_COMPRESSION_TYPE_DEFAULT 0
#define PNG_FILTER_TYPE_BASE 0
#define PNG_FILTER_TYPE_DEFAULT 0
#define PNG_HANDLE_CHUNK_AS_DEFAULT 0
#define PNG_HANDLE_CHUNK_NEVER 1
#define PNG_HANDLE_CHUNK_IF_SAFE 2
#define PNG_HANDLE_CHUNK_ALWAYS 3
#define PNG_HAVE_IHDR 1
#define PNG_HAVE_PLTE 2
#define PNG_AFTER_IDAT 8
#define PNG_UINT_31_MAX ((png_uint_32)0x7fffffff)
#define PNG_SIZE_MAX SIZE_MAX

typedef uint8_t png_byte;
typedef uint16_t png_uint_16;
typedef uint32_t png_uint_32;
typedef int32_t png_int_32;
typedef size_t png_size_t;
typedef size_t png_alloc_size_t;
typedef void *png_voidp;
typedef const void *png_const_voidp;
typedef png_byte *png_bytep;
typedef const png_byte *png_const_bytep;
typedef png_bytep *png_bytepp;
typedef char *png_charp;
typedef const char *png_const_charp;

typedef struct png_struct_def png_struct;
typedef png_struct *png_structp;
typedef const png_struct *png_const_structp;
typedef png_structp *png_structpp;
typedef void (*png_error_ptr)(png_structp, png_const_charp);
typedef void (*png_rw_ptr)(png_structp, png_bytep, size_t);
typedef void (*png_flush_ptr)(png_structp);
typedef void (*png_longjmp_ptr)(jmp_buf, int);

typedef ZrPngChunk png_unknown_chunk;
typedef png_unknown_chunk *png_unknown_chunkp;
typedef const png_unknown_chunk *png_const_unknown_chunkp;
typedef png_unknown_chunkp *png_unknown_chunkpp;

struct png_struct_def {
  ZrPng codec;
  int reading;
  png_voidp error_ptr, io_ptr;
  png_error_ptr error_fn, warning_fn;
  png_rw_ptr transfer_fn;
  png_longjmp_ptr longjmp_fn;
  jmp_buf jump;
};

typedef struct png_info_def {
  png_uint_32 width, height;
  unsigned bit_depth, color_type, interlace_type;
  ZrPngChunks chunks;
} png_info;

typedef png_info *png_infop;
typedef const png_info *png_const_infop;
typedef png_infop *png_infopp;

static inline jmp_buf *png_set_longjmp_fn(png_structp png, png_longjmp_ptr jump,
                                          size_t size) {
  if (!png || size != sizeof(jmp_buf)) {
    return NULL;
  }
  png->longjmp_fn = jump;
  return &png->jump;
}

#define png_jmpbuf(png) (*png_set_longjmp_fn((png), longjmp, sizeof(jmp_buf)))

static inline void png_longjmp(png_const_structp png, int value) {
  if (png && png->longjmp_fn) {
    png->longjmp_fn(((png_structp)png)->jump, value);
  }
  abort();
}

static inline void png_error(png_const_structp png, png_const_charp message) {
  if (png && png->error_fn) {
    png->error_fn((png_structp)png, message);
  }
  fprintf(stderr, "libpng error: %s\n", message ? message : "undefined");
  png_longjmp(png, 1);
}

static inline void png_warning(png_const_structp png, png_const_charp message) {
  if (png && png->warning_fn) {
    png->warning_fn((png_structp)png, message);
  } else {
    fprintf(stderr, "libpng warning: %s\n", message);
  }
}

static void __png_fail(void *host, const char *message) {
  png_error(host, message);
}

static void __png_warn(void *host, const char *message) {
  png_warning(host, message);
}

static void __png_transfer(void *host, uint8_t *bytes, size_t size) {
  png_structp png = host;
  if (!png->transfer_fn) {
    png_error(png, png->reading ? "Call to NULL read function"
                                : "Call to NULL write function");
  }
  png->transfer_fn(png, bytes, size);
}

static inline png_structp __png_create(png_const_charp version, png_voidp error_ptr,
                                       png_error_ptr error_fn, png_error_ptr warning_fn,
                                       int reading) {
  png_structp png = calloc(1, sizeof *png);
  if (!png) {
    return NULL;
  }
  png->reading = reading;
  png->error_ptr = error_ptr;
  png->error_fn = error_fn;
  png->warning_fn = warning_fn;
  /* Releases that share the first two numbers are compatible. */
  if (!version || strncmp(version, PNG_LIBPNG_VER_STRING, 4)) {
    char text[128];
    snprintf(text, sizeof text, "Application built with libpng-%s but running with %s",
             version ? version : "", PNG_LIBPNG_VER_STRING);
    png_warning(png, text);
    free(png);
    return NULL;
  }
  png->codec.host = png;
  png->codec.transfer = __png_transfer;
  png->codec.fail = __png_fail;
  png->codec.warn = __png_warn;
  png->codec.limit = 8000000;
  png->codec.cache = 1000;
  png->codec.level = Z_DEFAULT_COMPRESSION;
  return png;
}

static inline png_structp png_create_read_struct(png_const_charp version,
                                                 png_voidp error_ptr,
                                                 png_error_ptr error_fn,
                                                 png_error_ptr warning_fn) {
  return __png_create(version, error_ptr, error_fn, warning_fn, 1);
}

static inline png_structp png_create_write_struct(png_const_charp version,
                                                  png_voidp error_ptr,
                                                  png_error_ptr error_fn,
                                                  png_error_ptr warning_fn) {
  return __png_create(version, error_ptr, error_fn, warning_fn, 0);
}

static inline png_infop png_create_info_struct(png_const_structp png) {
  return png ? calloc(1, sizeof(png_info)) : NULL;
}

static inline void png_destroy_info_struct(png_const_structp png, png_infopp info) {
  if (!png || !info || !*info) {
    return;
  }
  for (int i = 0; i < (*info)->chunks.count; i++) {
    free((*info)->chunks.items[i].data);
  }
  free((*info)->chunks.items);
  free(*info);
  *info = NULL;
}

static inline void png_destroy_read_struct(png_structpp png, png_infopp info,
                                           png_infopp end) {
  if (png && *png) {
    png_destroy_info_struct(*png, end);
    png_destroy_info_struct(*png, info);
    zrp_close_reader(&(*png)->codec);
    free(*png);
    *png = NULL;
  }
}

static inline void png_destroy_write_struct(png_structpp png, png_infopp info) {
  if (png && *png) {
    png_destroy_info_struct(*png, info);
    zrp_close_writer(&(*png)->codec);
    free(*png);
    *png = NULL;
  }
}

static inline png_voidp png_get_error_ptr(png_const_structp png) {
  return png ? png->error_ptr : NULL;
}

static inline png_voidp png_get_io_ptr(png_const_structp png) {
  return png ? png->io_ptr : NULL;
}

static inline void png_set_read_fn(png_structp png, png_voidp io_ptr, png_rw_ptr read) {
  if (png) {
    png->io_ptr = io_ptr;
    png->transfer_fn = read;
  }
}

/* Nothing is buffered between chunks, so there is nothing to flush. */
static inline void png_set_write_fn(png_structp png, png_voidp io_ptr, png_rw_ptr write,
                                    png_flush_ptr flush) {
  (void)flush;
  if (png) {
    png->io_ptr = io_ptr;
    png->transfer_fn = write;
  }
}

static inline int png_sig_cmp(png_const_bytep sig, size_t start, size_t count) {
  if (!count || start > 7) {
    return -1;
  }
  return memcmp(sig + start, zrp_signature + start,
                count > 8 - start ? 8 - start : count);
}

static inline void png_set_chunk_malloc_max(png_structp png, png_alloc_size_t size) {
  if (png) {
    png->codec.limit = size ? size : SIZE_MAX;
  }
}

static inline void png_set_keep_unknown_chunks(png_structp png, int keep,
                                               png_const_bytep names, int count) {
  if (!png) {
    return;
  }
  if (keep < 0 || keep > PNG_HANDLE_CHUNK_ALWAYS) {
    png_error(png, "png_set_keep_unknown_chunks: invalid keep");
  }
  if (count < 0) {
    static const uint8_t known[] = "bKGD\0cHRM\0cICP\0cLLI\0eXIf\0gAMA\0hIST\0"
                                   "iCCP\0iTXt\0mDCV\0oFFs\0pCAL\0pHYs\0sBIT\0"
                                   "sCAL\0sPLT\0sTER\0sRGB\0tEXt\0tIME\0zTXt";
    png->codec.keep_default = keep;
    names = known;
    count = sizeof known / 5;
  }
  if (count && !names) {
    png_error(png, "png_set_keep_unknown_chunks: no chunk list");
  }
  if (!zrp_keep(&png->codec, keep, names, count)) {
    png_error(png, "Out of memory");
  }
}

static inline int png_get_unknown_chunks(png_const_structp png, png_infop info,
                                         png_unknown_chunkpp chunks) {
  if (!png || !info || !chunks) {
    return 0;
  }
  *chunks = info->chunks.items;
  return info->chunks.count;
}

static inline void png_read_info(png_structp png, png_infop info) {
  if (png && info) {
    zrp_read_info(&png->codec, &info->chunks);
    info->width = png->codec.width;
    info->height = png->codec.height;
    info->bit_depth = png->codec.depth;
    info->color_type = png->codec.color;
    info->interlace_type = png->codec.interlaced;
  }
}

/* A transformation must be known before the lines are laid out. */
static inline int __png_adjustable(png_structp png) {
  if (png && png->codec.ready) {
    png_error(png, "invalid after png_start_read_image or png_read_update_info");
  }
  return png != NULL;
}

static inline void png_set_expand(png_structp png) {
  if (__png_adjustable(png)) {
    png->codec.expand = 1;
  }
}

static inline void png_set_swap(png_structp png) {
  if (png && !png->reading) {
    png_error(png, "png_set_swap is not supported when writing");
  }
  if (png && png->codec.depth == 16) {
    png->codec.swap = 1;
  }
}

static inline int png_set_interlace_handling(png_structp png) {
  if (!png || !png->codec.interlaced) {
    return 1;
  }
  if (!png->codec.deinterlace && __png_adjustable(png)) {
    png->codec.deinterlace = 1;
  }
  return 7;
}

static inline void png_read_update_info(png_structp png, png_infop info) {
  if (!png) {
    return;
  }
  if (png->codec.ready) {
    png_error(png, "png_read_update_info/png_start_read_image: duplicate call");
  }
  zrp_start(&png->codec);
  if (info) {
    zrp_output_format(&png->codec, &info->color_type, &info->bit_depth);
  }
}

static inline png_uint_32 png_get_image_width(png_const_structp png,
                                              png_const_infop info) {
  return png && info ? info->width : 0;
}

static inline png_uint_32 png_get_image_height(png_const_structp png,
                                               png_const_infop info) {
  return png && info ? info->height : 0;
}

static inline png_byte png_get_bit_depth(png_const_structp png, png_const_infop info) {
  return png && info ? (png_byte)info->bit_depth : 0;
}

static inline png_byte png_get_color_type(png_const_structp png, png_const_infop info) {
  return png && info ? (png_byte)info->color_type : 0;
}

static inline png_byte png_get_interlace_type(png_const_structp png,
                                              png_const_infop info) {
  return png && info ? (png_byte)info->interlace_type : 0;
}

static inline png_byte png_get_channels(png_const_structp png, png_const_infop info) {
  return png && info && info->width ? (png_byte)zrp_channels(info->color_type) : 0;
}

static inline size_t png_get_rowbytes(png_const_structp png, png_const_infop info) {
  return png && info
             ? zrp_bytes(zrp_channels(info->color_type) * info->bit_depth, info->width)
             : 0;
}

static inline void png_read_row(png_structp png, png_bytep row, png_bytep display) {
  if (png && display) {
    png_error(png, "png_read_row: display rows are not supported");
  }
  if (png) {
    zrp_read_row(&png->codec, row);
  }
}

static inline void png_read_end(png_structp png, png_infop info) {
  if (png) {
    zrp_read_end(&png->codec, info ? &info->chunks : NULL);
  }
}

static inline void png_set_IHDR(png_const_structp png, png_infop info,
                                png_uint_32 width, png_uint_32 height, int bit_depth,
                                int color_type, int interlace_type,
                                int compression_type, int filter_type) {
  if (!png || !info) {
    return;
  }
  zrp_check_header((ZrPng *)&png->codec, width, height, bit_depth, color_type,
                   interlace_type, compression_type, filter_type);
  info->width = width;
  info->height = height;
  info->bit_depth = bit_depth;
  info->color_type = color_type;
  info->interlace_type = interlace_type;
}

static inline void png_set_compression_level(png_structp png, int level) {
  if (png) {
    png->codec.level = level;
  }
}

static inline void png_write_info(png_structp png, png_const_infop info) {
  if (!png || !info || png->codec.mode & ZRP_HAVE_IHDR) {
    return;
  }
  ZrPng *p = &png->codec;
  p->width = info->width;
  p->height = info->height;
  p->depth = info->bit_depth;
  p->color = info->color_type;
  p->interlaced = info->interlace_type;
  p->channels = zrp_channels(p->color);
  p->bits = p->channels * p->depth;
  zrp_write_header(p);
  if (p->color == PNG_COLOR_TYPE_PALETTE) {
    png_error(png, "Valid palette required for paletted images");
  }
}

static inline void png_write_chunk(png_structp png, png_const_bytep name,
                                   png_const_bytep data, size_t size) {
  if (png) {
    zrp_write_chunk(&png->codec, zrp_be32(name), data, size);
  }
}

static inline void png_write_row(png_structp png, png_const_bytep row) {
  if (png) {
    zrp_write_row(&png->codec, row);
  }
}

static inline void png_write_end(png_structp png, png_infop info) {
  (void)info;
  if (png) {
    zrp_write_end(&png->codec);
  }
}
#endif
