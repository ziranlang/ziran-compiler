#ifndef ZIRAN_ICONV_H
#define ZIRAN_ICONV_H
#include "../../../../../modules/text/ziran_text.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum __c_encoding {
  __C_ASCII,
  __C_UTF8,
  __C_UTF16LE,
  __C_UTF16BE,
  __C_UTF32LE,
  __C_UTF32BE
};

enum __c_loss { __C_STRICT, __C_IGNORE, __C_TRANSLIT };

typedef struct __c_iconv {
  enum __c_encoding from, to;
  enum __c_loss loss;
} *iconv_t;

/* Bionic ignores case, interior punctuation and leading zeroes in numbers.
 * Only destination names accept the two case-sensitive suffixes. */
static inline int __c_encoding_name(const char *name, enum __c_encoding *out,
                                    enum __c_loss *loss) {
  char key[9];
  unsigned n = 0;
  int trailing = 0, digit = 0;
  while (*name && !(name[0] == '/' && name[1] == '/')) {
    unsigned c = zx_text_fold_ascii((unsigned char)*name++);
    if (c == '0' && !digit) {
      continue;
    }
    digit = c >= '0' && c <= '9';
    trailing = !digit && (c < 'a' || c > 'z');
    if (!trailing) {
      if (n == sizeof key - 1) {
        return 0;
      }
      key[n++] = (char)c;
    }
  }
  key[n] = 0;
  if (trailing) {
    return 0;
  }
  if (*name) {
    if (!loss) {
      return 0;
    }
    if (!strcmp(name, "//IGNORE")) {
      *loss = __C_IGNORE;
    } else if (!strcmp(name, "//TRANSLIT")) {
      *loss = __C_TRANSLIT;
    } else {
      return 0;
    }
  }
  if (!strcmp(key, "ascii") || !strcmp(key, "usascii")) {
    *out = __C_ASCII;
  } else if (!strcmp(key, "utf8")) {
    *out = __C_UTF8;
  } else if (!strcmp(key, "utf16le")) {
    *out = __C_UTF16LE;
  } else if (!strcmp(key, "utf16be")) {
    *out = __C_UTF16BE;
  } else if (!strcmp(key, "utf32le") || !strcmp(key, "wchart")) {
    *out = __C_UTF32LE;
  } else if (!strcmp(key, "utf32be")) {
    *out = __C_UTF32BE;
  } else {
    return 0;
  }
  return 1;
}

static inline iconv_t iconv_open(const char *to, const char *from) {
  iconv_t c = calloc(1, sizeof(struct __c_iconv));
  if (!c) {
    errno = ENOMEM;
    return (iconv_t)-1L;
  }
  if (!__c_encoding_name(from, &c->from, NULL) ||
      !__c_encoding_name(to, &c->to, &c->loss)) {
    free(c);
    errno = EINVAL;
    return (iconv_t)-1L;
  }
  return c;
}

static inline int iconv_close(iconv_t c) {
  if (c == (iconv_t)-1L) {
    errno = EBADF;
    return -1;
  }
  free(c);
  return 0;
}

/* Units can start at any byte, including an unaligned caller offset. */
static inline unsigned __c_iconv_word(const unsigned char *p, unsigned size, int big) {
  unsigned value = 0;
  for (unsigned i = 0; i < size; ++i) {
    value = (value << 8) | p[big ? i : size - i - 1];
  }
  return value;
}

static inline int __c_iconv_read(enum __c_encoding enc, const unsigned char *p,
                                 size_t left, unsigned *value, size_t *used) {
  if (enc == __C_ASCII) {
    *value = *p;
    *used = 1;
    return *value > 127 ? EILSEQ : 0;
  }
  if (enc == __C_UTF8) {
    ZxTextStatus status = zx_text_utf8_next(p, left, used, value);
    if (status == ZX_TEXT_SPLIT) {
      return EINVAL;
    }
    if (status != ZX_TEXT_OK) {
      /* Android validates a scalar only after all continuation bytes arrive.
       * A malformed continuation, in contrast, fails immediately. */
      if (*p >= 0xc0 && *p < 0xf8 && left < (*p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4)) {
        for (size_t i = 1; i < left; i++) {
          if ((p[i] & 0xc0) != 0x80) {
            return EILSEQ;
          }
        }
        return EINVAL;
      }
      return EILSEQ;
    }
    /* Bionic uses the zero length returned by mbrtoc32 for a NUL. The
     * output still takes one unit and eventually exhausts the buffer. */
    if (!*value) {
      *used = 0;
    }
    return 0;
  }
  int big = enc == __C_UTF16BE || enc == __C_UTF32BE;
  *used = enc == __C_UTF16LE || enc == __C_UTF16BE ? 2 : 4;
  if (left < *used) {
    return EINVAL;
  }
  *value = __c_iconv_word(p, *used, big);
  if (*used == 2 && *value >= 0xd800 && *value <= 0xdfff) {
    if (*value >= 0xdc00) {
      return EILSEQ;
    }
    if (left < 4) {
      return EINVAL;
    }
    *value = zx_text_join_pair(*value, __c_iconv_word(p + 2, 2, big));
    *used = 4;
  }
  return 0;
}

static inline size_t __c_iconv_write(enum __c_encoding enc, unsigned value,
                                     unsigned char *p) {
  if (enc == __C_ASCII) {
    p[0] = value;
    return 1;
  }
  if (enc == __C_UTF8) {
    return zx_text_utf8_sequence(value, p);
  }
  if (enc == __C_UTF16BE || enc == __C_UTF16LE) {
    uint16_t units[2];
    size_t count = zx_text_utf16_sequence(value, units);
    unsigned big = enc == __C_UTF16BE;
    for (unsigned i = 0; i < count; ++i) {
      p[2 * i + big] = units[i];
      p[2 * i + 1 - big] = units[i] >> 8;
    }
    return 2 * count;
  }
  for (unsigned i = 0; i < 4; ++i) {
    p[enc == __C_UTF32BE ? 3 - i : i] = value >> (8 * i);
  }
  return 4;
}

static inline size_t iconv(iconv_t c, char **input, size_t *left, char **output,
                           size_t *space) {
  if (c == (iconv_t)-1L) {
    errno = EBADF;
    return (size_t)-1;
  }
  if (!input || !*input) {
    return 0;
  }
  size_t replaced = 0;
  int ignored = 0;
  while (*left) {
    size_t used = 0;
    unsigned value = 0;
    int error =
        __c_iconv_read(c->from, (const unsigned char *)*input, *left, &value, &used);
    if (error && (error != EILSEQ || c->from != __C_ASCII)) {
      errno = error;
      return (size_t)-1;
    }
    if (error || (c->to == __C_ASCII && value > 127) ||
        (c->to == __C_UTF8 && value > 0x1fffff)) {
      if (c->loss == __C_STRICT) {
        errno = EILSEQ;
        return (size_t)-1;
      }
      if (c->loss == __C_IGNORE) {
        ignored = 1;
        *input += used;
        *left -= used;
        continue;
      }
      value = '?';
      ++replaced;
    }
    unsigned char bytes[4];
    size_t size = __c_iconv_write(c->to, value, bytes);
    if (size > *space) {
      errno = E2BIG;
      return (size_t)-1;
    }
    memcpy(*output, bytes, size);
    *input += used;
    *left -= used;
    *output += size;
    *space -= size;
  }
  if (ignored) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return replaced;
}
#endif
