#ifndef ZIRAN_C_ZLIB_H
#define ZIRAN_C_ZLIB_H
#include <__zlib_codes.h>
/* Keep private codec names out of the including application. */
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define read32 __c_zip_read32
#define write32 __c_zip_write32
#define adler __c_zip_adler
#define Writer __c_zip_Writer
#define send_bits __c_zip_send_bits
#define reverse __c_zip_reverse
#define fixed_code __c_zip_fixed_code
#define match_code __c_zip_match_code
#define extension __c_zip_extension
#define sequence __c_zip_sequence
#define extend __c_zip_extend
#define un_lz4 __c_zip_un_lz4
#define Output __c_zip_Output
#define append __c_zip_append
#define gzip_members __c_zip_gzip_members
#define Inflate __c_zip_Inflate
#define Huffman __c_zip_Huffman
#define has_input __c_zip_has_input
#define bits __c_zip_bits
#define tree __c_zip_tree
#define symbol __c_zip_symbol
#define output __c_zip_output
#define codes __c_zip_codes
#define dynamic __c_zip_dynamic
#define inflate_stream __c_zip_inflate_stream
#define ZIRAN_ZIP_API static
#include "../../../../../modules/zip/codecs.c"
#include "../../../../../modules/zip/deflate.c"
#undef ZIRAN_ZIP_API
#undef read32
#undef write32
#undef adler
#undef Writer
#undef send_bits
#undef reverse
#undef fixed_code
#undef match_code
#undef extension
#undef sequence
#undef extend
#undef un_lz4
#undef Output
#undef append
#undef gzip_members
#undef Inflate
#undef Huffman
#undef has_input
#undef bits
#undef tree
#undef symbol
#undef output
#undef codes
#undef dynamic
#undef inflate_stream

typedef unsigned char Byte;
typedef Byte Bytef;
typedef unsigned int uInt;
typedef unsigned long uLong;
typedef uLong uLongf;
typedef size_t z_size_t;
typedef long z_off_t;
typedef int64_t z_off64_t;
typedef uint32_t z_crc_t;
#define Z_NULL 0
#define Z_OK 0
#define Z_STREAM_END 1
#define Z_NEED_DICT 2
#define Z_ERRNO (-1)
#define Z_STREAM_ERROR (-2)
#define Z_DATA_ERROR (-3)
#define Z_MEM_ERROR (-4)
#define Z_BUF_ERROR (-5)
#define Z_VERSION_ERROR (-6)
#define Z_DEFAULT_COMPRESSION (-1)
#define Z_NO_COMPRESSION 0
#define Z_BEST_SPEED 1
#define Z_BEST_COMPRESSION 9

static inline const char *zError(int status) {
  switch (status) {
  case Z_NEED_DICT:
    return "need dictionary";
  case Z_STREAM_END:
    return "stream end";
  case Z_ERRNO:
    return "file error";
  case Z_STREAM_ERROR:
    return "stream error";
  case Z_DATA_ERROR:
    return "data error";
  case Z_MEM_ERROR:
    return "insufficient memory";
  case Z_BUF_ERROR:
    return "buffer error";
  case Z_VERSION_ERROR:
    return "incompatible version";
  default:
    return "";
  }
}

static inline uLong adler32_combine64(uLong first, uLong second, z_off64_t n) {
  if (n < 0) {
    return UINT32_MAX;
  }
  unsigned a = (first & 65535) + 65520;
  unsigned b = ((first >> 16) & 65535) + ((second >> 16) & 65535);
  b += (a % 65521) * (unsigned)(n % 65521);
  return ((b % 65521) << 16) | ((a + (second & 65535)) % 65521);
}

static inline uLong adler32_combine(uLong x, uLong y, z_off_t n) {
  return adler32_combine64(x, y, n);
}

static inline uLong adler32_z(uLong sum, const Bytef *p, z_size_t n) {
  if (!p) {
    return 1;
  }
  return adler32_combine64(sum, __c_zip_adler(p, n), n);
}

static inline uLong adler32(uLong sum, const Bytef *p, uInt n) {
  return adler32_z(sum, p, n);
}

static inline uLong crc32_z(uLong sum, const Bytef *p, z_size_t n) {
  return p ? ziran_zip_crc32(sum, p, n) : 0;
}

static inline uLong crc32(uLong sum, const Bytef *p, uInt n) {
  return crc32_z(sum, p, n);
}

/* A tentative definition gives every translation unit the same table. */
z_crc_t __c_zip_table[256];

static inline const z_crc_t *get_crc_table(void) {
  z_crc_t *values = __c_zip_table;
  if (!values[1]) {
    for (unsigned i = 0; i < 256; i++) {
      Bytef c = i;
      values[i] = ~ziran_zip_crc32(UINT32_MAX, &c, 1);
    }
  }
  return values;
}

/* Apply a linear transformation represented by its 32 basis vectors. */
static inline uint32_t __c_crc_apply(const uint32_t *map, uint32_t value) {
  uint32_t result = 0;
  for (unsigned i = 0; value; i++, value >>= 1) {
    if (value & 1) {
      result ^= map[i];
    }
  }
  return result;
}

