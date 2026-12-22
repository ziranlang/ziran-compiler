/* PNG files for the icons of programs. */
#include "png.h"
#include <string.h>

enum { LARGEST = 4096, LENGTH_CODES = 288, DISTANCE_CODES = 30 };

/* RFC 1951. A read past the end sets FAILED and yields zeros. */
typedef struct {
  const unsigned char *in;
  size_t length, position;
  uint32_t buffer;
  unsigned held;
  unsigned char *out;
  size_t size, written;
  int failed;
} Inflate;

typedef struct {
  uint16_t count[16], symbol[LENGTH_CODES];
} Huffman;

static unsigned bits(Inflate *s, unsigned need) {
  while (s->held < need) {
    if (s->position == s->length) {
      s->failed = 1;
      return 0;
    }
    s->buffer |= (uint32_t)s->in[s->position++] << s->held;
    s->held += 8;
  }
  unsigned value = s->buffer & ((1u << need) - 1);
  s->buffer >>= need;
  s->held -= need;
  return value;
}

static void codes(Inflate *s, Huffman *h, const unsigned char *lengths,
                  unsigned count) {
  uint16_t offsets[16] = {0};
  memset(h, 0, sizeof *h);
  for (unsigned i = 0; i < count; i++) {
    h->count[lengths[i]]++;
  }
  h->count[0] = 0;
  int left = 1;
  for (unsigned i = 1; i < 16; i++) {
    left = left * 2 - h->count[i];
    if (left < 0) {
      s->failed = 1;
      return;
    }
    offsets[i] = offsets[i - 1] + h->count[i - 1];
  }
  for (unsigned i = 0; i < count; i++) {
    if (lengths[i]) {
      h->symbol[offsets[lengths[i]]++] = (uint16_t)i;
    }
  }
}

static unsigned symbol(Inflate *s, const Huffman *h) {
  int code = 0, first = 0, index = 0;
  for (unsigned i = 1; i < 16; i++) {
    code |= (int)bits(s, 1);
    int count = h->count[i];
    if (code - first < count) {
      return h->symbol[index + code - first];
    }
    index += count;
    first = (first + count) * 2;
    code *= 2;
  }
  s->failed = 1;
  return 0;
}

static void put(Inflate *s, unsigned char byte) {
  if (s->written == s->size) {
    s->failed = 1;
  } else {
    s->out[s->written++] = byte;
  }
}

static void stored(Inflate *s) {
  s->buffer = s->held = 0;
  unsigned length = bits(s, 16), inverse = bits(s, 16);
  if ((length ^ inverse) != 0xffff) {
    s->failed = 1;
  }
  while (length-- && !s->failed) {
    put(s, (unsigned char)bits(s, 8));
  }
}

static void compressed(Inflate *s, const Huffman *literal, const Huffman *distance) {
  static const uint16_t bases[] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                   15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                   67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const unsigned char extra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const uint16_t back_bases[] = {
      1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
      33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
      1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  while (!s->failed) {
    unsigned code = symbol(s, literal);
    if (code < 256) {
      put(s, (unsigned char)code);
      continue;
    }
    if (code == 256) {
      return;
    }
    code -= 257;
    if (code >= sizeof bases / sizeof *bases) {
      break;
    }
    unsigned length = bases[code] + bits(s, extra[code]);
    code = symbol(s, distance);
    if (code >= DISTANCE_CODES) {
      break;
    }
    size_t back = back_bases[code] + bits(s, code < 4 ? 0 : code / 2 - 1);
    if (back > s->written) {
      break;
    }
    while (length-- && !s->failed) {
      put(s, s->out[s->written - back]);
    }
  }
  s->failed = 1;
}

static void block(Inflate *s, unsigned type) {
  Huffman literal, distance;
  unsigned char lengths[LENGTH_CODES + 32] = {0};
  if (type == 1) {
    memset(lengths, 8, 144);
    memset(lengths + 144, 9, 112);
    memset(lengths + 256, 7, 24);
    memset(lengths + 280, 8, 8);
    codes(s, &literal, lengths, LENGTH_CODES);
    memset(lengths, 5, DISTANCE_CODES);
    codes(s, &distance, lengths, DISTANCE_CODES);
  } else {
    static const unsigned char order[] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                          11, 4,  12, 3, 13, 2, 14, 1, 15};
    unsigned literals = bits(s, 5) + 257, distances = bits(s, 5) + 1,
             count = bits(s, 4) + 4, i = 0;
    for (; i < count; i++) {
      lengths[order[i]] = (unsigned char)bits(s, 3);
    }
    codes(s, &literal, lengths, 19);
    for (i = 0; i < literals + distances && !s->failed;) {
      unsigned code = symbol(s, &literal), repeat = 1;
      unsigned char length = (unsigned char)code;
      if (code >= 16) {
        length = code == 16 && i ? lengths[i - 1] : 0;
        s->failed |= code == 16 && !i;
        repeat = code == 16   ? bits(s, 2) + 3
                 : code == 17 ? bits(s, 3) + 3
                              : bits(s, 7) + 11;
      }
      if (repeat > literals + distances - i) {
        s->failed = 1;
        return;
      }
      memset(lengths + i, length, repeat);
      i += repeat;
    }
    if (s->failed || literals > LENGTH_CODES - 2) {
      s->failed = 1;
      return;
    }
    codes(s, &literal, lengths, literals);
    codes(s, &distance, lengths + literals, distances);
  }
  compressed(s, &literal, &distance);
}

