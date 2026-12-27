#ifndef ZIRAN_MULTIBYTE_H
#define ZIRAN_MULTIBYTE_H
#include <__wide.h>
#include <errno.h>

/* UTF-8 is the portable execution encoding. Carry incomplete scalars across
 * calls, rejecting overlong encodings, surrogates and out-of-range values. */
typedef struct {
  unsigned value, remaining, minimum;
} mbstate_t;

static inline int mbsinit(const mbstate_t *state) {
  return !state || !state->remaining;
}

static inline wint_t btowc(int c) {
  return c >= 0 && c < 128 ? (wint_t)c : WEOF;
}

static inline int wctob(wint_t c) {
  return c < 128 ? (int)c : -1;
}

static mbstate_t __mb_input;

static inline size_t mbrtowc(wchar_t *out, const char *s, size_t n, mbstate_t *state) {
  if (!state) {
    state = &__mb_input;
  }
  if (!s) {
    out = NULL;
    s = "";
    n = 1;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned c = (unsigned char)s[i];
    if (!state->remaining) {
      if (c < 128) {
        if (out) {
          *out = c;
        }
        return c ? 1 : 0;
      }
      if (c < 194 || c > 244) {
        break;
      }
      state->remaining = c < 224 ? 1 : c < 240 ? 2 : 3;
      state->minimum = c < 224 ? 128 : c < 240 ? 2048 : 65536;
      state->value = c & (63 >> state->remaining);
    } else {
      if ((c & 192) != 128) {
        break;
      }
      state->value = state->value * 64 + (c & 63);
      state->remaining--;
      if (!state->remaining) {
        unsigned v = state->value;
        if (v < state->minimum || (v >= 0xd800 && v <= 0xdfff) || v > 0x10ffff) {
          break;
        }
        if (out) {
          *out = v;
        }
        return i + 1;
      }
    }
    if (i + 1 == n) {
      return (size_t)-2;
    }
  }
  if (!n) {
    return (size_t)-2;
  }
  state->remaining = 0;
  errno = EILSEQ;
  return (size_t)-1;
}

static mbstate_t __mb_length;

static inline size_t mbrlen(const char *s, size_t n, mbstate_t *state) {
  return mbrtowc(NULL, s, n, state ? state : &__mb_length);
}

static inline size_t __c_utf8_write(char *dst, unsigned c) {
  if (c < 128) {
    dst[0] = (char)c;
    return 1;
  }
  int n = c < 2048 ? 2 : c < 65536 ? 3 : 4;
  for (int i = n - 1; i > 0; i--) {
    dst[i] = (char)(128 | (c & 63));
    c >>= 6;
  }
  dst[0] = (char)((n == 2 ? 192 : n == 3 ? 224 : 240) | c);
  return n;
}

static inline size_t wcrtomb(char *dst, wchar_t c, mbstate_t *state) {
  if (state) {
    state->remaining = 0;
  }
  if (!dst) {
    return 1;
  }
  if (c < 0 || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) {
    errno = EILSEQ;
    return (size_t)-1;
  }
  return __c_utf8_write(dst, c);
}

static mbstate_t __mb_string;

static inline size_t __c_mbsnrtowcs(wchar_t *dst, const char **src, size_t limit,
                                    size_t n, mbstate_t *state) {
  const char *s = *src;
  size_t count = 0;
  while (limit && (!dst || count < n)) {
    wchar_t c;
    size_t bytes = mbrtowc(&c, s, limit < 4 ? limit : 4, state ? state : &__mb_string);
    if (bytes == (size_t)-2) {
      if (dst) {
        *src = s + limit;
      }
      if (state) {
        state->remaining = 0;
      } else {
        __mb_string.remaining = 0;
      }
      errno = EILSEQ;
      return (size_t)-1;
    }
    if (bytes == (size_t)-1) {
      if (dst) {
        *src = s;
      }
      return (size_t)-1;
    }
    if (dst) {
      dst[count] = c;
    }
    if (!bytes) {
      if (dst) {
        *src = NULL;
      }
      return count;
    }
    limit -= bytes;
    s += bytes;
    count++;
  }
  if (dst) {
    *src = s;
  }
  return count;
}

static inline size_t __c_wcsnrtombs(char *dst, const wchar_t **src, size_t limit,
                                    size_t n, mbstate_t *state) {
  const wchar_t *s = *src;
  size_t count = 0;
  while (limit && (!dst || count < n)) {
    char buffer[4];
    size_t bytes = wcrtomb(buffer, *s, state);
    if (bytes == (size_t)-1) {
      if (dst) {
        *src = s;
      }
      return bytes;
    }
    if (dst) {
      if (bytes > n - count) {
        break;
      }
      for (size_t j = 0; j < bytes; j++) {
        dst[count + j] = buffer[j];
      }
    }
    if (!*s) {
      if (dst) {
        *src = NULL;
      }
      return count;
    }
    limit--;
    count += bytes;
    s++;
  }
  if (dst) {
    *src = s;
  }
  return count;
}

static inline size_t mbsrtowcs(wchar_t *dst, const char **src, size_t n,
                               mbstate_t *state) {
  return __c_mbsnrtowcs(dst, src, (size_t)-1, n, state);
}

static inline size_t wcsrtombs(char *dst, const wchar_t **src, size_t n,
                               mbstate_t *state) {
  return __c_wcsnrtombs(dst, src, (size_t)-1, n, state);
}
#ifdef _GNU_SOURCE
static inline size_t mbsnrtowcs(wchar_t *dst, const char **src, size_t limit, size_t n,
                                mbstate_t *state) {
  return __c_mbsnrtowcs(dst, src, limit, n, state);
}

static inline size_t wcsnrtombs(char *dst, const wchar_t **src, size_t limit, size_t n,
                                mbstate_t *state) {
  return __c_wcsnrtombs(dst, src, limit, n, state);
}
#endif
#endif
