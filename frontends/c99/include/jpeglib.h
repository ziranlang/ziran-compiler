#ifndef ZIRAN_C_JPEGLIB_H
#define ZIRAN_C_JPEGLIB_H
#include "../../../../../modules/raster/jpeg.h"
#define TRUE 1
#define FALSE 0
#define JPEG_HEADER_OK 1
#define JPEG_HEADER_TABLES_ONLY 2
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
  int msg_code; /* what happened, with the numbers of libjpeg's jerror.h */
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
  e->msg_code = 0;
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

static inline void __jpg_report(void *p, int code) {
  ((j_common_ptr)p)->err->msg_code = code;
  if (code < ZRJ_WARNING) {
    __jpg_error(p);
  }
  __jpg_warn(p);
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
  boolean saw_JFIF_marker, saw_Adobe_marker;
  jpeg_saved_marker_ptr marker_list;
  int phase; /* 0 before the header, 1 after it, 2 while decoding */
  ZrJReader reader;
};
typedef struct jpeg_decompress_struct *j_decompress_ptr;

static inline unsigned char *__jpg_save(void *p, int marker, unsigned size,
                                        unsigned kept) {
  j_decompress_ptr c = p;
  jpeg_saved_marker_ptr node = calloc(1, sizeof(*node)), *tail = &c->marker_list;
  if (!node) {
    __jpg_report(c, ZRJ_MEMORY);
  }
  while (*tail) {
    tail = &(*tail)->next;
  }
  *tail = node;
  node->marker = marker;
  node->data = calloc(1, (size_t)kept + 1);
  if (!node->data) {
    __jpg_report(c, ZRJ_MEMORY);
  }
  node->original_length = size;
  node->data_length = kept;
  return node->data;
}

static inline void jpeg_create_decompress(j_decompress_ptr c) {
  struct jpeg_error_mgr *e = c->err;
  void *data = c->client_data;
  memset(c, 0, sizeof(*c));
  c->err = e;
  c->client_data = data;
  c->reader.report = __jpg_report;
  c->reader.save = __jpg_save;
  c->reader.context = c;
}

/* End this image. The source stays at its end for a next one. */
static inline void jpeg_abort_decompress(j_decompress_ptr c) {
  while (c->marker_list) {
    jpeg_saved_marker_ptr m = c->marker_list;
    c->marker_list = m->next;
    free(m->data);
    free(m);
  }
  zrj_release(&c->reader);
  c->phase = 0;
}

static inline void jpeg_destroy_decompress(j_decompress_ptr c) {
  jpeg_abort_decompress(c);
  memset(&c->reader, 0, sizeof(c->reader));
}

static inline void jpeg_mem_src(j_decompress_ptr c, const unsigned char *p,
                                unsigned long size) {
  if (!p || !size) {
    __jpg_report(c, ZRJ_NO_DATA);
  }
  c->reader.p = p;
  c->reader.left = size;
}

static inline void jpeg_save_markers(j_decompress_ptr c, int m, unsigned limit) {
  if (m != 254 && (m < 224 || m > 239)) {
    __jpg_report(c, ZRJ_MARKER);
  }
  /* JFIF and Adobe segments are read from the saved bytes. */
  unsigned least = m == 224 ? 14 : m == 238 ? 12 : 0;
  c->reader.limits[m == 254 ? 16 : m - 224] = limit && limit < least ? least : limit;
}

/* Guess the colors from JFIF, Adobe's marker or the component names. */
static inline void __jpg_colors(j_decompress_ptr c) {
  ZrJReader *j = &c->reader;
  int kind = j->adobe ? j->transform : -1;
  c->jpeg_color_space = c->out_color_space = JCS_UNKNOWN;
  if (j->n == 1) {
    c->jpeg_color_space = c->out_color_space = JCS_GRAYSCALE;
  } else if (j->n == 3) {
    int rgb =
        j->channel[0].id == 82 && j->channel[1].id == 71 && j->channel[2].id == 66;
    if (!j->jfif && kind > 1) {
      __jpg_report(c, ZRJ_ADOBE);
    }
    c->jpeg_color_space =
        !j->jfif && (kind == 0 || (kind < 0 && rgb)) ? JCS_RGB : JCS_YCbCr;
    c->out_color_space = JCS_RGB;
  } else if (j->n == 4) {
    if (kind > 0 && kind != 2) {
      __jpg_report(c, ZRJ_ADOBE);
    }
    c->jpeg_color_space = kind > 0 ? JCS_YCCK : JCS_CMYK;
    c->out_color_space = JCS_CMYK;
  }
}

