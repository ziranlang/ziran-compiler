#ifndef ZIRAN_LOCALE_H
#define ZIRAN_LOCALE_H
#include <string.h>
#include <limits.h>
#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MONETARY 3
#define LC_NUMERIC 4
#define LC_TIME 5

struct lconv {
  char *decimal_point, *thousands_sep, *grouping;
  char *int_curr_symbol, *currency_symbol, *mon_decimal_point;
  char *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
  char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space;
  char n_cs_precedes, n_sep_by_space, p_sign_posn, n_sign_posn;
  char int_p_cs_precedes, int_p_sep_by_space, int_n_cs_precedes, int_n_sep_by_space;
  char int_p_sign_posn, int_n_sign_posn;
};

/* The portable implementation has a single C locale. */
static inline char *setlocale(int category, const char *name) {
  if (category < LC_ALL || category > LC_TIME || (name && *name && strcmp(name, "C"))) {
    return NULL;
  }
  return "C";
}

static inline struct lconv *localeconv(void) {
  static struct lconv format = {
      ".",      "",       "",       "",       "",       "",       "",       "",
      "",       "",       CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
      CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};
  return &format;
}

#ifdef _GNU_SOURCE
#include <__locale.h>
#include <stdlib.h>
#define LC_COLLATE_MASK (1 << LC_COLLATE)
#define LC_CTYPE_MASK (1 << LC_CTYPE)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_NUMERIC_MASK (1 << LC_NUMERIC)
#define LC_TIME_MASK (1 << LC_TIME)
#define LC_MESSAGES 6
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_ALL_MASK                                                                    \
  (LC_COLLATE_MASK | LC_CTYPE_MASK | LC_MONETARY_MASK | LC_NUMERIC_MASK |              \
   LC_TIME_MASK | LC_MESSAGES_MASK)

struct __c_locale __c_global_locale;
locale_t __c_selected_locale;
#define LC_GLOBAL_LOCALE (&__c_global_locale)

static inline locale_t newlocale(int mask, const char *name, locale_t base) {
  if ((mask & ~LC_ALL_MASK) || !name || (strcmp(name, "C") && strcmp(name, "POSIX"))) {
    return NULL;
  }
  locale_t result = base ? base : calloc(1, sizeof(struct __c_locale));
  if (result) {
    result->categories |= mask;
  }
  return result;
}

static inline locale_t duplocale(locale_t loc) {
  return newlocale(loc == LC_GLOBAL_LOCALE ? LC_ALL_MASK : loc->categories, "C", NULL);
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
#endif
#endif
