#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <jpeglib.h>

static void fail(j_common_ptr c) {
  longjmp(*(jmp_buf *)c->client_data, 1);
}

static void message(j_common_ptr c, int level) {
  if (level < 0) {
    longjmp(*(jmp_buf *)c->client_data, 2);
  }
}

static int decode(j_decompress_ptr c, unsigned char *p, unsigned long n) {
  jmp_buf env;
  c->client_data = &env;
  c->err->error_exit = fail;
  c->err->emit_message = message;
  switch (setjmp(env)) {
  case 1:
    return 1;
  case 2:
    return 2;
  }
  jpeg_create_decompress(c);
  jpeg_mem_src(c, p, n);
  jpeg_save_markers(c, JPEG_APP0 + 1, 7);
  jpeg_save_markers(c, JPEG_APP0 + 2, 65535);
  jpeg_read_header(c, TRUE);
  c->out_color_space = c->num_components == 4 ? JCS_CMYK : JCS_EXT_RGBA;
  jpeg_start_decompress(c);
  jpeg_saved_marker_ptr m = c->marker_list;
  if (!m || m->original_length != 9 || m->data_length != 7 ||
      memcmp(m->data, "Exif\0\0a", 7)) {
    return 3;
  }
  unsigned char *icc = NULL;
  unsigned len = 0;
  if (!jpeg_read_icc_profile(c, &icc, &len) || len != 6 || memcmp(icc, "abcdef", 6)) {
    return 4;
  }
  free(icc);
  unsigned char data[4096];
  if (c->output_width > 32 || c->output_height > 32) {
    return 6;
  }
  while (c->output_scanline < c->output_height) {
    JSAMPROW row = data + 4 * c->output_scanline * c->output_width;
    if (jpeg_read_scanlines(c, &row, 1) != 1) {
      return 5;
    }
  }
  jpeg_finish_decompress(c);
  for (unsigned y = 0; y < c->output_height; y++) {
    fwrite(data + 4 * y * c->output_width, 4, c->output_width, stdout);
  }
  return 0;
}

int main(void) {
  unsigned char data[8192];
  struct jpeg_decompress_struct c = {0};
  struct jpeg_error_mgr err;
  c.err = jpeg_std_error(&err);
  size_t n = fread(data, 1, sizeof(data), stdin);
  int rc = decode(&c, data, n);
  jpeg_destroy_decompress(&c);
  printf("status %d\n", rc);
  return 0;
}