static inline int jpeg_read_header(j_decompress_ptr c, boolean require_image) {
  ZrJReader *j = &c->reader;
  if (c->phase || !j->p) {
    __jpg_report(c, ZRJ_STATE);
  }
  c->err->num_warnings = 0;
  if (!zrj_header(j)) {
    if (require_image) {
      __jpg_report(c, ZRJ_NO_IMAGE);
    }
    jpeg_abort_decompress(c);
    return JPEG_HEADER_TABLES_ONLY;
  }
  c->image_width = j->width;
  c->image_height = j->height;
  c->saw_JFIF_marker = j->jfif;
  c->saw_Adobe_marker = j->adobe;
  c->num_components = j->n;
  __jpg_colors(c);
  c->phase = 1;
  return JPEG_HEADER_OK;
}

static inline boolean jpeg_start_decompress(j_decompress_ptr c) {
  if (c->phase != 1) {
    __jpg_report(c, ZRJ_STATE);
  }
  int from = c->jpeg_color_space, space = c->out_color_space;
  if (from == JCS_UNKNOWN || from == JCS_CMYK || from == JCS_YCCK
          ? space != (from == JCS_UNKNOWN ? JCS_UNKNOWN : JCS_CMYK)
          : space != JCS_EXT_RGBA && space != JCS_RGB &&
                !(space == JCS_GRAYSCALE && from == JCS_GRAYSCALE)) {
    __jpg_report(c, ZRJ_COLORS);
  }
  c->output_components = space == JCS_GRAYSCALE ? 1
                         : space == JCS_RGB     ? 3
                         : space == JCS_UNKNOWN ? c->num_components
                                                : 4;
  c->output_width = c->image_width;
  c->output_height = c->image_height;
  c->output_scanline = 0;
  zrj_prepare(&c->reader);
  c->phase = 2;
  return TRUE;
}

static inline boolean jpeg_read_icc_profile(j_decompress_ptr c, JOCTET **data,
                                            unsigned *size) {
  jpeg_saved_marker_ptr parts[256] = {0};
  unsigned count = 0, total = 0;
  if (!c->phase) {
    __jpg_report(c, ZRJ_STATE);
  }
  *data = NULL;
  *size = 0;
  for (jpeg_saved_marker_ptr m = c->marker_list; m; m = m->next) {
    if (m->marker != 226 || m->data_length < 14 || memcmp(m->data, "ICC_PROFILE", 12)) {
      continue;
    }
    unsigned seq = m->data[12], n = m->data[13];
    if (!seq || seq > n || parts[seq] || (count && count != n)) {
      __jpg_report(c, ZRJ_PROFILE);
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
      __jpg_report(c, ZRJ_PROFILE);
      return FALSE;
    }
  }
  *data = malloc(total);
  if (!*data) {
    __jpg_report(c, ZRJ_MEMORY);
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
    __jpg_report(c, ZRJ_STATE);
  }
  if (c->output_scanline >= c->output_height) {
    __jpg_report(c, ZRJ_NO_LINES_LEFT);
    return 0;
  }
  JDIMENSION n = 0;
  while (n < max_lines && c->output_scanline < c->output_height) {
    zrj_decode_until(&c->reader, c->output_scanline);
    zrj_row(&c->reader, c->output_scanline, rows[n], c->output_components,
            c->jpeg_color_space == JCS_YCbCr || c->jpeg_color_space == JCS_YCCK);
    c->output_scanline++;
    n++;
  }
  return n;
}

static inline boolean jpeg_finish_decompress(j_decompress_ptr c) {
  if (c->phase != 2) {
    __jpg_report(c, ZRJ_STATE);
  }
  if (c->output_scanline < c->output_height) {
    __jpg_report(c, ZRJ_LINES_LEFT);
  }
  zrj_finish(&c->reader);
  jpeg_abort_decompress(c);
  return TRUE;
}

#include <__jpeg_write.h>
#endif
