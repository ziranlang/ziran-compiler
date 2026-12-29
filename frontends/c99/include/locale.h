#ifndef ZIRAN_LOCALE_H
#define ZIRAN_LOCALE_H
#include <string.h>
#include <limits.h>
#define LC_CTYPE 0
#define LC_NUMERIC 1
#define LC_TIME 2
#define LC_COLLATE 3
#define LC_MONETARY 4
#define LC_MESSAGES 5
#define LC_ALL 6
#define LC_PAPER 7
#define LC_NAME 8
#define LC_ADDRESS 9
#define LC_TELEPHONE 10
#define LC_MEASUREMENT 11
#define LC_IDENTIFICATION 12

struct lconv {
  char *decimal_point, *thousands_sep, *grouping;
  char *int_curr_symbol, *currency_symbol, *mon_decimal_point;
  char *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
  char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space;
  char n_cs_precedes, n_sep_by_space, p_sign_posn, n_sign_posn;
  char int_p_cs_precedes, int_p_sep_by_space, int_n_cs_precedes, int_n_sep_by_space;
  char int_p_sign_posn, int_n_sign_posn;
};

#if defined(_GNU_SOURCE) || defined(_POSIX_C_SOURCE) || defined(_XOPEN_SOURCE)
#include <__locale.h>
#include <errno.h>
#include <stdlib.h>

static inline int __c_locale_encoding(const char *name) {
  if (!strcmp(name, "C") || !strcmp(name, "POSIX")) {
    return 1;
  }
  if (!*name || !strcmp(name, "C.UTF-8") || !strcmp(name, "en_US.UTF-8")) {
    return 0;
  }
  errno = ENOENT;
  return -1;
}

static inline char *setlocale(int category, const char *name) {
  if (category < 0 || category > LC_IDENTIFICATION) {
    errno = EINVAL;
    return NULL;
  }
  if (name) {
    int ascii = __c_locale_encoding(name);
    if (ascii < 0) {
      return NULL;
    }
    if (category == LC_CTYPE || category == LC_ALL) {
      __c_global_locale.ascii = ascii;
    }
  }
  return __c_global_locale.ascii ? "C" : "C.UTF-8";
}

#define LC_CTYPE_MASK (1 << LC_CTYPE)
#define LC_NUMERIC_MASK (1 << LC_NUMERIC)
#define LC_TIME_MASK (1 << LC_TIME)
#define LC_COLLATE_MASK (1 << LC_COLLATE)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_PAPER_MASK (1 << LC_PAPER)
#define LC_NAME_MASK (1 << LC_NAME)
#define LC_ADDRESS_MASK (1 << LC_ADDRESS)
#define LC_TELEPHONE_MASK (1 << LC_TELEPHONE)
#define LC_MEASUREMENT_MASK (1 << LC_MEASUREMENT)
#define LC_IDENTIFICATION_MASK (1 << LC_IDENTIFICATION)
#define LC_ALL_MASK (((1 << (LC_IDENTIFICATION + 1)) - 1) & ~(1 << LC_ALL))

static inline locale_t newlocale(int mask, const char *name, locale_t base) {
  if ((mask & ~LC_ALL_MASK) || !name) {
    errno = EINVAL;
    return NULL;
  }
  int ascii = __c_locale_encoding(name);
  if (ascii < 0) {
    return NULL;
  }
  locale_t result = malloc(sizeof(struct __c_locale));
  if (result) {
    result->ascii = (mask & LC_CTYPE_MASK) ? ascii : (base ? base->ascii : 1);
    if (base && base != LC_GLOBAL_LOCALE) {
      free(base);
    }
  }
  return result;
}

static inline locale_t duplocale(locale_t loc) {
  return newlocale(LC_ALL_MASK, loc->ascii ? "C" : "C.UTF-8", NULL);
}

static inline void freelocale(locale_t loc) {
  free(loc);
}

static inline locale_t uselocale(locale_t loc) {
  locale_t last = __c_selected_locale ? __c_selected_locale : LC_GLOBAL_LOCALE;
  if (loc) {
    __c_selected_locale = loc;
  }
  return last;
}
#else
static inline char *setlocale(int category, const char *name) {
  if (category < 0 || category > LC_ALL || (name && *name && strcmp(name, "C"))) {
    return NULL;
  }
  return "C";
}
#endif

static inline struct lconv *localeconv(void) {
  static struct lconv format = {
      ".",      "",       "",       "",       "",       "",       "",       "",
      "",       "",       CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
      CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};
  return &format;
}

#endif
