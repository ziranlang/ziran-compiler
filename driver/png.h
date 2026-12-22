#ifndef ZIRAN_COMPILER_PNG_H
#define ZIRAN_COMPILER_PNG_H
#include "../core/source.h"

typedef struct {
  unsigned width, height;
  unsigned char *pixels; /* red, green, blue and opacity, from the top left */
} PngPicture;

/* Read a PNG file. Returns NULL, or what is wrong with the file. */
const char *png_read(Arena *, const unsigned char *bytes, size_t length, PngPicture *);
/* Average the picture down to WIDTH by HEIGHT pixels, neither larger than its own. */
unsigned char *png_shrink(Arena *, const PngPicture *, unsigned width, unsigned height);
#endif