static inline uLong crc32_combine64(uLong first, uLong second, z_off64_t n) {
  uint32_t shift[32], next[32];
  const z_crc_t *table = get_crc_table();
  for (unsigned i = 0; i < 32; i++) {
    uint32_t bit = 1u << i;
    shift[i] = (bit >> 8) ^ table[bit & 255];
  }
  /* Square the one-byte transition to skip whole runs in logarithmic time. */
  uint32_t sum = first;
  while (n > 0) {
    if (n & 1) {
      sum = __c_crc_apply(shift, sum);
    }
    n >>= 1;
    if (!n) {
      break;
    }
    for (unsigned i = 0; i < 32; i++) {
      next[i] = __c_crc_apply(shift, shift[i]);
    }
    memcpy(shift, next, sizeof shift);
  }
  return sum ^ (uint32_t)second;
}

static inline uLong crc32_combine(uLong x, uLong y, z_off_t n) {
  return crc32_combine64(x, y, n);
}

static inline uLong compressBound(uLong n) {
  uLong bound = n + (n >> 12) + (n >> 14) + (n >> 25) + 13;
  return bound + (bound >> 7);
}

/* RFC 1951 stored blocks keep the bound valid even for incompressible literals.
 */
static inline size_t __c_z_store(Bytef *out, const Bytef *src, size_t size) {
  Bytef *p = out + 2;
  unsigned sum = __c_zip_adler(src, size);
  do {
    unsigned n = size > 65535 ? 65535 : size;
    *p++ = n == size;
    *p++ = n;
    *p++ = n >> 8;
    *p++ = 255 - (n & 255);
    *p++ = 255 - (n >> 8);
    if (n) {
      memcpy(p, src, n);
      src += n;
      p += n;
    }
    size -= n;
  } while (size);
  for (unsigned i = 0; i < 4; i++) {
    *p++ = sum >> (24 - i * 8);
  }
  return p - out;
}

static inline int compress2(Bytef *dest, uLongf *destLen, const Bytef *src, uLong size,
                            int level) {
  size_t capacity = *destLen, length = 0;
  *destLen = 0;
  if (level < -1 || level > 9 || !dest || (!src && size)) {
    return Z_STREAM_ERROR;
  }
  if (level == -1) {
    level = 6;
  }
  Bytef *packed = zc_compress(ZC_ZLIB, src, size, level, &length);
  if (!packed) {
    return Z_MEM_ERROR;
  }
  if (!level || length > size + 11 + 5 * (size / 65535)) {
    length = __c_z_store(packed, src, size);
  }
  packed[1] = level < 2 ? 1 : level < 6 ? 94 : level == 6 ? 156 : 218;
  *destLen = capacity < length ? capacity : length;
  memcpy(dest, packed, *destLen);
  free(packed);
  return length > capacity ? Z_BUF_ERROR : Z_OK;
}

static inline int compress(Bytef *dest, uLongf *destLen, const Bytef *src, uLong n) {
  return compress2(dest, destLen, src, n, Z_DEFAULT_COMPRESSION);
}

typedef struct {
  Bytef *dest;
  size_t size, cap, skip;
} __c_zout;

static int __c_zchunk(void *state, const Bytef *data, size_t n) {
  __c_zout *out = state;
  data += out->skip;
  n -= out->skip;
  out->skip = 0;
  size_t left = out->cap - out->size;
  if (left && n) {
    memcpy(out->dest + out->size, data, n > left ? left : n);
  }
  out->size += n > left ? left : n;
  return n <= left;
}

static inline int uncompress2(Bytef *dest, uLongf *destLen, const Bytef *src,
                              uLong *srcLen) {
  size_t cap = *destLen, len = *srcLen;
  *destLen = 0;
  *srcLen = 0;
  if ((!dest && cap) || (!src && len)) {
    return Z_STREAM_ERROR;
  }
  *srcLen = len < 2 ? len : 2;
  if (len < 2 || (src[0] & 15) != 8 || src[0] > 120 || ((src[0] << 8) + src[1]) % 31) {
    return Z_DATA_ERROR;
  }
  if (src[1] & 32) {
    *srcLen = len < 6 ? len : 6;
    return Z_DATA_ERROR;
  }
  __c_zip_Inflate stream = {
      .input = src + 2, .length = len - 2, .expected = SIZE_MAX, .chunk = __c_zchunk};
  /* End a chunk on the first byte that exceeds capacity. The decoder can
   * still consume the final end code on an exact fit. */
  stream.used = sizeof stream.__c_zip_output - 1 - cap % sizeof stream.__c_zip_output;
  __c_zout out = {dest, 0, cap, stream.used};
  stream.state = &out;
  size_t consumed = 0;
  int status = __c_zip_inflate_stream(&stream, &consumed);
  if (!status && stream.used) {
    __c_zchunk(&out, stream.__c_zip_output, stream.used);
  }
  *destLen = out.size;
  *srcLen = stream.offset + 2;
  if (status < 0) {
    return cap ? Z_BUF_ERROR : Z_DATA_ERROR;
  }
  if (!status) {
    return Z_DATA_ERROR;
  }
  size_t offset = consumed + 2;
  if (len - offset < 4) {
    *srcLen = len;
    return Z_DATA_ERROR;
  }
  *srcLen = offset + 4;
  unsigned sum = 0;
  for (unsigned i = 0; i < 4; i++) {
    sum = (sum << 8) | src[offset + i];
  }
  return sum == __c_zip_adler(dest, out.size) ? Z_OK : Z_DATA_ERROR;
}

static inline int uncompress(Bytef *dest, uLongf *destLen, const Bytef *src,
                             uLong len) {
  return uncompress2(dest, destLen, src, &len);
}

#include <__zstream.h>
#include <__inflate_back.h>
#include <__gzfile.h>
#include <__zdeflate.h>
#include <__zinflate.h>
#endif
