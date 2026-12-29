#ifndef ZIRAN_C_JPEG_WRITE_H
#define ZIRAN_C_JPEG_WRITE_H
#include "../../../../../modules/raster/jpeg_write.h"
typedef struct jpeg_compress_struct *j_compress_ptr;

struct jpeg_destination_mgr {
  JOCTET *next_output_byte;
  size_t free_in_buffer;
  void (*init_destination)(j_compress_ptr);
  boolean (*empty_output_buffer)(j_compress_ptr);
  void (*term_destination)(j_compress_ptr);
};

typedef struct {
  int h_samp_factor, v_samp_factor;
} jpeg_component_info;

struct jpeg_compress_struct {
  struct jpeg_error_mgr *err;
  void *client_data;
  struct jpeg_destination_mgr *dest;
  JDIMENSION image_width, image_height, next_scanline;
  J_COLOR_SPACE in_color_space;
  int input_components;
  jpeg_component_info comp_info[3];
  int quality, phase;
  unsigned pending;
  unsigned char *rows;
  ZrJWriter writer;
};

static inline void jpeg_create_compress(j_compress_ptr c) {
  struct jpeg_error_mgr *e = c->err;
  void *data = c->client_data;
  memset(c, 0, sizeof(*c));
  c->err = e;
  c->client_data = data;
}

static inline void jpeg_destroy_compress(j_compress_ptr c) {
  free(c->rows);
  c->rows = NULL;
  c->phase = 0;
}

static inline void jpeg_set_defaults(j_compress_ptr c) {
  if (c->phase > 1) {
    __jpg_error(c);
  }
  c->quality = 75;
  for (int i = 0; i < 3; i++) {
    c->comp_info[i].h_samp_factor = i ? 1 : 2;
    c->comp_info[i].v_samp_factor = i ? 1 : 2;
  }
  c->phase = 1;
}

static inline void jpeg_set_quality(j_compress_ptr c, int quality, boolean baseline) {
  if (c->phase != 1 || (!baseline && quality < 50)) {
    __jpg_error(c);
  }
  c->quality = quality < 1 ? 1 : quality > 100 ? 100 : quality;
}

static inline void __jpg_put(void *ctx, int b) {
  j_compress_ptr c = ctx;
  struct jpeg_destination_mgr *d = c->dest;
  if (!d->free_in_buffer) {
    __jpg_error(c);
  }
  *d->next_output_byte++ = b;
  d->free_in_buffer--;
  if (!d->free_in_buffer && !d->empty_output_buffer(c)) {
    __jpg_error(c);
  }
}

static inline void jpeg_start_compress(j_compress_ptr c, boolean tables) {
  if (c->phase != 1 || !tables || !c->dest || !c->image_width || !c->image_height ||
      c->image_width > 65500 || c->image_height > 65500) {
    __jpg_error(c);
  }
  if (!((c->in_color_space == JCS_EXT_RGBA && c->input_components == 4) ||
        (c->in_color_space == JCS_RGB && c->input_components == 3))) {
    __jpg_error(c);
  }
  for (int i = 0; i < 3; i++) {
    if (c->comp_info[i].h_samp_factor != 1 || c->comp_info[i].v_samp_factor != 1) {
      __jpg_error(c);
    }
  }
  c->rows = malloc(8 * c->image_width * c->input_components);
  if (!c->rows) {
    __jpg_error(c);
  }
  memset(&c->writer, 0, sizeof(c->writer));
  c->writer.put = __jpg_put;
  c->writer.context = c;
  c->phase = 2;
  c->next_scanline = 0;
  c->dest->init_destination(c);
  zrj_jfif(&c->writer);
}

static inline void jpeg_write_m_header(j_compress_ptr c, int m, unsigned n) {
  if (c->phase != 2 || c->pending || n > 65533) {
    __jpg_error(c);
  }
  zrj_begin(&c->writer, m, n);
  c->pending = n;
}

static inline void jpeg_write_m_byte(j_compress_ptr c, int b) {
  if (!c->pending) {
    __jpg_error(c);
  }
  zrj_put(&c->writer, b);
  c->pending--;
}

static inline void jpeg_write_icc_profile(j_compress_ptr c, const JOCTET *p,
                                          unsigned n) {
  if (n > 65519U * 255) {
    __jpg_error(c);
  }
  unsigned count = (n + 65518) / 65519;
  for (unsigned i = 1; i <= count; i++) {
    unsigned size = n > 65519 ? 65519 : n;
    jpeg_write_m_header(c, 226, size + 14);
    for (int k = 0; k < 12; k++) {
      jpeg_write_m_byte(c, "ICC_PROFILE"[k]);
    }
    jpeg_write_m_byte(c, i);
    jpeg_write_m_byte(c, count);
    for (unsigned k = 0; k < size; k++) {
      jpeg_write_m_byte(c, p[k]);
    }
    p += size;
    n -= size;
  }
}

static inline JDIMENSION jpeg_write_scanlines(j_compress_ptr c, JSAMPARRAY rows,
                                              JDIMENSION n) {
  if (c->phase < 2 || c->pending) {
    __jpg_error(c);
  }
  if (c->next_scanline >= c->image_height) {
    __jpg_warn(c);
    return 0;
  }
  if (c->phase == 2) {
    zrj_headers(&c->writer, c->image_width, c->image_height, c->quality);
    c->phase = 3;
  }
  unsigned stride = c->image_width * c->input_components, i = 0;
  while (i < n && c->next_scanline < c->image_height) {
    unsigned line = c->next_scanline % 8;
    memcpy(c->rows + line * stride, rows[i], stride);
    i++;
    c->next_scanline++;
    if (line == 7 || c->next_scanline == c->image_height) {
      for (unsigned k = line + 1; k < 8; k++) {
        memcpy(c->rows + k * stride, c->rows + line * stride, stride);
      }
      zrj_encode_rows(&c->writer, c->rows, c->image_width, c->input_components);
    }
  }
  return i;
}

static inline void jpeg_finish_compress(j_compress_ptr c) {
  if (c->phase != 3 || c->next_scanline != c->image_height) {
    __jpg_error(c);
  }
  zrj_end(&c->writer);
  c->dest->term_destination(c);
  free(c->rows);
  c->rows = NULL;
  c->phase = 1;
}
#endif
