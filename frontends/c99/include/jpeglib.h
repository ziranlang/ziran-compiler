#ifndef ZIRAN_C_JPEGLIB_H
#define ZIRAN_C_JPEGLIB_H
#include "../../../../../modules/raster/jpeg.h"
#define TRUE 1
#define FALSE 0
#define JPEG_HEADER_OK 1
#define JPEG_APP0 224
#define JPEG_COM 254
typedef int boolean;
typedef unsigned JDIMENSION;
typedef unsigned char JSAMPLE;
typedef unsigned char JOCTET;
typedef JSAMPLE *JSAMPROW;
typedef JSAMPROW *JSAMPARRAY;

typedef enum {
  JCS_UNKNOWN,
  JCS_GRAYSCALE,
  JCS_RGB,
  JCS_YCbCr,
  JCS_CMYK,
  JCS_YCCK,
  JCS_EXT_RGBA = 12
} J_COLOR_SPACE;
struct jpeg_error_mgr;

struct jpeg_common_struct {
  struct jpeg_error_mgr *err;
  void *client_data;
};
typedef struct jpeg_common_struct *j_common_ptr;

struct jpeg_error_mgr {
  void (*error_exit)(j_common_ptr);
  void (*emit_message)(j_common_ptr, int);
  long num_warnings;
};

static inline void __jpg_exit(j_common_ptr c) {
  (void)c;
  exit(1);
}

static inline void __jpg_message(j_common_ptr c, int level) {
  if (level < 0) {
    c->err->num_warnings++;
  }
}

static inline struct jpeg_error_mgr *jpeg_std_error(struct jpeg_error_mgr *e) {
  e->error_exit = __jpg_exit;
  e->emit_message = __jpg_message;
  e->num_warnings = 0;
  return e;
}

static inline void __jpg_error(void *p) {
  j_common_ptr c = p;
  c->err->error_exit(c);
  abort();
}

static inline void __jpg_warn(void *p) {
  j_common_ptr c = p;
  c->err->emit_message(c, -1);
}
typedef struct jpeg_marker_struct *jpeg_saved_marker_ptr;

struct jpeg_marker_struct {
  jpeg_saved_marker_ptr next;
  unsigned char marker;
  unsigned original_length, data_length;
  JOCTET *data;
};

struct jpeg_decompress_struct {
  struct jpeg_error_mgr *err;
  void *client_data;
  JDIMENSION image_width, image_height, output_width, output_height, output_scanline;
  int output_components, num_components;
  J_COLOR_SPACE jpeg_color_space, out_color_space;
  boolean saw_Adobe_marker;
  jpeg_saved_marker_ptr marker_list;
  unsigned limits[17];
  int phase;
  ZrJReader reader;
};
typedef struct jpeg_decompress_struct *j_decompress_ptr;

static inline void jpeg_create_decompress(j_decompress_ptr c) {
  struct jpeg_error_mgr *e = c->err;
  void *data = c->client_data;
  memset(c, 0, sizeof(*c));
  c->err = e;
  c->client_data = data;
}

static inline void jpeg_destroy_decompress(j_decompress_ptr c) {
  while (c->marker_list) {
    jpeg_saved_marker_ptr m = c->marker_list;
    c->marker_list = m->next;
    free(m->data);
    free(m);
  }
  for (int i = 0; i < 4; i++) {
    free(c->reader.channel[i].plane);
    c->reader.channel[i].plane = NULL;
  }
  memset(&c->reader, 0, sizeof(c->reader));
  c->phase = 0;
}

static inline void jpeg_mem_src(j_decompress_ptr c, const unsigned char *p,
                                unsigned long size) {
  if (!p || !size || c->phase) {
    __jpg_error(c);
  }
  c->reader.p = p;
  c->reader.left = size;
}

static inline void jpeg_save_markers(j_decompress_ptr c, int m, unsigned limit) {
  if (m != 254 && (m < 224 || m > 239)) {
    __jpg_error(c);
  }
  c->limits[m == 254 ? 16 : m - 224] = limit;
}

