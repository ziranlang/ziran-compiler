#ifndef ZIRAN_CTYPE_H
#define ZIRAN_CTYPE_H

/* Legacy Bionic classification bits. Slot zero represents EOF. The
 * remaining entries are indexed by an unsigned byte plus one. Only
 * A-F and a-f carry _CTYPE_X. Digits carry _CTYPE_D instead. */
#define _CTYPE_U 0x01
#define _CTYPE_L 0x02
#define _CTYPE_D 0x04
#define _CTYPE_S 0x08
#define _CTYPE_P 0x10
#define _CTYPE_C 0x20
#define _CTYPE_X 0x40
#define _CTYPE_B 0x80
#define _CTYPE_R (_CTYPE_P | _CTYPE_U | _CTYPE_L | _CTYPE_D | _CTYPE_B)
#define _CTYPE_A (_CTYPE_L | _CTYPE_U)
#define _CTYPE_N _CTYPE_D

static const char __c_ctype_flags[257] = {
    0,  32, 32, 32, 32, 32, 32, 32, 32, 32, 40, 40, 40, 40, 40,        32, 32, 32, 32,
    32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, (char)136, 16, 16, 16, 16,
    16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 4,  4,  4,  4,         4,  4,  4,  4,
    4,  4,  16, 16, 16, 16, 16, 16, 16, 65, 65, 65, 65, 65, 65,        1,  1,  1,  1,
    1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,         1,  16, 16, 16,
    16, 16, 16, 66, 66, 66, 66, 66, 66, 2,  2,  2,  2,  2,  2,         2,  2,  2,  2,
    2,  2,  2,  2,  2,  2,  2,  2,  2,  2,  16, 16, 16, 16, 32};
static const char *_ctype_ = __c_ctype_flags;

/* The portable SDK uses the C locale and the ASCII execution character set. */
static inline int islower(int c) {
  return c >= 'a' && c <= 'z';
}

static inline int isupper(int c) {
  return c >= 'A' && c <= 'Z';
}

static inline int isalpha(int c) {
  return islower(c) || isupper(c);
}

static inline int isdigit(int c) {
  return c >= '0' && c <= '9';
}

static inline int isalnum(int c) {
  return isalpha(c) || isdigit(c);
}

static inline int isblank(int c) {
  return c == ' ' || c == '\t';
}

static inline int isspace(int c) {
  return c == ' ' || (c >= '\t' && c <= '\r');
}

static inline int iscntrl(int c) {
  return (c >= 0 && c < ' ') || c == 127;
}

static inline int isprint(int c) {
  return c >= ' ' && c <= '~';
}

static inline int isgraph(int c) {
  return c > ' ' && c <= '~';
}

static inline int ispunct(int c) {
  return isgraph(c) && !isalnum(c);
}

static inline int isxdigit(int c) {
  return isdigit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

static inline int tolower(int c) {
  return isupper(c) ? c + ('a' - 'A') : c;
}

static inline int toupper(int c) {
  return islower(c) ? c - ('a' - 'A') : c;
}

#ifdef _GNU_SOURCE
static inline int _tolower(int c) {
  return c | 32;
}

static inline int _toupper(int c) {
  return c ^ 32;
}

static inline int isascii(int c) {
  return c >= 0 && c <= 127;
}

static inline int toascii(int c) {
  return c & 127;
}
#endif

#ifdef _GNU_SOURCE
#include <__locale.h>
#define __locale_classify(name)                                                        \
  static inline int name##_l(int c, locale_t loc) {                                    \
    return name(c);                                                                    \
  }
__locale_classify(isalnum) __locale_classify(isalpha) __locale_classify(isblank)
    __locale_classify(iscntrl) __locale_classify(isdigit) __locale_classify(isgraph)
        __locale_classify(islower) __locale_classify(isprint) __locale_classify(ispunct)
            __locale_classify(isspace) __locale_classify(isupper)
                __locale_classify(isxdigit) __locale_classify(tolower)
                    __locale_classify(toupper)
#undef __locale_classify
#endif
#endif
