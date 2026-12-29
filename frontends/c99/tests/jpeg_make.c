/* Write JPEG files made by the host's libjpeg, each after its size in four
   bytes: single_scan, several_scans or progressive files. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jpeglib.h>

static unsigned seed = 1;

static void quiet(j_common_ptr c) {
  (void)c;
}

static int pick(int n) {
  seed = seed * 1103515245u + 12345;
  return (int)((seed >> 16 & 32767) % n);
}

static void add(jpeg_scan_info *s, int *n, int channels, int first, int last, int high,
                int low) {
  int alone = channels < 0;
  s[*n].comps_in_scan = alone ? 1 : channels;
  for (int i = 0; i < 4; i++) {
    s[*n].component_index[i] = alone ? -channels - 1 : i;
  }
  s[*n].Ss = first;
  s[*n].Se = last;
  s[*n].Ah = high;
  s[*n].Al = low;
  ++*n;
}

/* A complete progressive order with random bands and bit depths. */
static int progression(jpeg_scan_info *s, int n) {
  int count = 0, low = pick(3), together = n == 1 || pick(2);
  for (int i = 0; i < (together ? 1 : n); i++) {
    add(s, &count, together ? n : -1 - i, 0, 0, 0, low);
  }
  for (int i = 0; i < n; i++) {
    int bits = pick(3), split = 1 + pick(62);
    add(s, &count, -1 - i, 1, split, 0, bits);
    add(s, &count, -1 - i, split + 1, 63, 0, bits);
    while (bits--) {
      add(s, &count, -1 - i, 1, 63, bits + 1, bits);
    }
  }
  while (low--) {
    add(s, &count, n, 0, 0, low + 1, low);
  }
  return count;
}

int main(int argc, char **argv) {
  static const char shapes[][8] = {"111111", "221111", "211111", "121111", "411111",
                                   "222111", "212111", "112211", "441111", "242212"};
  if (argc != 3) {
    return 2;
  }
  for (int k = 0; k < atoi(argv[2]); k++) {
    struct jpeg_compress_struct c;
    struct jpeg_error_mgr err;
    jpeg_scan_info scans[64];
    unsigned char *out = NULL;
    unsigned long size = 0;
    c.err = jpeg_std_error(&err);
    err.output_message = quiet;
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, &out, &size);
    int kind = pick(8);
    c.input_components = kind == 0 ? 1 : kind == 1 ? 4 : 3;
    c.in_color_space = kind == 0 ? JCS_GRAYSCALE : kind == 1 ? JCS_CMYK : JCS_RGB;
    c.image_width = 1 + pick(k % 4 ? 40 : 130);
    c.image_height = 1 + pick(k % 4 ? 40 : 130);
    jpeg_set_defaults(&c);
    if (kind == 1 && pick(2)) {
      jpeg_set_colorspace(&c, JCS_YCCK);
    }
    if (kind == 2) {
      jpeg_set_colorspace(&c, JCS_RGB);
    }
    jpeg_set_quality(&c, 20 + pick(80), pick(2));
    const char *shape = shapes[pick(10)];
    int blocks = 0, n = 0;
    for (int i = 0; i < c.num_components; i++) {
      c.comp_info[i].h_samp_factor = shape[i % 3 * 2] - '0';
      c.comp_info[i].v_samp_factor = shape[i % 3 * 2 + 1] - '0';
      blocks += c.comp_info[i].h_samp_factor * c.comp_info[i].v_samp_factor;
    }
    for (int i = 0; i < c.num_components && blocks > 10; i += 3) {
      c.comp_info[i].h_samp_factor = c.comp_info[i].v_samp_factor = 1;
    }
    c.optimize_coding = pick(2);
    if (!pick(3)) {
      c.restart_interval = 1 + pick(9);
    }
    if (argv[1][0] == 'p') {
      n = progression(scans, c.num_components);
    } else if (argv[1][1] == 'e') {
      int pair = c.num_components > 2 && pick(2);
      if (pair) {
        add(scans, &n, 2, 0, 63, 0, 0);
      }
      for (int i = pair * 2; i < c.num_components; i++) {
        add(scans, &n, -1 - i, 0, 63, 0, 0);
      }
    }
    if (n) {
      c.scan_info = scans;
      c.num_scans = n;
    }
    jpeg_start_compress(&c, TRUE);
    unsigned char *row = malloc((size_t)c.image_width * c.input_components);
    int noise = 1 + pick(120), slope = pick(9);
    while (c.next_scanline < c.image_height) {
      for (unsigned x = 0; x < c.image_width * c.input_components; x++) {
        int part = x % c.input_components;
        row[x] =
            (unsigned char)((x * slope + c.next_scanline * part * 3) % 230 * 20 / 25 +
                            pick(noise) / 2);
      }
      jpeg_write_scanlines(&c, &row, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    unsigned char head[4] = {(unsigned char)(size >> 24), (unsigned char)(size >> 16),
                             (unsigned char)(size >> 8), (unsigned char)size};
    fwrite(head, 1, 4, stdout);
    fwrite(out, 1, size, stdout);
    free(row);
    free(out);
  }
  return 0;
}