static inline int jpeg_read_header(j_decompress_ptr c, boolean require_image) {
  ZrJReader *j = &c->reader;
  if (c->phase || zrj_marker(j) != 216) {
    __jpg_error(c);
  }
  jpeg_saved_marker_ptr *tail = &c->marker_list;
  for (;;) {
    int m = zrj_marker(j);
    if (m == 217 && !require_image && !j->n) {
      return 2;
    }
    if (m < 0 || j->left < 2) {
      __jpg_error(c);
    }
    int size = zrj_word(j->p);
    const unsigned char *p = j->p + 2;
    if (size < 2 || !zrj_take(j, size) || !zrj_segment(j, m, p, size - 2)) {
      __jpg_error(c);
    }
    if (m == 254 || (m >= 224 && m <= 239)) {
      unsigned limit = c->limits[m == 254 ? 16 : m - 224];
      if (limit) {
        jpeg_saved_marker_ptr node = calloc(1, sizeof(*node));
        if (!node) {
          __jpg_error(c);
        }
        *tail = node;
        tail = &node->next;
        node->marker = m;
        node->original_length = size - 2;
        node->data_length =
            limit < node->original_length ? limit : node->original_length;
        node->data = malloc(node->data_length + 1);
        if (!node->data) {
          __jpg_error(c);
        }
        memcpy(node->data, p, node->data_length);
      }
    }
    if (m == 218) {
      break;
    }
  }
  c->image_width = j->width;
  c->image_height = j->height;
  c->saw_Adobe_marker = j->adobe;
  c->num_components = j->n;
  int rgb = j->adobe ? !j->transform
                     : (j->channel[0].id == 82 && j->channel[1].id == 71 &&
                        j->channel[2].id == 66);
  c->jpeg_color_space = j->n == 1   ? JCS_GRAYSCALE
                        : j->n == 4 ? (j->transform ? JCS_YCCK : JCS_CMYK)
                                    : (rgb ? JCS_RGB : JCS_YCbCr);
  c->out_color_space = j->n == 1 ? JCS_GRAYSCALE : j->n == 4 ? JCS_CMYK : JCS_RGB;
  c->phase = 1;
  return JPEG_HEADER_OK;
}

static inline boolean jpeg_start_decompress(j_decompress_ptr c) {
  if (c->phase != 1) {
    __jpg_error(c);
  }
  int space = c->out_color_space;
  if (c->num_components == 4
          ? space != JCS_CMYK
          : space != JCS_EXT_RGBA && space != JCS_RGB &&
                !(space == JCS_GRAYSCALE && c->num_components == 1)) {
    __jpg_error(c);
  }
  c->output_components = space == JCS_GRAYSCALE ? 1 : space == JCS_RGB ? 3 : 4;
  c->output_width = c->image_width;
  c->output_height = c->image_height;
  c->output_scanline = 0;
  if (!zrj_prepare(&c->reader)) {
    __jpg_error(c);
  }
  c->phase = 2;
  return TRUE;
}

static inline boolean jpeg_read_icc_profile(j_decompress_ptr c, JOCTET **data,
                                            unsigned *size) {
  jpeg_saved_marker_ptr parts[256] = {0};
  unsigned count = 0, total = 0;
  *data = NULL;
  *size = 0;
  for (jpeg_saved_marker_ptr m = c->marker_list; m; m = m->next) {
    if (m->marker != 226 || m->data_length < 14 || memcmp(m->data, "ICC_PROFILE", 12)) {
      continue;
    }
    unsigned seq = m->data[12], n = m->data[13];
    if (!seq || seq > n || parts[seq] || (count && count != n)) {
      __jpg_warn(c);
      return FALSE;
    }
    count = n;
    parts[seq] = m;
    total += m->data_length - 14;
  }
  if (!count) {
    return FALSE;
  }
  for (unsigned i = 1; i <= count; i++) {
    if (!parts[i] || !total) {
      __jpg_warn(c);
      return FALSE;
    }
  }
  *data = malloc(total);
  if (!*data) {
    __jpg_error(c);
  }
  for (unsigned i = 1; i <= count; i++) {
    unsigned n = parts[i]->data_length - 14;
    memcpy(*data + *size, parts[i]->data + 14, n);
    *size += n;
  }
  return TRUE;
}

static inline JDIMENSION jpeg_read_scanlines(j_decompress_ptr c, JSAMPARRAY rows,
                                             JDIMENSION max_lines) {
  if (c->phase != 2) {
    __jpg_error(c);
  }
  if (c->output_scanline >= c->output_height) {
    __jpg_warn(c);
    return 0;
  }
  if (!max_lines) {
    return 0;
  }
  JDIMENSION n = 0;
  while (n < max_lines && c->output_scanline < c->output_height) {
    if (!zrj_decode_until(&c->reader, c->output_scanline)) {
      __jpg_warn(c);
      __jpg_error(c);
    }
    zrj_row(&c->reader, c->output_scanline, rows[n], c->output_components,
            c->jpeg_color_space == JCS_YCbCr || c->jpeg_color_space == JCS_YCCK);
    c->output_scanline++;
    n++;
  }
  return n;
}

static inline boolean jpeg_finish_decompress(j_decompress_ptr c) {
  if (c->phase != 2 || c->output_scanline != c->output_height) {
    __jpg_error(c);
  }
  if (zrj_marker(&c->reader) != 217) {
    __jpg_warn(c);
  }
  jpeg_destroy_decompress(c);
  return TRUE;
}

#include <__jpeg_write.h>
#endif
