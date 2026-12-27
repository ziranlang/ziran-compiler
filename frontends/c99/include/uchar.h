#ifndef ZIRAN_UCHAR_H
#define ZIRAN_UCHAR_H
#include <__multibyte.h>

typedef unsigned short char16_t;
typedef unsigned int char32_t;
#define __STD_UTF_16__ 1
#define __STD_UTF_32__ 1

static inline size_t mbrtoc32(char32_t *out, const char *src, size_t n,
                              mbstate_t *state) {
  static mbstate_t input;
  wchar_t scalar;
  size_t bytes = mbrtowc(&scalar, src, n, state ? state : &input);
  if (src && out && bytes <= 4) {
    *out = (char32_t)scalar;
  }
  return bytes;
}

/* UTF-8 needs at most three pending continuation bytes. Values above that
 * distinguish a pending UTF-16 code unit from an incomplete UTF-8 sequence. */
static inline size_t mbrtoc16(char16_t *out, const char *src, size_t n,
                              mbstate_t *state) {
  static mbstate_t input;
  if (!state) {
    state = &input;
  }
  if (!src) {
    out = NULL;
  }
  if (state->remaining == 4) {
    if (out) {
      *out = (char16_t)state->value;
    }
    state->remaining = 0;
    return (size_t)-3;
  }
  char32_t scalar = 0;
  size_t bytes = mbrtoc32(&scalar, src, n, state);
  if (bytes > 4) {
    return bytes;
  }
#ifdef _GNU_SOURCE
  /* Bionic consumes a NUL without writing a UTF-16 code unit. */
  if (!bytes) {
    return 0;
  }
#endif
  if (scalar >= 0x10000) {
    scalar -= 0x10000;
    state->value = 0xdc00 + (scalar & 1023);
    state->remaining = 4;
    scalar = 0xd800 + (scalar >> 10);
  }
  if (out) {
    *out = (char16_t)scalar;
  }
  return bytes;
}

static inline size_t c32rtomb(char *dst, char32_t c, mbstate_t *state) {
#ifdef _GNU_SOURCE
  /* Bionic's encoder accepts all bit patterns that fit in four bytes. */
  if (state) {
    state->remaining = 0;
  }
  if (!dst) {
    return 1;
  }
  if (c > 0x1fffff) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return __c_utf8_write(dst, c);
#else
  return wcrtomb(dst, (wchar_t)c, state);
#endif
}

static inline size_t c16rtomb(char *dst, char16_t c, mbstate_t *state) {
  static mbstate_t output;
  if (!state) {
    state = &output;
  }
  if (!dst) {
    c = 0;
  }
  if (c >= 0xd800 && c <= 0xdbff) {
    state->remaining = 5;
    state->value = c - 0xd800;
    return 0;
  }
  if (c >= 0xdc00 && c <= 0xdfff) {
    if (state->remaining != 5) {
#ifdef _GNU_SOURCE
      errno = EINVAL;
#else
      errno = EILSEQ;
#endif
      return (size_t)-1;
    }
    return c32rtomb(dst, 0x10000 + (state->value << 10) + (c - 0xdc00), state);
  }
  return c32rtomb(dst, c, state);
}
#endif
