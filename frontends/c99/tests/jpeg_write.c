#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include <jpeglib.h>

typedef struct {
  struct jpeg_destination_mgr dest;
  struct jpeg_error_mgr err;
  jmp_buf env;
  JOCTET buf[29];
} Sink;

static void fail(j_common_ptr c) {
  Sink *s = c->client_data;
  longjmp(s->env, 1);
}

static void start(j_compress_ptr c) {
  Sink *s = c->client_data;
  c->dest->next_output_byte = s->buf;
  c->dest->free_in_buffer = sizeof(s->buf);
}

static void flush(j_compress_ptr c) {
  Sink *s = c->client_data;
  fwrite(s->buf, 1, sizeof(s->buf) - c->dest->free_in_buffer, stdout);
}

static boolean full(j_compress_ptr c) {
  c->dest->free_in_buffer = 0;
  flush(c);
  start(c);
  return TRUE;
}

static int encode(j_compress_ptr c, Sink *s) {
  c->client_data = s;
  c->err = jpeg_std_error(&s->err);
  c->err->error_exit = fail;
  if (setjmp(s->env)) {
    return 1;
  }
  jpeg_create_compress(c);
  c->dest = &s->dest;
  s->dest.init_destination = start;
  s->dest.empty_output_buffer = full;
  s->dest.term_destination = flush;
  c->image_width = 17;
  c->image_height = 13;
  c->in_color_space = JCS_EXT_RGBA;
  c->input_components = 4;
  jpeg_set_defaults(c);
  jpeg_set_quality(c, 85, TRUE);
  c->comp_info[0].h_samp_factor = c->comp_info[0].v_samp_factor = 1;
  jpeg_start_compress(c, TRUE);
  jpeg_write_m_header(c, JPEG_APP0 + 1, 9);
  for (int k = 0; k < 9; k++) {
    jpeg_write_m_byte(c, "Exif\0\0abc"[k]);
  }
  jpeg_write_icc_profile(c, (const JOCTET *)"abcdef", 6);
  while (c->next_scanline < c->image_height) {
    unsigned char data[68];
    JSAMPROW row = data;
    for (int x = 0; x < 68; x++) {
      data[x] = (x * 97 + c->next_scanline * 51) % 256;
    }
    if (jpeg_write_scanlines(c, &row, 1) != 1) {
      return 2;
    }
  }
  jpeg_finish_compress(c);
  return 0;
}

int main(void) {
  struct jpeg_compress_struct c = {0};
  Sink s;
  int rc = encode(&c, &s);
  jpeg_destroy_compress(&c);
  return rc;
}
