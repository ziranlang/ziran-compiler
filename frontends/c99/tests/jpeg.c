/* Decode the JPEG files on standard input, each after its size in four bytes,
   and print everything a program can see: messages, metadata and pixels. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <jpeglib.h>

typedef struct {
  jmp_buf env;
  int patient, code, line, times;
} State;

static void flush_messages(State *s) {
  if (s->times) {
    printf("message %d line %d times %d\n", s->code, s->line, s->times);
  }
  s->times = 0;
}

static void note(j_common_ptr c, int line) {
  State *s = c->client_data;
  if (s->times && (s->code != c->err->msg_code || s->line != line)) {
    flush_messages(s);
  }
  s->code = c->err->msg_code;
  s->line = line;
  s->times++;
}

static void fail(j_common_ptr c) {
  State *s = c->client_data;
  note(c, -1);
  flush_messages(s);
  longjmp(s->env, 1);
}

static void message(j_common_ptr c, int level) {
  State *s = c->client_data;
  if (level < 0) {
    note(c, (int)((j_decompress_ptr)c)->output_scanline);
    c->err->num_warnings++;
    if (!s->patient) {
      flush_messages(s);
      longjmp(s->env, 2);
    }
  }
}

static unsigned hash(unsigned h, const unsigned char *p, size_t n) {
  while (n--) {
    h = (h ^ *p++) * 16777619u;
  }
  return h;
}

static int decode(j_decompress_ptr c, unsigned char **row, unsigned char **icc,
                  const unsigned char *p, unsigned long n, int mode) {
  State *s = c->client_data;
  int stopped = setjmp(s->env);
  if (stopped) {
    return stopped;
  }
  jpeg_create_decompress(c);
  jpeg_mem_src(c, p, n);
  if (mode < 2) {
    jpeg_save_markers(c, JPEG_APP0 + 1, 7);
    jpeg_save_markers(c, JPEG_APP0 + 2, 65535);
    jpeg_save_markers(c, JPEG_COM, 65535);
  } else {
    jpeg_save_markers(c, JPEG_APP0, 3);
    jpeg_save_markers(c, JPEG_APP0 + 14, 3);
  }
  int found = jpeg_read_header(c, mode < 2);
  if (found != JPEG_HEADER_OK) {
    return 10 + found;
  }
  flush_messages(s);
  printf("image %u %u %d space %d %d seen %d %d\n", c->image_width, c->image_height,
         c->num_components, c->jpeg_color_space, c->out_color_space, c->saw_JFIF_marker,
         c->saw_Adobe_marker);
  for (jpeg_saved_marker_ptr m = c->marker_list; m; m = m->next) {
    printf("marker %d %u %u %u\n", m->marker, m->original_length, m->data_length,
           hash(1, m->data, m->data_length));
  }
  if ((unsigned long)c->image_width * c->image_height > 65536 * 4) {
    return 4;
  }
  if (c->out_color_space == JCS_RGB && mode < 2) {
    c->out_color_space = JCS_EXT_RGBA;
  }
  jpeg_start_decompress(c);
  unsigned size = 0;
  int profile = jpeg_read_icc_profile(c, icc, &size);
  flush_messages(s);
  if (profile) {
    printf("profile %u %u\n", size, hash(1, *icc, size));
  }
  *row = malloc((size_t)c->output_width * c->output_components);
  unsigned sum = 1;
  while (c->output_scanline < c->output_height) {
    if (jpeg_read_scanlines(c, row, 1) != 1) {
      return 5;
    }
    sum = hash(sum, *row, (size_t)c->output_width * c->output_components);
    if (c->output_scanline % 16 == 0 || c->output_scanline == c->output_height) {
      flush_messages(s);
      printf("pixels to %u %u\n", c->output_scanline, sum);
    }
  }
  if (mode == 2) {
    jpeg_read_scanlines(c, row, 1);
  }
  jpeg_finish_decompress(c);
  return 0;
}

int main(void) {
  unsigned char head[4];
  while (fread(head, 1, 4, stdin) == 4) {
    size_t n = (size_t)head[0] << 24 | head[1] << 16 | head[2] << 8 | head[3];
    unsigned char *data = malloc(n + 1);
    if (!data || fread(data, 1, n, stdin) != n) {
      return 1;
    }
    /* Stop at the first warning, go on after it, or keep other markers. */
    for (int mode = 0; mode < 3; mode++) {
      struct jpeg_decompress_struct c = {0};
      struct jpeg_error_mgr err;
      State state = {0};
      unsigned char *row = NULL, *icc = NULL;
      state.patient = mode;
      c.err = jpeg_std_error(&err);
      err.error_exit = fail;
      err.emit_message = message;
      c.client_data = &state;
      int status = decode(&c, &row, &icc, data, n, mode);
      jpeg_destroy_decompress(&c);
      flush_messages(&state);
      printf("status %d warnings %ld\n", status, err.num_warnings);
      free(row);
      free(icc);
    }
    free(data);
    printf("--\n");
  }
  return 0;
}