/* A zlib stream that must fill OUT exactly. */
static int inflate(const unsigned char *in, size_t length, unsigned char *out,
                   size_t size) {
  if (length < 2 || (in[0] & 15) != 8 || (in[0] << 8 | in[1]) % 31 || in[1] & 32) {
    return 0;
  }
  Inflate s = {.in = in, .length = length, .position = 2, .out = out, .size = size};
  for (unsigned last = 0; !last && !s.failed;) {
    last = bits(&s, 1);
    unsigned type = bits(&s, 2);
    if (type == 0) {
      stored(&s);
    } else if (type < 3) {
      block(&s, type);
    } else {
      s.failed = 1;
    }
  }
  return !s.failed && s.written == size;
}

static uint32_t big(const unsigned char *bytes) {
  return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 |
         bytes[3];
}

/* Undo the prediction of one row from the byte to the left and the row above. */
static int unfilter(unsigned char *row, const unsigned char *above, size_t length,
                    size_t step, unsigned filter) {
  if (filter > 4) {
    return 0;
  }
  for (size_t i = 0; i < length; i++) {
    int a = i < step ? 0 : row[i - step], b = above ? above[i] : 0,
        c = above && i >= step ? above[i - step] : 0, add = 0;
    if (filter == 1) {
      add = a;
    } else if (filter == 2) {
      add = b;
    } else if (filter == 3) {
      add = (a + b) / 2;
    } else if (filter == 4) {
      int p = a + b - c, pa = p < a ? a - p : p - a, pb = p < b ? b - p : p - b,
          pc = p < c ? c - p : p - c;
      add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
    }
    row[i] = (unsigned char)(row[i] + add);
  }
  return 1;
}

/* The sample at INDEX of a row, as it is stored. */
static unsigned sample(const unsigned char *row, size_t index, unsigned depth) {
  if (depth == 16) {
    return (unsigned)row[index * 2] << 8 | row[index * 2 + 1];
  }
  size_t bit = index * depth;
  return row[bit / 8] >> (8 - depth - bit % 8) & ((1u << depth) - 1);
}

typedef struct {
  unsigned depth, type, channels;
  const unsigned char *palette, *clear;
  size_t colors, clear_length;
} Format;

static int pixel(const Format *f, const unsigned char *row, unsigned x,
                 unsigned char out[4]) {
  unsigned value[4], top = (1u << f->depth) - 1;
  for (unsigned i = 0; i < f->channels; i++) {
    value[i] = sample(row, (size_t)x * f->channels + i, f->depth);
  }
  if (f->type == 3) {
    if (value[0] >= f->colors) {
      return 0;
    }
    memcpy(out, f->palette + 3 * value[0], 3);
    out[3] = value[0] < f->clear_length ? f->clear[value[0]] : 255;
    return 1;
  }
  unsigned colors = f->type & 2 ? 3 : 1, clear = f->clear_length == 2 * colors;
  for (unsigned i = 0; i < 3; i++) {
    unsigned from = colors == 3 ? i : 0;
    out[i] = (unsigned char)((value[from] * 255 + top / 2) / top);
    clear = clear &&
            value[from] == ((unsigned)f->clear[2 * from] << 8 | f->clear[2 * from + 1]);
  }
  out[3] = f->type & 4 ? (unsigned char)((value[colors] * 255 + top / 2) / top)
           : clear     ? 0
                       : 255;
  return 1;
}

const char *png_read(Arena *arena, const unsigned char *bytes, size_t length,
                     PngPicture *picture) {
  static const char damaged[] = "is damaged";
  if (length < 33 || memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) ||
      memcmp(bytes + 8, "\0\0\0\rIHDR", 8)) {
    return "is not a PNG file";
  }
  unsigned width = big(bytes + 16), height = big(bytes + 20);
  Format f = {.depth = bytes[24], .type = bytes[25]};
  static const unsigned char channels[] = {1, 0, 3, 1, 2, 0, 4};
  f.channels = f.type < sizeof channels ? channels[f.type] : 0;
  if (!width || !height || !f.channels || bytes[26] || bytes[27] || bytes[28] > 1 ||
      !(f.depth == 8 || (f.depth == 16 && f.type != 3) ||
        ((f.depth == 1 || f.depth == 2 || f.depth == 4) && f.channels == 1))) {
    return damaged;
  }
  if (width > LARGEST || height > LARGEST) {
    return "is larger than 4096 by 4096 pixels";
  }
  if (bytes[28]) {
    return "is interlaced; save it without interlacing";
  }
  unsigned char *data = (unsigned char *)source_alloc(arena, length);
  size_t used = 0;
  for (size_t at = 33;;) {
    if (length - at < 12 || big(bytes + at) > length - at - 12) {
      return damaged;
    }
    size_t size = big(bytes + at);
    const unsigned char *name = bytes + at + 4, *content = name + 4;
    if (!memcmp(name, "IEND", 4)) {
      break;
    }
    if (!memcmp(name, "IDAT", 4)) {
      memcpy(data + used, content, size);
      used += size;
    } else if (!memcmp(name, "PLTE", 4)) {
      f.palette = content;
      f.colors = size / 3;
    } else if (!memcmp(name, "tRNS", 4)) {
      f.clear = content;
      f.clear_length = size;
    }
    at += 12 + size;
  }
  size_t row = ((size_t)width * f.channels * f.depth + 7) / 8,
         step = f.channels * f.depth < 8 ? 1 : f.channels * f.depth / 8;
  unsigned char *rows = (unsigned char *)source_alloc(arena, (row + 1) * height);
  if (!inflate(data, used, rows, (row + 1) * height)) {
    return damaged;
  }
  *picture = (PngPicture){
      width, height, (unsigned char *)source_alloc(arena, (size_t)width * height * 4)};
  for (unsigned y = 0; y < height; y++) {
    unsigned char *current = rows + (row + 1) * y;
    if (!unfilter(current + 1, y ? current - row : NULL, row, step, *current)) {
      return damaged;
    }
    for (unsigned x = 0; x < width; x++) {
      if (!pixel(&f, current + 1, x, picture->pixels + ((size_t)y * width + x) * 4)) {
        return damaged;
      }
    }
  }
  return NULL;
}

unsigned char *png_shrink(Arena *arena, const PngPicture *from, unsigned width,
                          unsigned height) {
  unsigned char *out = (unsigned char *)source_alloc(arena, (size_t)width * height * 4),
                *next = out;
  /* A new pixel covers from->width / width old ones, and a part of those at its
     edges. In steps of 1 / width of an old pixel all of that is whole numbers. */
  for (unsigned y = 0; y < height; y++) {
    unsigned top = y * from->height, bottom = top + from->height;
    for (unsigned x = 0; x < width; x++, next += 4) {
      unsigned left = x * from->width, right = left + from->width;
      uint64_t sums[4] = {0}, whole = (uint64_t)from->width * from->height;
      for (unsigned v = top / height; v * height < bottom; v++) {
        unsigned start = v * height < top ? top : v * height,
                 end = (v + 1) * height > bottom ? bottom : (v + 1) * height;
        for (unsigned u = left / width; u * width < right; u++) {
          unsigned first = u * width < left ? left : u * width,
                   last = (u + 1) * width > right ? right : (u + 1) * width;
          const unsigned char *old = from->pixels + ((size_t)v * from->width + u) * 4;
          uint64_t weight = (uint64_t)(end - start) * (last - first) * old[3];
          sums[3] += weight;
          for (int i = 0; i < 3; i++) {
            sums[i] += weight * old[i];
          }
        }
      }
      for (int i = 0; i < 3; i++) {
        next[i] = sums[3] ? (unsigned char)((sums[i] + sums[3] / 2) / sums[3]) : 0;
      }
      next[3] = (unsigned char)((sums[3] + whole / 2) / whole);
    }
  }
  return out;
}
